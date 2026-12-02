// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "formwriter.h"

#include "fieldscripts.h"
#include "qpdfbytes.h"

#include <KLocalizedString>

#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFAnnotationObjectHelper.hh>
#include <qpdf/QPDFExc.hh>
#include <qpdf/QPDFFormFieldObjectHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>

#include <QLocale>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace FormWriter
{
namespace
{
// Field flags (PDF 32000-1:2008, tables 221, 226, 228 and 230).
enum : int {
    ReadOnly = 1 << 0,
    Required = 1 << 1,
    NoExport = 1 << 2,
    Multiline = 1 << 12,
    Password = 1 << 13,
    NoToggleToOff = 1 << 14,
    RadioFlag = 1 << 15,
    Combo = 1 << 17,
    Edit = 1 << 18,
    Sort = 1 << 19,
    MultiSelect = 1 << 21,
    DoNotScroll = 1 << 23,
    Comb = 1 << 24,
    CommitOnSelChange = 1 << 26,
};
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

struct Placed {
    QPDFObjectHandle field;  // the terminal field
    QPDFObjectHandle widget; // its widget for this spec (the field itself, or a kid)
};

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
        if (f.calculation.kind != FieldCalc::Calculation::Kind::None && FieldScripts::forCalculation(f.calculation).isEmpty())
            return i18nc("@info", "The calculation of “%1” can’t be read: %2", f.name, f.calculation.expression);
        return {};
    }

    // Adds one field; a problem if its name is taken.
    QString add(const FieldSpec &f)
    {
        QPDFObjectHandle existing = find(f.name);
        if (!existing.isNull()) {
            const bool radioGroup = f.kind == FieldSpec::Kind::Radio && existing.getKey("/FT").isNameAndEquals("/Btn")
                && (existing.getKey("/Ff").isInteger() && (existing.getKey("/Ff").getIntValue() & RadioFlag));
            if (!radioGroup)
                return i18nc("@info", "There is already a field called “%1”.", f.name);
            addRadioButton(existing, f);
            return {};
        }
        QPDFObjectHandle parent = QPDFObjectHandle::newNull();
        QPDFObjectHandle kids = m_acroForm.getKey("/Fields");
        const QStringList parts = f.name.split(u'.');
        for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
            QPDFObjectHandle node = findIn(kids, parts.at(i));
            if (node.isNull()) {
                node = m_pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/T", text(parts.at(i))}, {"/Kids", QPDFObjectHandle::newArray()}}));
                if (!parent.isNull())
                    node.replaceKey("/Parent", parent);
                kids.appendItem(node);
            } else if (!node.getKey("/Kids").isArray() || node.hasKey("/FT") || node.getKey("/Subtype").isNameAndEquals("/Widget")) {
                return i18nc("@info", "“%1” is already a field, so it can’t also hold “%2”.", parts.mid(0, i + 1).join(u'.'), f.name);
            }
            parent = node;
            kids = node.getKey("/Kids");
        }

        QPDFObjectHandle field = makeField(f, parts.constLast());
        if (!parent.isNull())
            field.replaceKey("/Parent", parent);
        kids.appendItem(field);
        if (f.kind == FieldSpec::Kind::Radio)
            addRadioButton(field, f);
        else
            placeWidget(field, f);
        if (f.kind == FieldSpec::Kind::Text && f.calculation.kind != FieldCalc::Calculation::Kind::None)
            m_calculated.push_back(field);
        return {};
    }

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
            field.replaceKey("/AP", onOffAppearance(f, "4", 0.846));
            break;
        case FieldSpec::Kind::Text:
        case FieldSpec::Kind::ComboBox:
        case FieldSpec::Kind::ListBox:
            textAppearance(field, f);
            break;
        case FieldSpec::Kind::Signature:
        case FieldSpec::Kind::Radio:
            break;
        }
    }

    void addRadioButton(QPDFObjectHandle group, const FieldSpec &f)
    {
        QPDFObjectHandle kid = m_pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Parent", group}}));
        widgetKeys(kid, f);
        kid.replaceKey("/AS", f.checked ? nameOf(f.exportValue) : name("/Off"));
        kid.replaceKey("/AP", onOffAppearance(f, "l", 0.791));
        group.getKey("/Kids").appendItem(kid);
        if (f.checked)
            group.replaceKey("/V", nameOf(f.exportValue));
    }

    // The /AP of a check box or radio button: the ZapfDingbats mark (`glyph`, `advance`
    // ems wide) centred in the box when on, nothing when off.
    QPDFObjectHandle onOffAppearance(const FieldSpec &f, const char *glyph, double advance)
    {
        const double w = f.rect.width();
        const double h = f.rect.height();
        const double size = std::min(w, h) * 0.8;
        const double x = (w - advance * size) / 2;
        const double y = (h - 0.7 * size) / 2; // the marks stand about 0.7 em tall
        const QPDFObjectHandle box = QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(0, 0, w, h));
        const QPDFObjectHandle zadb = m_acroForm.getKey("/DR").getKey("/Font").getKey("/ZaDb");
        QPDFObjectHandle on = m_pdf.newStream("q 0 g BT /ZaDb " + num(size) + " Tf " + num(x) + " " + num(y) + " Td (" + glyph + ") Tj ET Q\n");
        on.getDict().replaceKey("/BBox", box);
        on.getDict().replaceKey("/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/ZaDb", zadb}})}}));
        QPDFObjectHandle off = m_pdf.newStream("");
        off.getDict().replaceKey("/BBox", box);
        return QPDFObjectHandle::newDictionary({{"/N", QPDFObjectHandle::newDictionary({{"/" + f.exportValue.toStdString(), on}, {"/Off", off}})}});
    }

    // qpdf draws the text and choice appearances. A formatted value is drawn as the
    // format shows it ($1,234.50), as a reader does, while /V keeps the value itself.
    void textAppearance(QPDFObjectHandle field, const FieldSpec &f)
    {
        const QPDFObjectHandle value = field.getKey("/V");
        const QString shown = f.kind == FieldSpec::Kind::Text ? FieldFormat::shown(f.format, f.value) : f.value;
        if (shown != f.value)
            field.replaceKey("/V", text(shown));
        QPDFFormFieldObjectHelper helper(field);
        QPDFAnnotationObjectHelper annotation(field);
        helper.generateAppearance(annotation);
        if (shown != f.value)
            field.replaceKey("/V", value);
    }

    QPDF &m_pdf;
    std::vector<QPDFPageObjectHelper> m_pages;
    QPDFObjectHandle m_acroForm;
    std::vector<QPDFObjectHandle> m_calculated;
};
} // namespace

Result addFields(const QByteArray &bytes, const QList<FieldSpec> &fields)
{
    Result result;
    try {
        QPDF pdf;
        pdf.setSuppressWarnings(true);
        pdf.processMemoryFile("form.pdf", bytes.constData(), size_t(bytes.size()));
        if (pdf.isEncrypted()) {
            result.problem = i18nc("@info", "This PDF is encrypted. Blankett adds fields only to PDFs that aren’t.");
            return result;
        }
        if (isSigned(pdf.getRoot().getKey("/AcroForm").getKey("/Fields"))) {
            result.problem = i18nc("@info", "This PDF is digitally signed. Adding fields would break its signatures.");
            return result;
        }
        Writer writer(pdf);
        for (const FieldSpec &f : fields) {
            if (const QString problem = writer.check(f); !problem.isEmpty()) {
                result.problem = problem;
                return result;
            }
        }
        for (const FieldSpec &f : fields) {
            if (const QString problem = writer.add(f); !problem.isEmpty()) {
                result.problem = problem;
                return result;
            }
        }
        writer.finish();
        result.pdf = qpdfBytes(pdf);
    } catch (const std::exception &e) {
        result.problem = i18nc("@info", "This file can’t be read as a PDF: %1", QString::fromLocal8Bit(e.what()));
        result.pdf.clear();
    }
    return result;
}
}
