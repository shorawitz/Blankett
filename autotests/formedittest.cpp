// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// A form's own fields read back (FormReader) and changed in place (FormWriter::writeForm):
// only what changed is written, and what Blankett doesn't model stays.

#include "formreader.h"
#include "formwriter.h"
#include "pdffixture.h"

#include <qpdf/QPDFFormFieldObjectHelper.hh>

#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
FieldSpec spec(FieldSpec::Kind kind, const QString &name, double x, double y, double w = 150, double h = 20)
{
    FieldSpec f;
    f.kind = kind;
    f.name = name;
    f.rect = QRectF(x, y, w, h);
    return f;
}

// An open document; qpdf reads from the bytes as it goes, so they are kept with it.
struct Opened {
    QByteArray bytes;
    std::unique_ptr<QPDF> pdf = std::make_unique<QPDF>();
    // The field (not a radio button's widget) with this full name, from /Fields.
    QPDFObjectHandle field(const std::string &fullName)
    {
        return find(acroForm().getKey("/Fields"), "", fullName);
    }
    static QPDFObjectHandle find(QPDFObjectHandle kids, const std::string &prefix, const std::string &fullName)
    {
        if (kids.isArray())
            for (QPDFObjectHandle &k : kids.aitems()) {
                if (!k.getKey("/T").isString())
                    continue;
                const std::string name = prefix.empty() ? k.getKey("/T").getUTF8Value() : prefix + "." + k.getKey("/T").getUTF8Value();
                if (name == fullName)
                    return k;
                if (QPDFObjectHandle f = find(k.getKey("/Kids"), name, fullName); !f.isNull())
                    return f;
            }
        return QPDFObjectHandle::newNull();
    }
    QPDFObjectHandle acroForm() { return pdf->getRoot().getKey("/AcroForm"); }
};

Opened open(const QByteArray &bytes)
{
    Opened o;
    o.bytes = bytes;
    o.pdf->processMemoryFile("t.pdf", o.bytes.constData(), size_t(o.bytes.size()));
    return o;
}

std::string streamOf(QPDFObjectHandle stream)
{
    auto data = stream.getStreamData(qpdf_dl_all);
    return std::string(reinterpret_cast<const char *>(data->getBuffer()), data->getSize());
}

std::string contentsOf(const QByteArray &bytes)
{
    Opened o = open(bytes);
    std::string all;
    for (QPDFPageObjectHelper &p : QPDFPageDocumentHelper(*o.pdf).getAllPages())
        for (QPDFObjectHandle &s : p.getPageContents())
            all += streamOf(s);
    return all;
}

FieldSpec *named(QList<FieldSpec> &fields, const QString &name)
{
    for (FieldSpec &f : fields)
        if (f.name == name)
            return &f;
    return nullptr;
}

QStringList coNames(Opened &o)
{
    QStringList names;
    QPDFObjectHandle co = o.acroForm().getKey("/CO");
    if (co.isArray())
        for (QPDFObjectHandle &f : co.aitems())
            names << QString::fromStdString(QPDFFormFieldObjectHelper(f).getFullyQualifiedName());
    return names;
}

// A form made by Blankett: a money field "Price" (required), "Qty" (whole number, 1 to
// 99), "Total" = Qty * Price, "Notes" (several lines), a check box, a radio group "Size"
// (Small, Large: Large chosen), a drop-down and an item group "Item.1", "Item.2".
QByteArray makeForm()
{
    FieldSpec price = spec(FieldSpec::Kind::Text, u"Price"_s, 150, 690);
    price.format.kind = FieldFormat::Rule::Kind::Number;
    price.format.currency = u"$"_s;
    price.required = true;
    price.tooltip = u"Unit price"_s;
    price.fontSize = 10;
    price.align = FieldSpec::Align::Right;
    FieldSpec qty = spec(FieldSpec::Kind::Text, u"Qty"_s, 150, 660);
    qty.format.kind = FieldFormat::Rule::Kind::Number;
    qty.format.decimals = 0;
    qty.format.minimum = 1;
    qty.format.maximum = 99;
    FieldSpec total = spec(FieldSpec::Kind::Text, u"Total"_s, 150, 630);
    total.readOnly = true;
    total.calculation.kind = FieldCalc::Calculation::Kind::Notation;
    total.calculation.expression = u"Qty * Price"_s;
    FieldSpec notes = spec(FieldSpec::Kind::Text, u"Notes"_s, 150, 500, 300, 100);
    notes.multiline = true;
    notes.maxLength = 200;
    notes.value = u"None"_s;
    FieldSpec agree = spec(FieldSpec::Kind::CheckBox, u"Agree"_s, 150, 470, 14, 14);
    agree.exportValue = u"On"_s;
    FieldSpec small = spec(FieldSpec::Kind::Radio, u"Size"_s, 150, 440, 14, 14);
    small.exportValue = u"Small"_s;
    FieldSpec large = spec(FieldSpec::Kind::Radio, u"Size"_s, 200, 440, 14, 14);
    large.exportValue = u"Large"_s;
    large.checked = true;
    FieldSpec colour = spec(FieldSpec::Kind::ComboBox, u"Colour"_s, 150, 400);
    colour.options = {u"Red"_s, u"Green"_s};
    colour.editable = true;
    const FormWriter::Result r = FormWriter::addFields(makePlainPdf(), {price, qty, total, notes, agree, small, large, colour,
                                                                        spec(FieldSpec::Kind::Text, u"Item.1"_s, 150, 300),
                                                                        spec(FieldSpec::Kind::Text, u"Item.2"_s, 150, 270)});
    return r.pdf;
}
} // namespace

class FormEditTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void readsWhatWasWritten()
    {
        const FormReader::Form form = FormReader::read(makeForm());
        QVERIFY(form.ok());
        QVERIFY(form.locked.isEmpty());
        QList<FieldSpec> fields = form.fields;
        QCOMPARE(fields.size(), 10);

        FieldSpec *price = named(fields, u"Price"_s);
        QVERIFY(price);
        QCOMPARE(price->kind, FieldSpec::Kind::Text);
        QCOMPARE(price->rect, QRectF(150, 690, 150, 20));
        QVERIFY(price->required);
        QCOMPARE(price->tooltip, u"Unit price"_s);
        QCOMPARE(price->fontSize, 10.0);
        QCOMPARE(price->align, FieldSpec::Align::Right);
        QCOMPARE(price->format.kind, FieldFormat::Rule::Kind::Number);
        QCOMPARE(price->format.currency, u"$"_s);
        QVERIFY(!price->customScripts);
        QVERIFY(!price->origin.isNew());

        FieldSpec *qty = named(fields, u"Qty"_s);
        QCOMPARE(qty->format.minimum, std::optional(1.0));
        QCOMPARE(qty->format.maximum, std::optional(99.0));
        FieldSpec *total = named(fields, u"Total"_s);
        QVERIFY(total->readOnly);
        QCOMPARE(total->calculation.expression, u"Qty * Price"_s);
        FieldSpec *notes = named(fields, u"Notes"_s);
        QVERIFY(notes->multiline);
        QCOMPARE(notes->maxLength, 200);
        QCOMPARE(notes->value, u"None"_s);
        FieldSpec *agree = named(fields, u"Agree"_s);
        QCOMPARE(agree->kind, FieldSpec::Kind::CheckBox);
        QCOMPARE(agree->exportValue, u"On"_s);
        QVERIFY(!agree->checked);
        FieldSpec *colour = named(fields, u"Colour"_s);
        QCOMPARE(colour->kind, FieldSpec::Kind::ComboBox);
        QCOMPARE(colour->options, QStringList({u"Red"_s, u"Green"_s}));
        QVERIFY(colour->editable);
        QVERIFY(named(fields, u"Item.1"_s));

        int radios = 0;
        for (const FieldSpec &f : std::as_const(fields))
            if (f.kind == FieldSpec::Kind::Radio) {
                ++radios;
                QCOMPARE(f.name, u"Size"_s);
                QCOMPARE(f.checked, f.exportValue == u"Large"_s);
            }
        QCOMPARE(radios, 2);
    }

    // Writing the form back as it was read changes nothing that matters: the same fields
    // and the same appearance streams (nothing is drawn again).
    void unchangedStaysTheSame()
    {
        const QByteArray original = makeForm();
        const FormReader::Form form = FormReader::read(original);
        const FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened before = open(original);
        Opened after = open(r.pdf);
        QCOMPARE(streamOf(after.field("Price").getKey("/AP").getKey("/N")), streamOf(before.field("Price").getKey("/AP").getKey("/N")));
        QCOMPARE(after.field("Price").getKey("/AP").getKey("/N").getObjGen(), before.field("Price").getKey("/AP").getKey("/N").getObjGen());
        QCOMPARE(FormReader::read(r.pdf).fields.size(), form.fields.size());
        QCOMPARE(coNames(after), QStringList({u"Total"_s}));
        QCOMPARE(contentsOf(r.pdf), contentsOf(original));
    }

    // Moving a field and changing its format keeps what Blankett doesn't model.
    void changeKeepsTheRest()
    {
        // Give "Price" things Blankett doesn't know: a rotation, a focus action, a key.
        QByteArray original;
        {
            Opened o = open(makeForm());
            QPDFObjectHandle price = o.field("Price");
            price.getKey("/MK").replaceKey("/R", QPDFObjectHandle::newInteger(90));
            price.getKey("/AA").replaceKey("/Fo", QPDFObjectHandle::newDictionary({{"/S", QPDFObjectHandle::newName("/JavaScript")}, {"/JS", QPDFObjectHandle::newString("app.beep(0);")}}));
            price.replaceKey("/F", QPDFObjectHandle::newInteger(4 | 32)); // printed, no view
            original = bytesOf(*o.pdf);
        }
        FormReader::Form form = FormReader::read(original);
        FieldSpec *price = named(form.fields, u"Price"_s);
        price->rect.translate(10, -5);
        price->format.decimals = 0;
        price->required = false;
        const FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));

        Opened o = open(r.pdf);
        QPDFObjectHandle field = o.field("Price");
        QCOMPARE(field.getKey("/MK").getKey("/R").getIntValue(), 90);
        QCOMPARE(field.getKey("/AA").getKey("/Fo").getKey("/JS").getUTF8Value(), std::string("app.beep(0);"));
        QCOMPARE(field.getKey("/F").getIntValue(), 4 | 32);
        QCOMPARE(field.getKey("/AA").getKey("/F").getKey("/JS").getUTF8Value(), std::string("AFNumber_Format(0, 0, 0, 0, \"$\", true);"));
        QVERIFY(!(field.getKey("/Ff").getIntValue() & 2));
        const auto rect = field.getKey("/Rect").getArrayAsRectangle();
        QCOMPARE(rect.llx, 160.0);
        QCOMPARE(rect.lly, 685.0);
        QCOMPARE(contentsOf(r.pdf), contentsOf(original));
    }

    void renameAndSwap()
    {
        const QByteArray original = makeForm();
        FormReader::Form form = FormReader::read(original);
        FieldSpec *price = named(form.fields, u"Price"_s);
        FieldSpec *qty = named(form.fields, u"Qty"_s);
        const FieldRef priceRef = price->origin;
        price->name = u"Qty"_s;
        qty->name = u"Price"_s;
        // Into a group, and out of one (its group goes when empty).
        named(form.fields, u"Notes"_s)->name = u"Order.Notes"_s;
        named(form.fields, u"Item.1"_s)->name = u"First"_s;
        named(form.fields, u"Item.2"_s)->name = u"Second"_s;
        const FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));

        FormReader::Form back = FormReader::read(r.pdf);
        QCOMPARE(named(back.fields, u"Qty"_s)->origin, priceRef);
        QCOMPARE(named(back.fields, u"Qty"_s)->format.currency, u"$"_s);
        QVERIFY(named(back.fields, u"Order.Notes"_s));
        QVERIFY(named(back.fields, u"First"_s) && named(back.fields, u"Second"_s));
        Opened o = open(r.pdf);
        QPDFObjectHandle fields = o.acroForm().getKey("/Fields");
        for (QPDFObjectHandle &f : fields.aitems())
            QVERIFY(f.getKey("/T").getUTF8Value() != "Item");
    }

    // A field that takes its type and font from its group keeps them when renamed out of it.
    void renameKeepsWhatWasInherited()
    {
        QByteArray original;
        {
            Opened o = open(makeForm());
            QPDFObjectHandle item = o.field("Item");
            item.replaceKey("/FT", QPDFObjectHandle::newName("/Tx"));
            item.replaceKey("/DA", QPDFObjectHandle::newString("/Helv 9 Tf 0 g"));
            for (const char *n : {"Item.1", "Item.2"}) {
                o.field(n).removeKey("/FT");
                o.field(n).removeKey("/DA");
            }
            original = bytesOf(*o.pdf);
        }
        FormReader::Form form = FormReader::read(original);
        QCOMPARE(named(form.fields, u"Item.1"_s)->kind, FieldSpec::Kind::Text);
        QCOMPARE(named(form.fields, u"Item.1"_s)->fontSize, 9.0);
        named(form.fields, u"Item.1"_s)->name = u"Solo"_s;
        const FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        FormReader::Form back = FormReader::read(r.pdf);
        FieldSpec *solo = named(back.fields, u"Solo"_s);
        QVERIFY(solo);
        QCOMPARE(solo->kind, FieldSpec::Kind::Text);
        QCOMPARE(solo->fontSize, 9.0);
        QVERIFY(named(back.fields, u"Item.2"_s));
    }

    void renameIntoATakenName()
    {
        const QByteArray original = makeForm();
        FormReader::Form form = FormReader::read(original);
        named(form.fields, u"Notes"_s)->name = u"Price"_s;
        QVERIFY(!FormWriter::writeForm(original, form.fields).ok());
    }

    void removeFields()
    {
        const QByteArray original = makeForm();
        FormReader::Form form = FormReader::read(original);
        QList<FieldSpec> kept;
        for (const FieldSpec &f : std::as_const(form.fields))
            if (f.name != u"Total"_s && f.name != u"Item.1"_s && f.name != u"Item.2"_s && !(f.kind == FieldSpec::Kind::Radio && f.exportValue == u"Large"_s))
                kept << f;
        const FormWriter::Result r = FormWriter::writeForm(original, kept);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QVERIFY(o.field("Total").isNull());
        QVERIFY(coNames(o).isEmpty());
        QPDFObjectHandle annots = QPDFPageDocumentHelper(*o.pdf).getAllPages().at(0).getObjectHandle().getKey("/Annots");
        QCOMPARE(annots.getArrayNItems(), int(kept.size()));
        // The chosen radio button went, so none is chosen; the group stays with one.
        QPDFObjectHandle size = o.field("Size");
        QCOMPARE(size.getKey("/V").getName(), std::string("/Off"));
        QCOMPARE(size.getKey("/Kids").getArrayNItems(), 1);
        // "Item" went with both its fields.
        for (QPDFObjectHandle &f : o.acroForm().getKey("/Fields").aitems())
            QVERIFY(f.getKey("/T").getUTF8Value() != "Item");
    }

    void radioAndCheckBox()
    {
        const QByteArray original = makeForm();
        FormReader::Form form = FormReader::read(original);
        for (FieldSpec &f : form.fields) {
            if (f.kind == FieldSpec::Kind::Radio && f.exportValue == u"Large"_s) {
                f.exportValue = u"Big"_s; // the chosen one, renamed
            } else if (f.kind == FieldSpec::Kind::CheckBox) {
                f.exportValue = u"Yes"_s;
                f.checked = true;
            }
        }
        const FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QPDFObjectHandle size = o.field("Size");
        QCOMPARE(size.getKey("/V").getName(), std::string("/Big"));
        bool found = false;
        for (QPDFObjectHandle &kid : size.getKey("/Kids").aitems())
            if (kid.getKey("/AP").getKey("/N").hasKey("/Big")) {
                found = true;
                QVERIFY(!kid.getKey("/AP").getKey("/N").hasKey("/Large"));
                QCOMPARE(kid.getKey("/AS").getName(), std::string("/Big"));
            }
        QVERIFY(found);
        QPDFObjectHandle agree = o.field("Agree");
        QCOMPARE(agree.getKey("/V").getName(), std::string("/Yes"));
        QCOMPARE(agree.getKey("/AS").getName(), std::string("/Yes"));
        QVERIFY(agree.getKey("/AP").getKey("/N").hasKey("/Yes"));

        // Choosing the other button turns the first off.
        FormReader::Form again = FormReader::read(r.pdf);
        for (FieldSpec &f : again.fields)
            if (f.kind == FieldSpec::Kind::Radio)
                f.checked = f.exportValue == u"Small"_s;
        const FormWriter::Result r2 = FormWriter::writeForm(r.pdf, again.fields);
        QVERIFY2(r2.ok(), qPrintable(r2.problem));
        for (const FieldSpec &f : FormReader::read(r2.pdf).fields)
            if (f.kind == FieldSpec::Kind::Radio)
                QCOMPARE(f.checked, f.exportValue == u"Small"_s);
    }

    // Colouring a form's own check box draws it again, with the mark the form chose; a
    // mark Blankett doesn't know leaves the drawing as it was.
    void buttonColours()
    {
        auto onStream = [](QPDFObjectHandle widget, const std::string &state) {
            return streamOf(widget.getKey("/AP").getKey("/N").getKey(state));
        };
        QByteArray original;
        {
            Opened o = open(makeForm());
            QPDFObjectHandle agree = o.field("Agree");
            agree.getKey("/MK").replaceKey("/CA", QPDFObjectHandle::newString("8")); // a cross
            agree.getKey("/AP").replaceKey("/D", agree.getKey("/AP").getKey("/N"));
            original = bytesOf(*o.pdf);
        }
        FormReader::Form form = FormReader::read(original);
        for (FieldSpec &f : form.fields)
            if (f.kind == FieldSpec::Kind::CheckBox || f.kind == FieldSpec::Kind::Radio) {
                f.background = QColor(255, 255, 0);
                f.border = QColor(0, 0, 0);
            }
        FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        {
            Opened o = open(r.pdf);
            QPDFObjectHandle agree = o.field("Agree");
            QCOMPARE(agree.getKey("/MK").getKey("/BG").getArrayNItems(), 3);
            QVERIFY(agree.getKey("/BS").isDictionary());
            const std::string on = onStream(agree, "/On");
            QVERIFY2(on.find("1 1 0 rg") != std::string::npos, on.c_str());
            QVERIFY2(on.find("(8) Tj") != std::string::npos, on.c_str());
            QVERIFY(onStream(agree, "/Off").find("1 1 0 rg") != std::string::npos);
            QVERIFY(!agree.getKey("/AP").hasKey("/D"));
            for (QPDFObjectHandle &kid : o.field("Size").getKey("/Kids").aitems())
                QVERIFY(streamOf(kid.getKey("/AP").getKey("/N").getKey("/Off")).find(" c\n") != std::string::npos); // a circle
        }
        // Read back the same, and taken off again.
        FormReader::Form again = FormReader::read(r.pdf);
        QCOMPARE(named(again.fields, u"Agree"_s)->background, QColor(255, 255, 0));
        for (FieldSpec &f : again.fields)
            f.background = f.border = QColor();
        r = FormWriter::writeForm(r.pdf, again.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        {
            Opened o = open(r.pdf);
            QVERIFY(!o.field("Agree").getKey("/MK").hasKey("/BG"));
            QVERIFY(onStream(o.field("Agree"), "/On").find(" rg") == std::string::npos);
        }

        // A mark Blankett has no metrics for: the form's drawing is kept.
        QByteArray odd;
        {
            Opened o = open(makeForm());
            o.field("Agree").getKey("/MK").replaceKey("/CA", QPDFObjectHandle::newString("q"));
            odd = bytesOf(*o.pdf);
        }
        FormReader::Form oddForm = FormReader::read(odd);
        named(oddForm.fields, u"Agree"_s)->background = QColor(255, 255, 0);
        r = FormWriter::writeForm(odd, oddForm.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QCOMPARE(o.field("Agree").getKey("/MK").getKey("/BG").getArrayNItems(), 3);
        QVERIFY(onStream(o.field("Agree"), "/On").find(" rg") == std::string::npos);
    }

    void radioGroupNeedsOneName()
    {
        const QByteArray original = makeForm();
        FormReader::Form form = FormReader::read(original);
        for (FieldSpec &f : form.fields)
            if (f.kind == FieldSpec::Kind::Radio && f.exportValue == u"Small"_s)
                f.name = u"Other"_s;
        QVERIFY(!FormWriter::writeForm(original, form.fields).ok());
        // Renaming every button renames the group.
        for (FieldSpec &f : form.fields)
            if (f.kind == FieldSpec::Kind::Radio)
                f.name = u"Shirt"_s;
        const FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QVERIFY(!o.field("Shirt").isNull());
        QVERIFY(o.field("Size").isNull());
    }

    void calculationOrder()
    {
        const QByteArray original = makeForm();
        FormReader::Form form = FormReader::read(original);
        // Notes starts calculating: it joins the end; Total keeps its place.
        FieldSpec *notes = named(form.fields, u"Notes"_s);
        notes->calculation.kind = FieldCalc::Calculation::Kind::Simple;
        notes->calculation.operation = u"SUM"_s;
        notes->calculation.fields = {u"Qty"_s};
        named(form.fields, u"Total"_s)->calculation.expression = u"Qty * Price * 2"_s;
        FieldSpec added = spec(FieldSpec::Kind::Text, u"Tax"_s, 300, 630, 80, 20);
        added.calculation.kind = FieldCalc::Calculation::Kind::Notation;
        added.calculation.expression = u"Total * 0.1"_s;
        QList<FieldSpec> fields = form.fields;
        fields << added;
        FormWriter::Result r = FormWriter::writeForm(original, fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QCOMPARE(coNames(o), QStringList({u"Total"_s, u"Notes"_s, u"Tax"_s}));
        QCOMPARE(FieldCalc::parse(QString::fromStdString(o.field("Total").getKey("/AA").getKey("/C").getKey("/JS").getUTF8Value())).expression,
                 u"Qty * Price * 2"_s);

        // Total stops calculating: it leaves the order.
        FormReader::Form again = FormReader::read(r.pdf);
        named(again.fields, u"Total"_s)->calculation = FieldCalc::Calculation();
        r = FormWriter::writeForm(r.pdf, again.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o2 = open(r.pdf);
        QCOMPARE(coNames(o2), QStringList({u"Notes"_s, u"Tax"_s}));
        QVERIFY(!o2.field("Total").getKey("/AA").isDictionary() || !o2.field("Total").getKey("/AA").hasKey("/C"));
    }

    // The order set in the window is the order written; the reader gives it back.
    void reorderCalculations()
    {
        const QByteArray original = makeForm();
        FormReader::Form form = FormReader::read(original);
        QList<FieldSpec> fields = form.fields;
        FieldSpec tax = spec(FieldSpec::Kind::Text, u"Tax"_s, 300, 630, 80, 20);
        tax.calculation.kind = FieldCalc::Calculation::Kind::Notation;
        tax.calculation.expression = u"Total * 0.1"_s;
        FieldSpec grand = spec(FieldSpec::Kind::Text, u"Grand"_s, 300, 600, 80, 20);
        grand.calculation.kind = FieldCalc::Calculation::Kind::Notation;
        grand.calculation.expression = u"Total + Tax"_s;
        fields << grand << tax;
        auto at = [&](const QString &name) {
            for (qsizetype i = 0; i < fields.size(); ++i)
                if (fields.at(i).name == name)
                    return int(i);
            return -1;
        };
        // Grand was added before Tax, but goes after it.
        FormWriter::Result r = FormWriter::writeForm(original, fields, {at(u"Total"_s), at(u"Tax"_s), at(u"Grand"_s)});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        {
            Opened o = open(r.pdf);
            QCOMPARE(coNames(o), QStringList({u"Total"_s, u"Tax"_s, u"Grand"_s}));
        }

        FormReader::Form again = FormReader::read(r.pdf);
        QStringList read;
        for (int i : std::as_const(again.calculationOrder))
            read << again.fields.at(i).name;
        QCOMPARE(read, QStringList({u"Total"_s, u"Tax"_s, u"Grand"_s}));

        // Moved: the first last.
        QList<int> order = again.calculationOrder;
        order.append(order.takeFirst());
        r = FormWriter::writeForm(r.pdf, again.fields, order);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QCOMPARE(coNames(o), QStringList({u"Tax"_s, u"Grand"_s, u"Total"_s}));
        // Fields the order leaves out follow, in the order of the fields.
        r = FormWriter::writeForm(r.pdf, FormReader::read(r.pdf).fields, {});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened kept = open(r.pdf);
        QCOMPARE(coNames(kept), QStringList({u"Tax"_s, u"Grand"_s, u"Total"_s}));
    }

    // Locked fields keep their places in /CO; Blankett's fields take the places theirs had.
    void lockedKeepTheirPlaceInTheOrder()
    {
        QByteArray original;
        {
            Opened o = open(makeForm());
            QPDF &pdf = *o.pdf;
            QPDFObjectHandle page = QPDFPageDocumentHelper(pdf).getAllPages().at(0).getObjectHandle();
            // A calculated field shown twice: locked.
            QPDFObjectHandle twice = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary(
                {{"/FT", QPDFObjectHandle::newName("/Tx")}, {"/T", QPDFObjectHandle::newUnicodeString("Copy")}, {"/Kids", QPDFObjectHandle::newArray()},
                 {"/AA", QPDFObjectHandle::newDictionary({{"/C", QPDFObjectHandle::newDictionary({{"/S", QPDFObjectHandle::newName("/JavaScript")},
                                                                                                    {"/JS", QPDFObjectHandle::newString("AFSimple_Calculate(\"SUM\", new Array (\"Qty\"));")}})}})}}));
            for (double y : {150.0, 200.0}) {
                QPDFObjectHandle w = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary(
                    {{"/Type", QPDFObjectHandle::newName("/Annot")}, {"/Subtype", QPDFObjectHandle::newName("/Widget")},
                     {"/Rect", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(400, y, 480, y + 20))}, {"/P", page}, {"/Parent", twice}}));
                twice.getKey("/Kids").appendItem(w);
                page.getKey("/Annots").appendItem(w);
            }
            o.acroForm().getKey("/Fields").appendItem(twice);
            // Notes calculates too: /CO is Total, Copy, Notes.
            QPDFObjectHandle notes = o.field("Notes");
            notes.replaceKey("/AA", QPDFObjectHandle::newDictionary({{"/C", QPDFObjectHandle::newDictionary({{"/S", QPDFObjectHandle::newName("/JavaScript")},
                                                                                                                {"/JS", QPDFObjectHandle::newString("AFSimple_Calculate(\"SUM\", new Array (\"Total\"));")}})}}));
            o.acroForm().getKey("/CO").appendItem(twice);
            o.acroForm().getKey("/CO").appendItem(notes);
            original = bytesOf(pdf);
        }
        FormReader::Form form = FormReader::read(original);
        QCOMPARE(form.locked.size(), 2);
        QStringList read;
        for (int i : std::as_const(form.calculationOrder))
            read << form.fields.at(i).name;
        QCOMPARE(read, QStringList({u"Total"_s, u"Notes"_s}));

        // Nothing moved: /CO is left exactly as it was.
        FormWriter::Result r = FormWriter::writeForm(original, form.fields, form.calculationOrder);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        {
            Opened o = open(r.pdf);
            QCOMPARE(coNames(o), QStringList({u"Total"_s, u"Copy"_s, u"Notes"_s}));
        }
        r = FormWriter::writeForm(original, form.fields, {form.calculationOrder.at(1), form.calculationOrder.at(0)});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QCOMPARE(coNames(o), QStringList({u"Notes"_s, u"Copy"_s, u"Total"_s}));
    }

    // A calculation in JavaScript of the form's own: it keeps its script and its place,
    // and can still be moved in the order.
    void ownCalculationCanMove()
    {
        QByteArray original;
        {
            Opened o = open(makeForm());
            QPDFObjectHandle notes = o.field("Notes");
            notes.replaceKey("/AA", QPDFObjectHandle::newDictionary({{"/C", QPDFObjectHandle::newDictionary({{"/S", QPDFObjectHandle::newName("/JavaScript")},
                                                                                                                {"/JS", QPDFObjectHandle::newString("event.value = this.numFields;")}})}}));
            o.acroForm().getKey("/CO").appendItem(notes);
            original = bytesOf(*o.pdf);
        }
        FormReader::Form form = FormReader::read(original);
        const FieldSpec *notes = named(form.fields, u"Notes"_s);
        QVERIFY(notes->customScripts);
        QVERIFY(notes->ownCalculation);
        QVERIFY(notes->calculates());
        QCOMPARE(form.calculationOrder.size(), 2);
        FormWriter::Result r = FormWriter::writeForm(original, form.fields, {form.calculationOrder.at(1), form.calculationOrder.at(0)});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QCOMPARE(coNames(o), QStringList({u"Notes"_s, u"Total"_s}));
        QCOMPARE(o.field("Notes").getKey("/AA").getKey("/C").getKey("/JS").getUTF8Value(), std::string("event.value = this.numFields;"));
    }

    // A calculated field the form left out of /CO (so readers never work it out) stays
    // out: putting it in would change how the form behaves.
    void leftOutStaysOut()
    {
        QByteArray original;
        {
            Opened o = open(makeForm());
            o.acroForm().removeKey("/CO");
            original = bytesOf(*o.pdf);
        }
        FormReader::Form form = FormReader::read(original);
        QVERIFY(form.calculationOrder.isEmpty());
        QVERIFY(named(form.fields, u"Total"_s)->calculates());
        FieldSpec tax = spec(FieldSpec::Kind::Text, u"Tax"_s, 300, 630, 80, 20);
        tax.calculation.kind = FieldCalc::Calculation::Kind::Notation;
        tax.calculation.expression = u"Total * 0.1"_s;
        QList<FieldSpec> fields = form.fields;
        fields << tax;
        int total = -1;
        for (qsizetype i = 0; i < fields.size(); ++i)
            if (fields.at(i).name == u"Total"_s)
                total = int(i);
        const FormWriter::Result r = FormWriter::writeForm(original, fields, {int(fields.size() - 1), total});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QCOMPARE(coNames(o), QStringList({u"Tax"_s}));
    }

    // A field with JavaScript of its own keeps it, whatever the spec says.
    void customScriptsAreKept()
    {
        QByteArray original;
        {
            Opened o = open(makeForm());
            QPDFObjectHandle aa = o.field("Qty").getKey("/AA");
            aa.replaceKey("/K", QPDFObjectHandle::newDictionary({{"/S", QPDFObjectHandle::newName("/JavaScript")}, {"/JS", QPDFObjectHandle::newString("if (event.change == 'x') event.rc = false;")}}));
            original = bytesOf(*o.pdf);
        }
        FormReader::Form form = FormReader::read(original);
        FieldSpec *qty = named(form.fields, u"Qty"_s);
        QVERIFY(qty->customScripts);
        qty->format = FieldFormat::Rule();
        qty->rect.translate(5, 0);
        const FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        Opened o = open(r.pdf);
        QCOMPARE(o.field("Qty").getKey("/AA").getKey("/K").getKey("/JS").getUTF8Value(), std::string("if (event.change == 'x') event.rc = false;"));
        QVERIFY(o.field("Qty").getKey("/AA").hasKey("/V"));
        QCOMPARE(o.field("Qty").getKey("/Rect").getArrayAsRectangle().llx, 155.0);
    }

    // A button, and a field shown twice: locked, left alone, names kept.
    void lockedFieldsAreLeftAlone()
    {
        QByteArray original;
        {
            Opened o = open(makeForm());
            QPDF &pdf = *o.pdf;
            QPDFObjectHandle page = QPDFPageDocumentHelper(pdf).getAllPages().at(0).getObjectHandle();
            auto widget = [&](double y) {
                return pdf.makeIndirectObject(QPDFObjectHandle::newDictionary(
                    {{"/Type", QPDFObjectHandle::newName("/Annot")}, {"/Subtype", QPDFObjectHandle::newName("/Widget")},
                     {"/Rect", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(400, y, 480, y + 20))}, {"/P", page}}));
            };
            QPDFObjectHandle button = widget(100);
            button.replaceKey("/FT", QPDFObjectHandle::newName("/Btn"));
            button.replaceKey("/Ff", QPDFObjectHandle::newInteger(1 << 16));
            button.replaceKey("/T", QPDFObjectHandle::newUnicodeString("Print"));
            QPDFObjectHandle twice = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary(
                {{"/FT", QPDFObjectHandle::newName("/Tx")}, {"/T", QPDFObjectHandle::newUnicodeString("Name")}, {"/Kids", QPDFObjectHandle::newArray()}}));
            for (double y : {150.0, 200.0}) {
                QPDFObjectHandle w = widget(y);
                w.replaceKey("/Parent", twice);
                twice.getKey("/Kids").appendItem(w);
                page.getKey("/Annots").appendItem(w);
            }
            page.getKey("/Annots").appendItem(button);
            o.acroForm().getKey("/Fields").appendItem(button);
            o.acroForm().getKey("/Fields").appendItem(twice);
            original = bytesOf(pdf);
        }
        FormReader::Form form = FormReader::read(original);
        QCOMPARE(form.fields.size(), 10);
        QCOMPARE(form.locked.size(), 3); // the button, and Name in two places
        QStringList lockedNames;
        for (const FormReader::LockedField &l : std::as_const(form.locked))
            lockedNames << l.name;
        QCOMPARE(lockedNames, QStringList({u"Print"_s, u"Name"_s, u"Name"_s}));

        // Saving every other field away leaves them; a new field can't take their names.
        FormWriter::Result r = FormWriter::writeForm(original, {});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        FormReader::Form after = FormReader::read(r.pdf);
        QVERIFY(after.fields.isEmpty());
        QCOMPARE(after.locked.size(), 3);
        QVERIFY(!FormWriter::writeForm(original, QList<FieldSpec>(form.fields) << spec(FieldSpec::Kind::Text, u"Print"_s, 10, 10)).ok());
    }

    void staleOriginIsRefused()
    {
        const QByteArray original = makeForm();
        FormReader::Form form = FormReader::read(original);
        form.fields.first().origin.widget = 9999;
        QVERIFY(!FormWriter::writeForm(original, form.fields).ok());
    }
};

QTEST_GUILESS_MAIN(FormEditTest)
#include "formedittest.moc"
