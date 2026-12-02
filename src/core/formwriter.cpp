// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "formwriter.h"

#include "fieldflags.h"
#include "fieldscripts.h"
#include "formreader.h"
#include "qpdfbytes.h"
#include "textappearance.h"

#include <KLocalizedString>

#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFAnnotationObjectHelper.hh>
#include <qpdf/QPDFExc.hh>
#include <qpdf/QPDFFormFieldObjectHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>

#include <QLocale>
#include <QRegularExpression>

#include <QHash>
#include <QSet>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

using namespace Qt::StringLiterals;

// Objects as keys of QSet and QHash.
inline size_t qHash(const QPDFObjGen &og, size_t seed = 0) noexcept
{
    return qHashMulti(seed, og.getObj(), og.getGen());
}

namespace FormWriter
{
namespace
{
using namespace FieldFlags;
constexpr int RadioFlag = FieldFlags::Radio;
constexpr int PrintFlag = 4; // annotation flag: printed with the page

QPDFObjectHandle name(const char *n)
{
    return QPDFObjectHandle::newName(n);
}

QPDFObjectHandle text(const QString &s)
{
    return QPDFObjectHandle::newUnicodeString(s.toStdString());
}

// A name object from free text, such as an export value: PDF names take any byte, and
// qpdf writes the ones that need it as #xx.
QPDFObjectHandle nameOf(const QString &s)
{
    return QPDFObjectHandle::newName("/" + s.toStdString());
}

QPDFObjectHandle colour(const QColor &c)
{
    return QPDFObjectHandle::newArray({QPDFObjectHandle::newReal(c.redF(), 3), QPDFObjectHandle::newReal(c.greenF(), 3), QPDFObjectHandle::newReal(c.blueF(), 3)});
}

std::string num(double v)
{
    return QLocale::c().toString(v, 'f', 2).toStdString();
}

QPDFObjectHandle jsAction(const QString &script)
{
    return QPDFObjectHandle::newDictionary({{"/S", name("/JavaScript")}, {"/JS", text(script)}});
}

QString partialName(const QPDFObjectHandle &field)
{
    const QPDFObjectHandle t = field.getKey("/T");
    return t.isString() ? QString::fromStdString(t.getUTF8Value()) : QString();
}

// The font dictionary of the form's default resources, made if missing, with Helvetica
// as /Helv and ZapfDingbats as /ZaDb (the names Acrobat uses) unless already there.
QPDFObjectHandle ensureFonts(QPDF &pdf, QPDFObjectHandle acroForm)
{
    QPDFObjectHandle dr = acroForm.getKey("/DR");
    if (!dr.isDictionary()) {
        dr = QPDFObjectHandle::newDictionary();
        acroForm.replaceKey("/DR", dr);
    }
    QPDFObjectHandle fonts = dr.getKey("/Font");
    if (!fonts.isDictionary()) {
        fonts = QPDFObjectHandle::newDictionary();
        dr.replaceKey("/Font", fonts);
    }
    if (!fonts.hasKey("/Helv"))
        fonts.replaceKey("/Helv",
                         pdf.makeIndirectObject(QPDFObjectHandle::newDictionary(
                             {{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name("/Helvetica")}, {"/Encoding", name("/WinAnsiEncoding")}})));
    if (!fonts.hasKey("/ZaDb"))
        fonts.replaceKey("/ZaDb",
                         pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name("/ZapfDingbats")}})));
    if (!acroForm.hasKey("/DA"))
        acroForm.replaceKey("/DA", text(u"/Helv 0 Tf 0 g"_s));
    return fonts;
}

// Takes every reference to `item` out of `array` (nothing if it isn't an array).
void removeFrom(QPDFObjectHandle array, const QPDFObjectHandle &item)
{
    if (!array.isArray())
        return;
    for (int i = array.getArrayNItems() - 1; i >= 0; --i)
        if (array.getArrayItem(i).getObjGen() == item.getObjGen())
            array.eraseItem(i);
}

// Boxes come back from the window through two coordinate changes; a hundredth of a
// point is no change.
bool sameRect(const QRectF &a, const QRectF &b)
{
    return std::abs(a.left() - b.left()) < 0.01 && std::abs(a.top() - b.top()) < 0.01 && std::abs(a.right() - b.right()) < 0.01
        && std::abs(a.bottom() - b.bottom()) < 0.01;
}

bool sameRule(const FieldFormat::Rule &a, const FieldFormat::Rule &b)
{
    return std::tie(a.kind, a.decimals, a.separatorStyle, a.negativeStyle, a.currency, a.currencyFirst, a.pattern, a.special, a.mask, a.minimum, a.maximum)
        == std::tie(b.kind, b.decimals, b.separatorStyle, b.negativeStyle, b.currency, b.currencyFirst, b.pattern, b.special, b.mask, b.minimum, b.maximum);
}

bool sameCalculation(const FieldCalc::Calculation &a, const FieldCalc::Calculation &b)
{
    return std::tie(a.kind, a.operation, a.fields, a.expression) == std::tie(b.kind, b.operation, b.fields, b.expression);
}

// The field's /DA (its own, or the form's) with the font size changed, the font and
// colour kept.
QString withFontSize(QPDFObjectHandle field, double size)
{
    QPDFObjectHandle da;
    for (QPDFObjectHandle node = field; node.isDictionary() && da.isNull(); node = node.getKey("/Parent"))
        if (node.getKey("/DA").isString())
            da = node.getKey("/DA");
    QString s = da.isString() ? QString::fromStdString(da.getUTF8Value()) : u"/Helv 0 Tf 0 g"_s;
    static const QRegularExpression tf(u"([0-9.]+)(\\s+Tf)"_s);
    const QString number = QLocale::c().toString(size, 'g', 6);
    if (tf.match(s).hasMatch())
        s.replace(tf, number + u"\\2"_s);
    else
        s = u"/Helv %1 Tf "_s.arg(number) + s;
    return s;
}

// Whether any signature field holds a signature: walks the whole field tree, since a
// signature field need not have a widget.
bool isSigned(QPDFObjectHandle kids, bool parentIsSig = false, int depth = 0)
{
    if (!kids.isArray() || depth > 32)
        return false;
    for (QPDFObjectHandle &k : kids.aitems()) {
        if (!k.isDictionary())
            continue;
        const bool sig = k.hasKey("/FT") ? k.getKey("/FT").isNameAndEquals("/Sig") : parentIsSig;
        if ((sig && k.getKey("/V").isDictionary()) || isSigned(k.getKey("/Kids"), sig, depth + 1))
            return true;
    }
    return false;
}

// The marks Acrobat offers for check boxes and radio buttons, ZapfDingbats characters
// (/MK /CA), and how wide each is in ems (the font's metrics).
double markAdvance(const std::string &glyph)
{
    static const std::map<std::string, double> advances{{"4", 0.846}, {"8", 0.677}, {"H", 0.816}, {"l", 0.791}, {"n", 0.761}, {"u", 0.788}};
    const auto a = advances.find(glyph);
    return a == advances.end() ? 0 : a->second;
}

// The field with partial name `part` in `kids` (the form's /Fields or a field's /Kids).
QPDFObjectHandle findIn(QPDFObjectHandle kids, const QString &part)
{
    if (!kids.isArray())
        return QPDFObjectHandle::newNull();
    for (QPDFObjectHandle &k : kids.aitems())
        if (partialName(k) == part)
            return k;
    return QPDFObjectHandle::newNull();
}

class Writer
{
public:
    explicit Writer(QPDF &pdf)
        : m_pdf(pdf)
        , m_pages(QPDFPageDocumentHelper(pdf).getAllPages())
    {
        m_acroForm = pdf.getRoot().getKey("/AcroForm");
        if (!m_acroForm.isDictionary()) {
            m_acroForm = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary());
            pdf.getRoot().replaceKey("/AcroForm", m_acroForm);
        }
        if (!m_acroForm.getKey("/Fields").isArray())
            m_acroForm.replaceKey("/Fields", QPDFObjectHandle::newArray());
        ensureFonts(pdf, m_acroForm);
    }

    QString check(const FieldSpec &f) const
    {
        if (f.page < 0 || f.page >= int(m_pages.size()))
            return i18nc("@info", "The field “%1” is on page %2, which this document doesn’t have.", f.name, f.page + 1);
        if (f.name.trimmed().isEmpty() || f.name.split(u'.').contains(QString()))
            return i18nc("@info", "Every field needs a name, and each part of a name with dots needs at least one character.");
        if (f.rect.width() <= 0 || f.rect.height() <= 0)
            return i18nc("@info", "The field “%1” has no size.", f.name);
        if (f.kind == FieldSpec::Kind::Radio || f.kind == FieldSpec::Kind::CheckBox) {
            if (f.exportValue.isEmpty() || f.exportValue == u"Off"_s)
                return i18nc("@info", "The check box or radio button “%1” needs an export value other than “Off”.", f.name);
        }
        if ((f.kind == FieldSpec::Kind::ComboBox || f.kind == FieldSpec::Kind::ListBox) && f.options.isEmpty())
            return i18nc("@info", "The list “%1” has no items.", f.name);
        if (f.comb && f.maxLength <= 0)
            return i18nc("@info", "The field “%1” is split into boxes (comb), so it needs a maximum length.", f.name);
        if (f.calculation.kind == FieldCalc::Calculation::Kind::Simple && f.calculation.fields.isEmpty())
            return i18nc("@info", "“%1” is worked out from other fields, but none are ticked for it. Tick the fields to use, or set its value to None.", f.name);
        if (f.calculation.kind != FieldCalc::Calculation::Kind::None && FieldScripts::forCalculation(f.calculation).isEmpty())
            return i18nc("@info", "The calculation of “%1” can’t be read: %2", f.name, f.calculation.expression);
        return {};
    }

    // Adds one field (`made`: the field it made or joined); a problem if its name is taken.
    QString add(const FieldSpec &f, QPDFObjectHandle *made = nullptr)
    {
        QPDFObjectHandle existing = find(f.name);
        if (!existing.isNull()) {
            const bool radioGroup = f.kind == FieldSpec::Kind::Radio && existing.getKey("/FT").isNameAndEquals("/Btn")
                && (existing.getKey("/Ff").isInteger() && (existing.getKey("/Ff").getIntValue() & RadioFlag));
            if (!radioGroup)
                return i18nc("@info", "There is already a field called “%1”.", f.name);
            addRadioButton(existing, f);
            if (made)
                *made = existing;
            return {};
        }
        QPDFObjectHandle field = makeField(f, f.name.split(u'.').constLast());
        if (const QString problem = place(field, f.name); !problem.isEmpty())
            return problem;
        if (f.kind == FieldSpec::Kind::Radio)
            addRadioButton(field, f);
        else
            placeWidget(field, f);
        if (f.calculates())
            m_calculated.push_back(field);
        if (made)
            *made = field;
        return {};
    }

    // Puts `field` into the tree as `fullName`: its /T is the last part, and the parents
    // are found or made. A problem if a part is already a field.
    QString place(QPDFObjectHandle field, const QString &fullName)
    {
        QPDFObjectHandle parent = QPDFObjectHandle::newNull();
        QPDFObjectHandle kids = m_acroForm.getKey("/Fields");
        const QStringList parts = fullName.split(u'.');
        for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
            QPDFObjectHandle node = findIn(kids, parts.at(i));
            if (node.isNull()) {
                node = m_pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/T", text(parts.at(i))}, {"/Kids", QPDFObjectHandle::newArray()}}));
                if (!parent.isNull())
                    node.replaceKey("/Parent", parent);
                kids.appendItem(node);
            } else if (!node.getKey("/Kids").isArray() || node.hasKey("/FT") || node.getKey("/Subtype").isNameAndEquals("/Widget")) {
                return i18nc("@info", "“%1” is already a field, so it can’t also hold “%2”.", parts.mid(0, i + 1).join(u'.'), fullName);
            }
            parent = node;
            kids = node.getKey("/Kids");
        }
        field.replaceKey("/T", text(parts.constLast()));
        if (parent.isNull())
            field.removeKey("/Parent");
        else
            field.replaceKey("/Parent", parent);
        kids.appendItem(field);
        return {};
    }

    // Puts a detached field back under its new name; a problem if that name is taken.
    QString rename(QPDFObjectHandle field, const QString &fullName)
    {
        if (!find(fullName).isNull())
            return i18nc("@info", "There is already a field called “%1”.", fullName);
        return place(field, fullName);
    }

    // Takes a field out of the tree (its parent's /Kids, or the form's /Fields), and any
    // parent left with nothing in it.
    void detach(QPDFObjectHandle field)
    {
        QPDFObjectHandle parent = field.getKey("/Parent");
        // What the field took from its parents (its type, flags, value, font) becomes its
        // own, so it is the same field wherever it goes.
        for (const char *key : {"/FT", "/Ff", "/V", "/DV", "/DA", "/Q", "/MaxLen"}) {
            if (field.hasKey(key))
                continue;
            for (QPDFObjectHandle up = parent; up.isDictionary(); up = up.getKey("/Parent"))
                if (up.hasKey(key)) {
                    field.replaceKey(key, up.getKey(key));
                    break;
                }
        }
        removeFrom(parent.isDictionary() ? parent.getKey("/Kids") : m_acroForm.getKey("/Fields"), field);
        field.removeKey("/Parent");
        while (parent.isDictionary() && !parent.hasKey("/FT") && parent.getKey("/Kids").isArray() && parent.getKey("/Kids").getArrayNItems() == 0) {
            QPDFObjectHandle up = parent.getKey("/Parent");
            removeFrom(up.isDictionary() ? up.getKey("/Kids") : m_acroForm.getKey("/Fields"), parent);
            parent = up;
        }
    }

    // Removes a widget from its page; the field goes too when it has no widget left.
    void removeWidget(QPDFObjectHandle field, QPDFObjectHandle widget, const FieldSpec &old)
    {
        for (QPDFPageObjectHelper &page : m_pages)
            removeFrom(page.getObjectHandle().getKey("/Annots"), widget);
        bool fieldGone = widget.getObjGen() == field.getObjGen();
        if (!fieldGone) {
            removeFrom(field.getKey("/Kids"), widget);
            fieldGone = !field.getKey("/Kids").isArray() || field.getKey("/Kids").getArrayNItems() == 0;
            // A radio group whose chosen button goes is left with none chosen.
            if (!fieldGone && old.kind == FieldSpec::Kind::Radio && field.getKey("/V").isName()
                && field.getKey("/V").getName() == "/" + old.exportValue.toStdString())
                field.replaceKey("/V", name("/Off"));
        }
        if (fieldGone) {
            detach(field);
            removeFrom(m_acroForm.getKey("/CO"), field);
        }
    }

    // Changes a field read from the PDF to `s`, in place: only what differs from `old` is
    // written, so whatever Blankett doesn't model (actions, rotation, its look) stays.
    // The name is changed separately (renaming moves the field in the tree).
    void update(QPDFObjectHandle field, QPDFObjectHandle widget, const FieldSpec &old, const FieldSpec &s)
    {
        using Kind = FieldSpec::Kind;
        bool redraw = false;
        if (!sameRect(s.rect, old.rect)) {
            widget.replaceKey("/Rect", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(s.rect.left(), s.rect.top(), s.rect.right(), s.rect.bottom())));
            // Check marks are scaled to the new box by readers; text is drawn again.
            redraw = true;
        }
        if (s.tooltip != old.tooltip) {
            if (s.tooltip.isEmpty())
                field.removeKey("/TU");
            else
                field.replaceKey("/TU", text(s.tooltip));
        }

        // Only the flags Blankett sets change; the rest are kept.
        int mask = ReadOnly | Required | NoExport;
        int flags = (s.readOnly ? ReadOnly : 0) | (s.required ? Required : 0) | (s.noExport ? NoExport : 0);
        if (s.kind == Kind::Text) {
            mask |= Multiline | Password | DoNotScroll | Comb;
            flags |= (s.multiline ? Multiline : 0) | (s.password ? Password : 0) | (s.doNotScroll ? DoNotScroll : 0) | (s.comb ? Comb : 0);
        } else if (s.kind == Kind::ComboBox || s.kind == Kind::ListBox) {
            mask |= Edit | Sort | MultiSelect;
            flags |= (s.editable ? Edit : 0) | (s.sorted ? Sort : 0) | (s.multiSelect ? MultiSelect : 0);
        }
        const QPDFObjectHandle ffObject = field.getKey("/Ff");
        const int before = ffObject.isInteger() ? int(ffObject.getIntValue()) : 0;
        if (((before & mask) != flags) && (s.readOnly != old.readOnly || s.required != old.required || s.noExport != old.noExport || s.multiline != old.multiline
                                           || s.password != old.password || s.doNotScroll != old.doNotScroll || s.comb != old.comb || s.editable != old.editable
                                           || s.sorted != old.sorted || s.multiSelect != old.multiSelect)) {
            field.replaceKey("/Ff", QPDFObjectHandle::newInteger((before & ~mask) | flags));
            redraw = true;
        }

        if (s.kind == Kind::Text || s.kind == Kind::ComboBox || s.kind == Kind::ListBox) {
            if (s.fontSize != old.fontSize) {
                field.replaceKey("/DA", text(withFontSize(field, s.fontSize)));
                redraw = true;
            }
            if (s.align != old.align) {
                field.replaceKey("/Q", QPDFObjectHandle::newInteger(int(s.align)));
                redraw = true;
            }
            if (s.value != old.value) {
                if (s.value.isEmpty()) {
                    field.removeKey("/V");
                    field.removeKey("/DV");
                } else {
                    field.replaceKey("/V", text(s.value));
                    field.replaceKey("/DV", text(s.value));
                }
                redraw = true;
            }
        }
        if (s.kind == Kind::Text) {
            if (s.maxLength != old.maxLength) {
                if (s.maxLength > 0)
                    field.replaceKey("/MaxLen", QPDFObjectHandle::newInteger(s.maxLength));
                else
                    field.removeKey("/MaxLen");
                redraw = true;
            }
            if (!s.customScripts && (!sameRule(s.format, old.format) || !sameCalculation(s.calculation, old.calculation))) {
                QPDFObjectHandle aa = field.getKey("/AA");
                if (!aa.isDictionary()) {
                    aa = QPDFObjectHandle::newDictionary();
                    field.replaceKey("/AA", aa);
                }
                const FieldScripts::Scripts scripts = FieldScripts::forRule(s.format);
                const QString calc = FieldScripts::forCalculation(s.calculation);
                for (const auto &[key, script] : {std::pair{"/K", scripts.keystroke}, std::pair{"/F", scripts.format}, std::pair{"/V", scripts.validate}, std::pair{"/C", calc}}) {
                    if (script.isEmpty())
                        aa.removeKey(key);
                    else
                        aa.replaceKey(key, jsAction(script));
                }
                if (aa.getKeys().empty())
                    field.removeKey("/AA");
                redraw = true;
            }
        }
        if ((s.kind == Kind::ComboBox || s.kind == Kind::ListBox) && s.options != old.options) {
            QPDFObjectHandle opt = QPDFObjectHandle::newArray();
            for (const QString &o : s.options)
                opt.appendItem(text(o));
            field.replaceKey("/Opt", opt);
            redraw = true;
        }
        if (s.kind == Kind::CheckBox || s.kind == Kind::Radio) {
            const std::string on = "/" + s.exportValue.toStdString();
            if (s.exportValue != old.exportValue) {
                // The appearance keeps its look under its new name.
                const std::string was = "/" + old.exportValue.toStdString();
                for (const char *which : {"/N", "/D", "/R"}) {
                    QPDFObjectHandle states = widget.getKey("/AP").getKey(which);
                    if (states.isDictionary() && states.hasKey(was)) {
                        states.replaceKey(on, states.getKey(was));
                        states.removeKey(was);
                    }
                }
                if (widget.getKey("/AS").isName() && widget.getKey("/AS").getName() == was)
                    widget.replaceKey("/AS", name(on.c_str()));
                for (const char *key : {"/V", "/DV"})
                    if (field.getKey(key).isName() && field.getKey(key).getName() == was)
                        field.replaceKey(key, name(on.c_str()));
            }
            if (s.checked != old.checked) {
                if (s.kind == Kind::CheckBox) {
                    field.replaceKey("/V", s.checked ? name(on.c_str()) : name("/Off"));
                    field.replaceKey("/DV", s.checked ? name(on.c_str()) : name("/Off"));
                    widget.replaceKey("/AS", s.checked ? name(on.c_str()) : name("/Off"));
                } else if (s.checked) {
                    // One button of a group is on: this one.
                    field.replaceKey("/V", name(on.c_str()));
                    QPDFObjectHandle kids = field.getKey("/Kids");
                    if (kids.isArray())
                        for (QPDFObjectHandle &kid : kids.aitems())
                            if (kid.isDictionary())
                            kid.replaceKey("/AS", kid.getObjGen() == widget.getObjGen() ? name(on.c_str()) : name("/Off"));
                } else {
                    widget.replaceKey("/AS", name("/Off"));
                    if (field.getKey("/V").isName() && field.getKey("/V").getName() == on)
                        field.replaceKey("/V", name("/Off"));
                }
            }
        }
        if (s.border != old.border || s.background != old.background) {
            QPDFObjectHandle mk = widget.getKey("/MK");
            if (!mk.isDictionary()) {
                mk = QPDFObjectHandle::newDictionary();
                widget.replaceKey("/MK", mk);
            }
            for (const auto &[key, c] : {std::pair{"/BC", s.border}, std::pair{"/BG", s.background}}) {
                if (c.isValid())
                    mk.replaceKey(key, colour(c));
                else
                    mk.removeKey(key);
            }
            redraw = true;
            // A border is drawn 1 point wide, solid, unless the field says otherwise.
            if (s.border.isValid() && !widget.getKey("/BS").isDictionary())
                widget.replaceKey("/BS", QPDFObjectHandle::newDictionary({{"/W", QPDFObjectHandle::newInteger(1)}, {"/S", name("/S")}}));
            if (s.kind == Kind::CheckBox || s.kind == Kind::Radio) {
                // Drawn again with the field's own mark; a mark Blankett doesn't know is
                // left as the form drew it, for readers to draw from /MK.
                const QPDFObjectHandle ca = mk.getKey("/CA");
                const std::string glyph = ca.isString() ? ca.getStringValue() : s.kind == Kind::Radio ? "l" : "4";
                if (markAdvance(glyph) > 0) {
                    QPDFObjectHandle ap = widget.getKey("/AP");
                    if (!ap.isDictionary()) {
                        ap = QPDFObjectHandle::newDictionary();
                        widget.replaceKey("/AP", ap);
                    }
                    ap.replaceKey("/N", onOffAppearance(s, glyph, rotationOf(widget)).getKey("/N"));
                    ap.removeKey("/D"); // the pressed look, in the old colours
                }
            } else if (s.kind == Kind::Signature && !field.getKey("/V").isDictionary()) {
                widget.replaceKey("/AP", QPDFObjectHandle::newDictionary({{"/N", frameAppearance(s, rotationOf(widget))}}));
            }
        }
        if (redraw && (s.kind == Kind::Text || s.kind == Kind::ComboBox || s.kind == Kind::ListBox))
            textAppearance(field, widget, s);

        // A field that stops calculating leaves the calculation order; where the others
        // go is order()'s.
        if (!s.customScripts && old.calculates() && !s.calculates())
            removeFrom(m_acroForm.getKey("/CO"), field);
    }

    // New fields' calculations after the ones already in /CO, in the order added.
    void finish()
    {
        if (m_calculated.empty())
            return;
        QPDFObjectHandle co = m_acroForm.getKey("/CO");
        if (!co.isArray()) {
            co = QPDFObjectHandle::newArray();
            m_acroForm.replaceKey("/CO", co);
        }
        for (QPDFObjectHandle &f : m_calculated)
            co.appendItem(f);
    }

    // Puts Blankett's fields in /CO in the order `wanted`. `ours` is every field Blankett
    // edits; the other entries (locked fields) keep their places, and Blankett's take
    // the places Blankett's had, in the new order, with any more at the end.
    void order(const std::vector<QPDFObjectHandle> &wanted, const QSet<QPDFObjGen> &ours)
    {
        QPDFObjectHandle co = m_acroForm.getKey("/CO");
        std::vector<QPDFObjGen> now;
        if (co.isArray())
            for (QPDFObjectHandle &e : co.aitems())
                if (ours.contains(e.getObjGen()))
                    now.push_back(e.getObjGen());
        std::vector<QPDFObjGen> then;
        for (const QPDFObjectHandle &f : wanted)
            then.push_back(f.getObjGen());
        if (now == then)
            return;
        QPDFObjectHandle out = QPDFObjectHandle::newArray();
        auto next = wanted.begin();
        if (co.isArray())
            for (QPDFObjectHandle &e : co.aitems()) {
                if (!ours.contains(e.getObjGen()))
                    out.appendItem(e);
                else if (next != wanted.end())
                    out.appendItem(*next++);
            }
        for (; next != wanted.end(); ++next)
            out.appendItem(*next);
        if (out.getArrayNItems() == 0)
            m_acroForm.removeKey("/CO");
        else
            m_acroForm.replaceKey("/CO", out);
    }

private:
    QPDFObjectHandle find(const QString &fullName) const
    {
        QPDFObjectHandle kids = m_acroForm.getKey("/Fields");
        QPDFObjectHandle node = QPDFObjectHandle::newNull();
        for (const QString &part : fullName.split(u'.')) {
            node = findIn(kids, part);
            if (node.isNull())
                return node;
            kids = node.getKey("/Kids");
        }
        return node;
    }

    QPDFObjectHandle makeField(const FieldSpec &f, const QString &partial)
    {
        QPDFObjectHandle d = QPDFObjectHandle::newDictionary({{"/T", text(partial)}});
        int flags = (f.readOnly ? ReadOnly : 0) | (f.required ? Required : 0) | (f.noExport ? NoExport : 0);
        if (!f.tooltip.isEmpty())
            d.replaceKey("/TU", text(f.tooltip));
        const QString size = QLocale::c().toString(f.fontSize, 'g', 6);
        switch (f.kind) {
        case FieldSpec::Kind::Text: {
            d.replaceKey("/FT", name("/Tx"));
            flags |= (f.multiline ? Multiline : 0) | (f.password ? Password : 0) | (f.doNotScroll ? DoNotScroll : 0) | (f.comb ? Comb : 0);
            if (f.maxLength > 0)
                d.replaceKey("/MaxLen", QPDFObjectHandle::newInteger(f.maxLength));
            d.replaceKey("/DA", text(u"/Helv %1 Tf 0 g"_s.arg(size)));
            d.replaceKey("/Q", QPDFObjectHandle::newInteger(int(f.align)));
            if (!f.value.isEmpty()) {
                d.replaceKey("/V", text(f.value));
                d.replaceKey("/DV", text(f.value));
            }
            QPDFObjectHandle aa = QPDFObjectHandle::newDictionary();
            const FieldScripts::Scripts s = FieldScripts::forRule(f.format);
            if (!s.keystroke.isEmpty())
                aa.replaceKey("/K", jsAction(s.keystroke));
            if (!s.format.isEmpty())
                aa.replaceKey("/F", jsAction(s.format));
            if (!s.validate.isEmpty())
                aa.replaceKey("/V", jsAction(s.validate));
            if (const QString c = FieldScripts::forCalculation(f.calculation); !c.isEmpty())
                aa.replaceKey("/C", jsAction(c));
            if (!aa.getKeys().empty())
                d.replaceKey("/AA", aa);
            break;
        }
        case FieldSpec::Kind::CheckBox:
            d.replaceKey("/FT", name("/Btn"));
            d.replaceKey("/DA", text(u"/ZaDb 0 Tf 0 g"_s));
            d.replaceKey("/V", f.checked ? nameOf(f.exportValue) : name("/Off"));
            d.replaceKey("/DV", f.checked ? nameOf(f.exportValue) : name("/Off"));
            break;
        case FieldSpec::Kind::Radio:
            d.replaceKey("/FT", name("/Btn"));
            flags |= RadioFlag | NoToggleToOff;
            d.replaceKey("/DA", text(u"/ZaDb 0 Tf 0 g"_s));
            d.replaceKey("/V", name("/Off"));
            d.replaceKey("/Kids", QPDFObjectHandle::newArray());
            break;
        case FieldSpec::Kind::ComboBox:
        case FieldSpec::Kind::ListBox: {
            d.replaceKey("/FT", name("/Ch"));
            if (f.kind == FieldSpec::Kind::ComboBox)
                flags |= Combo | (f.editable ? Edit : 0);
            else
                flags |= (f.multiSelect ? MultiSelect : 0);
            flags |= (f.sorted ? Sort : 0) | CommitOnSelChange;
            QPDFObjectHandle opt = QPDFObjectHandle::newArray();
            for (const QString &o : f.options)
                opt.appendItem(text(o));
            d.replaceKey("/Opt", opt);
            d.replaceKey("/DA", text(u"/Helv %1 Tf 0 g"_s.arg(size)));
            d.replaceKey("/Q", QPDFObjectHandle::newInteger(int(f.align)));
            if (!f.value.isEmpty()) {
                d.replaceKey("/V", text(f.value));
                d.replaceKey("/DV", text(f.value));
            }
            break;
        }
        case FieldSpec::Kind::Signature:
            d.replaceKey("/FT", name("/Sig"));
            break;
        }
        if (flags)
            d.replaceKey("/Ff", QPDFObjectHandle::newInteger(flags));
        return m_pdf.makeIndirectObject(d);
    }

    // Makes `target` a widget on the spec's page: the field itself (one widget, merged,
    // as Acrobat does) or a new kid of it.
    void widgetKeys(QPDFObjectHandle target, const FieldSpec &f)
    {
        QPDFPageObjectHelper &page = m_pages.at(size_t(f.page));
        target.replaceKey("/Type", name("/Annot"));
        target.replaceKey("/Subtype", name("/Widget"));
        target.replaceKey("/Rect", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(f.rect.left(), f.rect.top(), f.rect.right(), f.rect.bottom())));
        target.replaceKey("/F", QPDFObjectHandle::newInteger(PrintFlag));
        target.replaceKey("/P", page.getObjectHandle());
        QPDFObjectHandle mk = QPDFObjectHandle::newDictionary();
        if (f.border.isValid())
            mk.replaceKey("/BC", colour(f.border));
        if (f.background.isValid())
            mk.replaceKey("/BG", colour(f.background));
        if (f.kind == FieldSpec::Kind::CheckBox)
            mk.replaceKey("/CA", text(u"4"_s)); // ZapfDingbats check mark
        if (f.kind == FieldSpec::Kind::Radio)
            mk.replaceKey("/CA", text(u"l"_s)); // ZapfDingbats filled circle
        // On a turned page the field turns with it, so its text reads upright as shown,
        // the way Acrobat makes fields there.
        if (const int rotation = pageRotation(f.page))
            mk.replaceKey("/R", QPDFObjectHandle::newInteger(rotation));
        target.replaceKey("/MK", mk);
        if (f.border.isValid())
            target.replaceKey("/BS", QPDFObjectHandle::newDictionary({{"/W", QPDFObjectHandle::newInteger(1)}, {"/S", name("/S")}}));

        QPDFObjectHandle pageObject = page.getObjectHandle();
        QPDFObjectHandle annots = pageObject.getKey("/Annots");
        if (!annots.isArray()) {
            annots = QPDFObjectHandle::newArray();
            pageObject.replaceKey("/Annots", annots);
        }
        annots.appendItem(target);
    }

    void placeWidget(QPDFObjectHandle field, const FieldSpec &f)
    {
        widgetKeys(field, f);
        switch (f.kind) {
        case FieldSpec::Kind::CheckBox:
            field.replaceKey("/AS", f.checked ? nameOf(f.exportValue) : name("/Off"));
            field.replaceKey("/AP", onOffAppearance(f, "4", rotationOf(field)));
            break;
        case FieldSpec::Kind::Text:
        case FieldSpec::Kind::ComboBox:
        case FieldSpec::Kind::ListBox:
            textAppearance(field, f);
            break;
        case FieldSpec::Kind::Signature:
            // Empty until signed: only its background and border, if it has them.
            if (f.border.isValid() || f.background.isValid())
                field.replaceKey("/AP", QPDFObjectHandle::newDictionary({{"/N", frameAppearance(f, rotationOf(field))}}));
            break;
        case FieldSpec::Kind::Radio:
            break;
        }
    }

    void addRadioButton(QPDFObjectHandle group, const FieldSpec &f)
    {
        QPDFObjectHandle kid = m_pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Parent", group}}));
        widgetKeys(kid, f);
        kid.replaceKey("/AS", f.checked ? nameOf(f.exportValue) : name("/Off"));
        kid.replaceKey("/AP", onOffAppearance(f, "l", rotationOf(kid)));
        group.getKey("/Kids").appendItem(kid);
        if (f.checked)
            group.replaceKey("/V", nameOf(f.exportValue));
    }

    // The box of a widget's appearance: its /Rect, sides swapped for a quarter turn.
    static QSizeF shownSize(const FieldSpec &f, int rotation)
    {
        const bool quarter = rotation == 90 || rotation == 270;
        return quarter ? f.rect.size().transposed() : f.rect.size();
    }

    // The /AP of a check box or radio button: its background and border (a circle for a
    // radio button), with the ZapfDingbats mark `glyph` centred in the box when on.
    // `rotation` is the widget's /MK /R: the mark is drawn upright in the box as shown.
    QPDFObjectHandle onOffAppearance(const FieldSpec &f, const std::string &glyph, int rotation)
    {
        const QSizeF shown = shownSize(f, rotation);
        const double w = shown.width();
        const double h = shown.height();
        const double size = std::min(w, h) * 0.8;
        const double x = (w - markAdvance(glyph) * size) / 2;
        const double y = (h - 0.7 * size) / 2; // the marks stand about 0.7 em tall
        const QPDFObjectHandle box = QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(0, 0, w, h));
        const QPDFObjectHandle zadb = m_acroForm.getKey("/DR").getKey("/Font").getKey("/ZaDb");
        const QByteArray frame = TextAppearance::frame(shown, f.border, f.background, f.kind == FieldSpec::Kind::Radio);
        QPDFObjectHandle on = m_pdf.newStream(frame.toStdString() + "q 0 g BT /ZaDb " + num(size) + " Tf " + num(x) + " " + num(y) + " Td (" + glyph + ") Tj ET Q\n");
        on.getDict().replaceKey("/BBox", box);
        on.getDict().replaceKey("/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/ZaDb", zadb}})}}));
        QPDFObjectHandle off = m_pdf.newStream(frame.toStdString());
        off.getDict().replaceKey("/BBox", box);
        turn(on, rotation);
        turn(off, rotation);
        return QPDFObjectHandle::newDictionary({{"/N", QPDFObjectHandle::newDictionary({{"/" + f.exportValue.toStdString(), on}, {"/Off", off}})}});
    }

    // An appearance of only the field's background and border (a signature not yet signed).
    QPDFObjectHandle frameAppearance(const FieldSpec &f, int rotation)
    {
        const QSizeF shown = shownSize(f, rotation);
        QPDFObjectHandle n = m_pdf.newStream(TextAppearance::frame(shown, f.border, f.background).toStdString());
        n.getDict().replaceKey("/BBox", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(0, 0, shown.width(), shown.height())));
        turn(n, rotation);
        return n;
    }

    // The text and choice appearances: a formatted value is drawn as the format shows it
    // ($1,234.50), as a reader does, while /V keeps the value itself.
    void textAppearance(QPDFObjectHandle field, const FieldSpec &f)
    {
        textAppearance(field, field, f);
    }

    void textAppearance(QPDFObjectHandle field, QPDFObjectHandle widget, const FieldSpec &f)
    {
        const QString shown = f.kind == FieldSpec::Kind::Text ? FieldFormat::shown(f.format, f.value) : f.value;
        const int rotation = rotationOf(widget);
        const bool quarter = rotation == 90 || rotation == 270;
        const auto r = widget.getKey("/Rect").getArrayAsRectangle();
        const QSizeF box(std::abs(quarter ? r.ury - r.lly : r.urx - r.llx), std::abs(quarter ? r.urx - r.llx : r.ury - r.lly));

        // The font and colour the field asks for, in its /DA (its own, or inherited).
        // The field's own /DA, or a parent's, or else the form's.
        QPDFObjectHandle daObject = m_acroForm.getKey("/DA");
        for (QPDFObjectHandle node = field; node.isDictionary(); node = node.getKey("/Parent"))
            if (node.getKey("/DA").isString()) {
                daObject = node.getKey("/DA");
                break;
            }
        const QString da = daObject.isString() ? QString::fromStdString(daObject.getUTF8Value()) : u"/Helv 0 Tf 0 g"_s;
        static const QRegularExpression tf(u"/([^\\s/]+)\\s+([0-9.]+)\\s+Tf"_s);
        const QRegularExpressionMatch m = tf.match(da);
        QPDFObjectHandle fontDict = m.hasMatch() ? m_acroForm.getKey("/DR").getKey("/Font").getKey("/" + m.captured(1).toStdString()) : QPDFObjectHandle();
        const FontMetrics::Font font = metricsOf(fontDict);

        if (!m.hasMatch() || !font.known || box.isEmpty()) {
            qpdfAppearance(field, widget, f, shown, rotation);
            return;
        }
        TextAppearance::Input in;
        in.box = box;
        in.fontName = m.captured(1).toLatin1();
        in.fontSize = QLocale::c().toDouble(m.captured(2));
        QString colour = da;
        colour.remove(m.capturedStart(), m.capturedLength());
        in.colour = colour.simplified().isEmpty() ? QByteArray("0 g") : colour.simplified().toLatin1();
        in.align = f.align;
        in.multiline = f.kind == FieldSpec::Kind::Text && f.multiline;
        in.comb = f.kind == FieldSpec::Kind::Text && f.comb;
        in.password = f.kind == FieldSpec::Kind::Text && f.password;
        in.maxLength = f.maxLength;
        in.text = shown;
        in.listBox = f.kind == FieldSpec::Kind::ListBox;
        in.items = f.options;
        in.border = f.border;
        in.background = f.background;

        QPDFObjectHandle normal = m_pdf.newStream(TextAppearance::content(in, font).toStdString());
        QPDFObjectHandle dict = normal.getDict();
        dict.replaceKey("/Type", name("/XObject"));
        dict.replaceKey("/Subtype", name("/Form"));
        dict.replaceKey("/BBox", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(0, 0, box.width(), box.height())));
        dict.replaceKey("/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/" + in.fontName.toStdString(), fontDict}})}}));
        turn(normal, rotation);
        QPDFObjectHandle ap = widget.getKey("/AP");
        if (!ap.isDictionary()) {
            ap = QPDFObjectHandle::newDictionary();
            widget.replaceKey("/AP", ap);
        }
        ap.replaceKey("/N", normal);
    }

    // The widths of a field's font, if Blankett can measure it: a simple font with
    // WinAnsiEncoding (or none) and widths of its own, or one of the standard fonts.
    static FontMetrics::Font metricsOf(QPDFObjectHandle font)
    {
        if (!font.isDictionary())
            return {};
        const QPDFObjectHandle subtype = font.getKey("/Subtype");
        if (!subtype.isNameAndEquals("/Type1") && !subtype.isNameAndEquals("/TrueType") && !subtype.isNameAndEquals("/MMType1"))
            return {};
        QPDFObjectHandle encoding = font.getKey("/Encoding");
        if (encoding.isDictionary()) {
            if (encoding.hasKey("/Differences"))
                return {};
            encoding = encoding.getKey("/BaseEncoding");
        }
        if (!encoding.isNull() && !encoding.isNameAndEquals("/WinAnsiEncoding"))
            return {};
        QPDFObjectHandle widths = font.getKey("/Widths");
        QPDFObjectHandle first = font.getKey("/FirstChar");
        if (widths.isArray() && first.isInteger()) {
            FontMetrics::Font f;
            f.known = true;
            QPDFObjectHandle descriptor = font.getKey("/FontDescriptor");
            const QPDFObjectHandle missing = descriptor.isDictionary() ? descriptor.getKey("/MissingWidth") : QPDFObjectHandle();
            f.widths.fill(missing.isNumber() ? missing.getNumericValue() : 0);
            for (int i = 0; i < widths.getArrayNItems(); ++i) {
                const int code = int(first.getIntValue()) + i;
                if (code >= 0 && code < 256 && widths.getArrayItem(i).isNumber())
                    f.widths[size_t(code)] = widths.getArrayItem(i).getNumericValue();
            }
            if (descriptor.isDictionary() && descriptor.getKey("/Ascent").isNumber() && descriptor.getKey("/Descent").isNumber()
                && descriptor.getKey("/Ascent").getNumericValue() > 0) {
                f.ascent = descriptor.getKey("/Ascent").getNumericValue() / 1000;
                f.descent = descriptor.getKey("/Descent").getNumericValue() / 1000;
            }
            return f;
        }
        const QPDFObjectHandle base = font.getKey("/BaseFont");
        return base.isName() ? FontMetrics::standard(QString::fromStdString(base.getName().substr(1))) : FontMetrics::Font();
    }

    // qpdf's drawing, for a font Blankett can't measure: left-aligned, one line. qpdf
    // lays the text out along the box's own axes, so for a turned widget it is given the
    // box as shown (the sides swapped for a quarter turn), and the drawing turned after.
    void qpdfAppearance(QPDFObjectHandle field, QPDFObjectHandle widget, const FieldSpec &f, const QString &shown, int rotation)
    {
        const QPDFObjectHandle value = field.getKey("/V");
        if (shown != f.value)
            field.replaceKey("/V", text(shown));
        const QPDFObjectHandle rect = widget.getKey("/Rect");
        if (rotation == 90 || rotation == 270) {
            const auto r = rect.getArrayAsRectangle();
            widget.replaceKey("/Rect", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(r.llx, r.lly, r.llx + (r.ury - r.lly), r.lly + (r.urx - r.llx))));
        }
        QPDFFormFieldObjectHelper helper(field);
        QPDFAnnotationObjectHelper annotation(widget);
        helper.generateAppearance(annotation);
        widget.replaceKey("/Rect", rect);
        if (shown != f.value)
            field.replaceKey("/V", value);
        if (QPDFObjectHandle normal = widget.getKey("/AP").getKey("/N"); normal.isStream())
            turn(normal, rotation);
    }

    int pageRotation(int page)
    {
        const QPDFObjectHandle rotate = m_pages.at(size_t(page)).getAttribute("/Rotate", false);
        return normalRotation(rotate.isNumber() ? rotate.getNumericValue() : 0);
    }

    static int rotationOf(QPDFObjectHandle widget)
    {
        const QPDFObjectHandle r = widget.getKey("/MK").getKey("/R");
        return normalRotation(r.isNumber() ? r.getNumericValue() : 0);
    }

    static int normalRotation(double degrees)
    {
        const int quarter = int(std::lround(degrees / 90.0));
        return ((quarter % 4) + 4) % 4 * 90;
    }

    // Turns an appearance `rotation` degrees counterclockwise; readers fit the turned box
    // to the widget's /Rect, so no move is needed.
    static void turn(QPDFObjectHandle stream, int rotation)
    {
        static const std::map<int, std::array<int, 4>> matrices = {{90, {0, 1, -1, 0}}, {180, {-1, 0, 0, -1}}, {270, {0, -1, 1, 0}}};
        const auto m = matrices.find(rotation);
        if (m == matrices.end()) {
            stream.getDict().removeKey("/Matrix");
            return;
        }
        QPDFObjectHandle matrix = QPDFObjectHandle::newArray();
        for (int v : m->second)
            matrix.appendItem(QPDFObjectHandle::newInteger(v));
        matrix.appendItem(QPDFObjectHandle::newInteger(0));
        matrix.appendItem(QPDFObjectHandle::newInteger(0));
        stream.getDict().replaceKey("/Matrix", matrix);
    }

    QPDF &m_pdf;
    std::vector<QPDFPageObjectHelper> m_pages;
    QPDFObjectHandle m_acroForm;
    std::vector<QPDFObjectHandle> m_calculated;
};

QPDFObjectHandle objectOf(QPDF &pdf, int obj, int gen)
{
    return pdf.getObject(QPDFObjGen(obj, gen));
}

// `edit`: `fields` is the whole form (the fields read from it, changed or not, and new
// ones); a field read from it that isn't there is removed. Otherwise every field is new.
Result write(const QByteArray &bytes, const QList<FieldSpec> &fields, bool edit, const QList<int> &calculationOrder)
{
    Result result;
    auto fail = [&result](const QString &problem) {
        result.problem = problem;
        result.pdf.clear();
        return result;
    };
    try {
        QPDF pdf;
        pdf.setSuppressWarnings(true);
        pdf.processMemoryFile("form.pdf", bytes.constData(), size_t(bytes.size()));
        if (pdf.isEncrypted())
            return fail(i18nc("@info", "This PDF is encrypted. Blankett changes only PDFs that aren’t."));
        if (isSigned(pdf.getRoot().getKey("/AcroForm").getKey("/Fields")))
            return fail(i18nc("@info", "This PDF is digitally signed. Changing its fields would break its signatures."));
        const FormReader::Form form = edit ? FormReader::read(pdf) : FormReader::Form();
        Writer writer(pdf);
        for (const FieldSpec &f : fields)
            if (const QString problem = writer.check(f); !problem.isEmpty())
                return fail(problem);

        // Each field's object, for the calculation order.
        std::vector<QPDFObjectHandle> objects(size_t(fields.size()), QPDFObjectHandle::newNull());
        QSet<QPDFObjGen> ours;
        QHash<std::pair<int, int>, FieldSpec> old;
        if (edit) {
            auto key = [](const FieldRef &r) {
                return std::pair{r.widget, r.widgetGen};
            };
            for (const FieldSpec &o : form.fields) {
                old.insert(key(o.origin), o);
                ours.insert(QPDFObjGen(o.origin.field, o.origin.fieldGen));
            }
            QSet<std::pair<int, int>> kept;
            for (const FieldSpec &f : fields) {
                if (f.origin.isNew())
                    continue;
                if (!old.contains(key(f.origin)))
                    return fail(i18nc("@info", "The field “%1” isn’t in the file any more. Open it again.", f.name));
                kept.insert(key(f.origin));
            }
            // Removed first, so their names are free for the rest.
            for (const FieldSpec &o : form.fields)
                if (!kept.contains(key(o.origin)))
                    writer.removeWidget(objectOf(pdf, o.origin.field, o.origin.fieldGen), objectOf(pdf, o.origin.widget, o.origin.widgetGen), o);

            // Renamed fields all leave the tree before any goes back, so two fields can
            // swap names. A radio group has one name for all its buttons.
            QHash<std::pair<int, int>, QString> newNames;
            QList<std::pair<int, int>> renamed;
            for (const FieldSpec &f : fields) {
                if (f.origin.isNew())
                    continue;
                const FieldSpec &o = old.value(key(f.origin));
                writer.update(objectOf(pdf, f.origin.field, f.origin.fieldGen), objectOf(pdf, f.origin.widget, f.origin.widgetGen), o, f);
                const std::pair fieldKey{f.origin.field, f.origin.fieldGen};
                if (newNames.contains(fieldKey) && newNames.value(fieldKey) != f.name)
                    return fail(i18nc("@info", "The radio buttons of one group need one name, not “%1” and “%2”.", newNames.value(fieldKey), f.name));
                newNames.insert(fieldKey, f.name);
                if (f.name != o.name && !renamed.contains(fieldKey))
                    renamed << fieldKey;
            }
            for (const auto &[obj, gen] : std::as_const(renamed))
                writer.detach(objectOf(pdf, obj, gen));
            for (const auto &k : std::as_const(renamed))
                if (const QString problem = writer.rename(objectOf(pdf, k.first, k.second), newNames.value(k)); !problem.isEmpty())
                    return fail(problem);
        }
        for (qsizetype i = 0; i < fields.size(); ++i) {
            const FieldSpec &f = fields.at(i);
            if (edit && !f.origin.isNew()) {
                objects[size_t(i)] = objectOf(pdf, f.origin.field, f.origin.fieldGen);
                continue;
            }
            if (const QString problem = writer.add(f, &objects[size_t(i)]); !problem.isEmpty())
                return fail(problem);
            ours.insert(objects[size_t(i)].getObjGen());
        }

        if (!edit) {
            writer.finish();
        } else {
            // A field of the form that calculated without being in /CO (which readers then
            // never work out) is left that way, unless it has only now started calculating.
            QSet<QPDFObjGen> inOrder;
            if (QPDFObjectHandle co = pdf.getRoot().getKey("/AcroForm").getKey("/CO"); co.isArray())
                for (QPDFObjectHandle &e : co.aitems())
                    inOrder.insert(e.getObjGen());
            auto takesPart = [&](qsizetype i) {
                const FieldSpec &f = fields.at(i);
                if (!f.calculates() || objects[size_t(i)].isNull())
                    return false;
                return f.origin.isNew() || inOrder.contains(objects[size_t(i)].getObjGen())
                    || !old.value(std::pair{f.origin.widget, f.origin.widgetGen}).calculates();
            };
            QList<qsizetype> sequence;
            if (calculationOrder.isEmpty()) {
                // As they are, then the ones new to it.
                QHash<QPDFObjGen, qsizetype> indexOf;
                for (qsizetype i = 0; i < fields.size(); ++i)
                    if (takesPart(i))
                        indexOf.insert(objects[size_t(i)].getObjGen(), i);
                if (QPDFObjectHandle co = pdf.getRoot().getKey("/AcroForm").getKey("/CO"); co.isArray())
                    for (QPDFObjectHandle &e : co.aitems())
                        if (indexOf.contains(e.getObjGen()))
                            sequence << indexOf.value(e.getObjGen());
            } else {
                for (int i : calculationOrder)
                    if (i >= 0 && i < fields.size() && takesPart(i))
                        sequence << i;
            }
            for (qsizetype i = 0; i < fields.size(); ++i)
                if (takesPart(i))
                    sequence << i;
            std::vector<QPDFObjectHandle> wanted;
            QSet<QPDFObjGen> seen;
            for (qsizetype i : std::as_const(sequence))
                if (!seen.contains(objects[size_t(i)].getObjGen())) {
                    seen.insert(objects[size_t(i)].getObjGen());
                    wanted.push_back(objects[size_t(i)]);
                }
            writer.order(wanted, ours);
        }
        result.pdf = qpdfBytes(pdf);
    } catch (const std::exception &e) {
        return fail(i18nc("@info", "This file can’t be read as a PDF: %1", QString::fromLocal8Bit(e.what())));
    }
    return result;
}
} // namespace

Result addFields(const QByteArray &bytes, const QList<FieldSpec> &fields)
{
    return write(bytes, fields, false, {});
}

Result writeForm(const QByteArray &bytes, const QList<FieldSpec> &fields, const QList<int> &calculationOrder)
{
    return write(bytes, fields, true, calculationOrder);
}
}
