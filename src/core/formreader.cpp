// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "formreader.h"

#include "fieldflags.h"

#include <KLocalizedString>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>

#include <QHash>
#include <QLocale>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace FormReader
{
namespace
{
QString textOf(const QPDFObjectHandle &o)
{
    return o.isString() ? QString::fromStdString(o.getUTF8Value()) : QString();
}

// A JavaScript action's script, held as a string or a stream.
QString scriptOf(QPDFObjectHandle aa, const char *key)
{
    if (!aa.isDictionary())
        return {};
    QPDFObjectHandle action = aa.getKey(key);
    if (!action.isDictionary())
        return {};
    QPDFObjectHandle js = action.getKey("/JS");
    if (js.isString())
        return QString::fromStdString(js.getUTF8Value());
    if (js.isStream()) {
        const auto data = js.getStreamData(qpdf_dl_generalized);
        return QString::fromUtf8(reinterpret_cast<const char *>(data->getBuffer()), qsizetype(data->getSize()));
    }
    return {};
}

QColor colourOf(QPDFObjectHandle a)
{
    if (!a.isArray())
        return {};
    QList<double> c;
    for (QPDFObjectHandle &v : a.aitems())
        if (v.isNumber())
            c << v.getNumericValue();
    if (c.size() == 1)
        return QColor::fromRgbF(float(c[0]), float(c[0]), float(c[0]));
    if (c.size() == 3)
        return QColor::fromRgbF(float(c[0]), float(c[1]), float(c[2]));
    if (c.size() == 4)
        return QColor::fromCmykF(float(c[0]), float(c[1]), float(c[2]), float(c[3]));
    return {}; // an empty array: transparent
}

// An attribute a field may take from its parents (/FT, /Ff, /V, /DV, /DA, /Q, /MaxLen).
QPDFObjectHandle inherited(QPDFObjectHandle node, const char *key)
{
    for (int depth = 0; node.isDictionary() && depth < 32; ++depth) {
        if (node.hasKey(key))
            return node.getKey(key);
        node = node.getKey("/Parent");
    }
    return QPDFObjectHandle::newNull();
}

// The name of a check box's or radio button's "on" appearance.
QString onStateOf(QPDFObjectHandle widget)
{
    QPDFObjectHandle n = widget.getKey("/AP").getKey("/N");
    if (n.isDictionary())
        for (const std::string &k : n.getKeys())
            if (k != "/Off")
                return QString::fromStdString(k.substr(1));
    return {};
}

class Reader
{
public:
    explicit Reader(QPDF &pdf)
    {
        int index = 0;
        for (QPDFPageObjectHelper &page : QPDFPageDocumentHelper(pdf).getAllPages()) {
            QPDFObjectHandle o = page.getObjectHandle();
            m_pageOf.insert(o.getObjGen().getObj(), index);
            QPDFObjectHandle annots = o.getKey("/Annots");
            if (annots.isArray())
                for (QPDFObjectHandle &a : annots.aitems())
                    if (a.isIndirect())
                        m_annotPage.insert(a.getObjGen().getObj(), index);
            ++index;
        }
    }

    void walk(QPDFObjectHandle kids, const QString &prefix, int depth)
    {
        if (!kids.isArray() || depth > 32)
            return;
        for (QPDFObjectHandle &k : kids.aitems()) {
            if (!k.isDictionary())
                continue;
            const QString partial = textOf(k.getKey("/T"));
            const QString name = prefix.isEmpty() ? partial : partial.isEmpty() ? prefix : prefix + u'.' + partial;
            // A node whose kids are fields (they have names) holds more fields; a node
            // whose kids are only widgets is the field itself.
            bool kidsAreFields = false;
            QPDFObjectHandle sub = k.getKey("/Kids");
            if (sub.isArray())
                for (QPDFObjectHandle &c : sub.aitems())
                    kidsAreFields = kidsAreFields || (c.isDictionary() && c.hasKey("/T"));
            if (kidsAreFields)
                walk(sub, name, depth + 1);
            else
                terminal(k, name);
        }
    }

    Form form;

private:
    int pageOfWidget(const QPDFObjectHandle &w) const
    {
        if (w.isIndirect() && m_annotPage.contains(w.getObjGen().getObj()))
            return m_annotPage.value(w.getObjGen().getObj());
        QPDFObjectHandle p = w.getKey("/P");
        return p.isIndirect() ? m_pageOf.value(p.getObjGen().getObj(), -1) : -1;
    }

    static QRectF rectOf(const QPDFObjectHandle &w)
    {
        QPDFObjectHandle r = w.getKey("/Rect");
        if (!r.isRectangle())
            return {};
        const auto box = r.getArrayAsRectangle();
        return QRectF(QPointF(box.llx, box.lly), QPointF(box.urx, box.ury)).normalized();
    }

    void lock(const QString &name, const QList<QPDFObjectHandle> &widgets, const QString &reason)
    {
        for (const QPDFObjectHandle &w : widgets) {
            const int page = pageOfWidget(w);
            if (page >= 0)
                form.locked << LockedField{name, page, rectOf(w), reason};
        }
        if (widgets.isEmpty())
            form.locked << LockedField{name, -1, {}, reason};
    }

    void terminal(QPDFObjectHandle field, const QString &name)
    {
        QList<QPDFObjectHandle> widgets;
        if (field.getKey("/Subtype").isNameAndEquals("/Widget"))
            widgets << field;
        else if (field.getKey("/Kids").isArray())
            for (QPDFObjectHandle &w : field.getKey("/Kids").aitems())
                if (w.isDictionary())
                    widgets << w;

        QPDFObjectHandle ft = inherited(field, "/FT");
        QPDFObjectHandle ffObject = inherited(field, "/Ff");
        const int ff = ffObject.isInteger() ? int(ffObject.getIntValue()) : 0;

        FieldSpec base;
        base.name = name;
        base.tooltip = textOf(field.getKey("/TU"));
        base.required = ff & FieldFlags::Required;
        base.readOnly = ff & FieldFlags::ReadOnly;
        base.noExport = ff & FieldFlags::NoExport;
        base.origin.field = field.getObjGen().getObj();
        base.origin.fieldGen = field.getObjGen().getGen();

        if (ft.isNameAndEquals("/Btn")) {
            if (ff & FieldFlags::PushButton)
                return lock(name, widgets, i18nc("@info:tooltip", "A button, which Blankett doesn’t edit yet."));
            base.kind = (ff & FieldFlags::Radio) ? FieldSpec::Kind::Radio : FieldSpec::Kind::CheckBox;
        } else if (ft.isNameAndEquals("/Tx")) {
            base.kind = FieldSpec::Kind::Text;
        } else if (ft.isNameAndEquals("/Ch")) {
            base.kind = (ff & FieldFlags::Combo) ? FieldSpec::Kind::ComboBox : FieldSpec::Kind::ListBox;
        } else if (ft.isNameAndEquals("/Sig")) {
            base.kind = FieldSpec::Kind::Signature;
        } else {
            return lock(name, widgets, i18nc("@info:tooltip", "A field of a kind Blankett doesn’t know."));
        }
        if (name.isEmpty())
            return lock(name, widgets, i18nc("@info:tooltip", "A field with no name."));
        if (widgets.isEmpty())
            return; // nothing on any page to show or edit
        if (base.kind != FieldSpec::Kind::Radio && widgets.size() > 1)
            return lock(name, widgets, i18nc("@info:tooltip", "Shown in more than one place, which Blankett doesn’t edit yet."));
        for (const QPDFObjectHandle &w : std::as_const(widgets))
            if (pageOfWidget(w) < 0 || rectOf(w).isEmpty())
                return lock(name, widgets, i18nc("@info:tooltip", "Not placed on a page."));

        // What's typed and how it's shown.
        QPDFObjectHandle da = inherited(field, "/DA");
        if (da.isString()) {
            static const QRegularExpression size(u"([0-9.]+)\\s+Tf"_s);
            if (const QRegularExpressionMatch m = size.match(QString::fromStdString(da.getUTF8Value())); m.hasMatch())
                base.fontSize = QLocale::c().toDouble(m.captured(1));
        }
        QPDFObjectHandle q = inherited(field, "/Q");
        base.align = FieldSpec::Align(q.isInteger() ? std::clamp(int(q.getIntValue()), 0, 2) : 0);
        QPDFObjectHandle v = inherited(field, "/V");

        switch (base.kind) {
        case FieldSpec::Kind::Text: {
            base.multiline = ff & FieldFlags::Multiline;
            base.password = ff & FieldFlags::Password;
            base.doNotScroll = ff & FieldFlags::DoNotScroll;
            base.comb = ff & FieldFlags::Comb;
            QPDFObjectHandle maxLen = inherited(field, "/MaxLen");
            base.maxLength = maxLen.isInteger() ? int(maxLen.getIntValue()) : 0;
            base.value = textOf(v);

            QPDFObjectHandle aa = field.getKey("/AA");
            const QString k = scriptOf(aa, "/K");
            const QString f = scriptOf(aa, "/F");
            const QString val = scriptOf(aa, "/V");
            const QString c = scriptOf(aa, "/C");
            base.format = FieldFormat::parse(k, f, val);
            base.calculation = FieldCalc::parse(c);
            // Each script there must be one Blankett reads; otherwise they are all kept as
            // they are, and only the rest of the field can change.
            auto known = [](const QString &script, bool ok) {
                return script.trimmed().isEmpty() || ok;
            };
            const FieldFormat::Rule range = FieldFormat::parse({}, {}, val);
            base.customScripts = !known(k, FieldFormat::parse(k, {}, {}).kind != FieldFormat::Rule::Kind::None)
                || !known(f, FieldFormat::parse({}, f, {}).kind != FieldFormat::Rule::Kind::None) || !known(val, range.minimum || range.maximum)
                || !known(c, base.calculation.kind != FieldCalc::Calculation::Kind::None);
            base.ownCalculation = !c.trimmed().isEmpty() && base.calculation.kind == FieldCalc::Calculation::Kind::None;
            break;
        }
        case FieldSpec::Kind::ComboBox:
        case FieldSpec::Kind::ListBox: {
            base.editable = ff & FieldFlags::Edit;
            base.sorted = ff & FieldFlags::Sort;
            base.multiSelect = ff & FieldFlags::MultiSelect;
            QPDFObjectHandle opt = field.getKey("/Opt");
            if (opt.isArray())
                for (QPDFObjectHandle &o : opt.aitems()) {
                    if (!o.isString())
                        return lock(name, widgets, i18nc("@info:tooltip", "A list whose items have separate export values, which Blankett doesn’t edit yet."));
                    base.options << textOf(o);
                }
            base.value = v.isArray() && v.getArrayNItems() > 0 ? textOf(v.getArrayItem(0)) : textOf(v);
            break;
        }
        default:
            break;
        }

        for (QPDFObjectHandle w : std::as_const(widgets)) {
            FieldSpec s = base;
            s.page = pageOfWidget(w);
            s.rect = rectOf(w);
            s.origin.widget = w.getObjGen().getObj();
            s.origin.widgetGen = w.getObjGen().getGen();
            QPDFObjectHandle mk = w.getKey("/MK");
            s.border = mk.isDictionary() ? colourOf(mk.getKey("/BC")) : QColor();
            s.background = mk.isDictionary() ? colourOf(mk.getKey("/BG")) : QColor();
            if (s.kind == FieldSpec::Kind::CheckBox || s.kind == FieldSpec::Kind::Radio) {
                const QString on = onStateOf(w);
                s.exportValue = on.isEmpty() ? u"Yes"_s : on;
                if (s.kind == FieldSpec::Kind::CheckBox)
                    s.checked = v.isName() && v.getName() == "/" + s.exportValue.toStdString();
                else
                    s.checked = w.getKey("/AS").isName() && w.getKey("/AS").getName() == "/" + s.exportValue.toStdString();
            }
            form.fields << s;
        }
    }

    QHash<int, int> m_pageOf;     // page object -> index
    QHash<int, int> m_annotPage;  // annotation object -> page index
};
} // namespace

Form read(QPDF &pdf)
{
    Reader reader(pdf);
    QPDFObjectHandle acroForm = pdf.getRoot().getKey("/AcroForm");
    if (acroForm.isDictionary()) {
        reader.form.hasXfa = acroForm.hasKey("/XFA");
        reader.walk(acroForm.getKey("/Fields"), QString(), 0);
        QPDFObjectHandle co = acroForm.getKey("/CO");
        if (co.isArray()) {
            QHash<std::pair<int, int>, int> indexOf;
            for (qsizetype i = 0; i < reader.form.fields.size(); ++i) {
                const FieldRef &o = reader.form.fields.at(i).origin;
                indexOf.insert({o.field, o.fieldGen}, int(i));
            }
            for (QPDFObjectHandle &entry : co.aitems()) {
                if (!entry.isIndirect())
                    continue;
                const auto i = indexOf.constFind({entry.getObjGen().getObj(), entry.getObjGen().getGen()});
                if (i != indexOf.constEnd() && reader.form.fields.at(*i).calculates() && !reader.form.calculationOrder.contains(*i))
                    reader.form.calculationOrder << *i;
            }
        }
    }
    return reader.form;
}

Form read(const QByteArray &bytes)
{
    try {
        QPDF pdf;
        pdf.setSuppressWarnings(true);
        pdf.processMemoryFile("form.pdf", bytes.constData(), size_t(bytes.size()));
        return read(pdf);
    } catch (const std::exception &e) {
        Form f;
        f.problem = i18nc("@info", "This file can’t be read as a PDF: %1", QString::fromLocal8Bit(e.what()));
        return f;
    }
}
}
