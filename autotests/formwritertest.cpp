// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Fields written by FormWriter, read back the way a viewer reads them (Poppler), and the
// pages checked untouched with qpdf.

#include "fieldcalc.h"
#include "fieldformat.h"
#include "formwriter.h"
#include "pagegeometry.h"
#include "pdffixture.h"

#include <poppler-form.h>
#include <poppler-link.h>
#include <poppler-qt6.h>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFAcroFormDocumentHelper.hh>
#include <qpdf/QPDFFormFieldObjectHelper.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>

#include <QImage>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
std::string pageContents(const QByteArray &bytes, int page)
{
    QPDF pdf;
    pdf.processMemoryFile("t.pdf", bytes.constData(), size_t(bytes.size()));
    QPDFPageObjectHelper p = QPDFPageDocumentHelper(pdf).getAllPages().at(size_t(page));
    std::string all;
    for (QPDFObjectHandle &s : p.getPageContents())
        all += s.getStreamData(qpdf_dl_all)->getBuffer() ? std::string(reinterpret_cast<const char *>(s.getStreamData(qpdf_dl_all)->getBuffer()), s.getStreamData(qpdf_dl_all)->getSize()) : std::string();
    return all;
}

FieldSpec spec(FieldSpec::Kind kind, const QString &name, double x, double y, double w = 150, double h = 20, int page = 0)
{
    FieldSpec f;
    f.kind = kind;
    f.name = name;
    f.rect = QRectF(x, y, w, h);
    f.page = page;
    return f;
}

QString script(Poppler::FormField *f, Poppler::FormField::AdditionalActionType type)
{
    const std::unique_ptr<Poppler::Link> link = f->additionalAction(type);
    auto *js = dynamic_cast<Poppler::LinkJavaScript *>(link.get());
    return js ? js->script() : QString();
}

// A page's fields, with the document they need kept open.
struct PageFields {
    std::unique_ptr<Poppler::Document> doc;
    std::vector<std::unique_ptr<Poppler::FormField>> fields;
    size_t size() const { return fields.size(); }
    auto begin() const { return fields.begin(); }
    auto end() const { return fields.end(); }
    Poppler::FormField *front() const { return fields.front().get(); }
};

PageFields fieldsOf(const QByteArray &bytes, int page = 0)
{
    PageFields p;
    p.doc = Poppler::Document::loadFromData(bytes);
    if (p.doc)
        p.fields = p.doc->page(page)->formFields();
    return p;
}

Poppler::FormField *named(const PageFields &fields, const QString &name)
{
    for (const auto &f : fields)
        if (f->fullyQualifiedName() == name)
            return f.get();
    return nullptr;
}
} // namespace

class FormWriterTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void everyKind()
    {
        const QByteArray blank = makePlainPdf();
        FieldSpec qty = spec(FieldSpec::Kind::Text, u"Qty"_s, 150, 690);
        qty.format.kind = FieldFormat::Rule::Kind::Number;
        qty.format.decimals = 0;
        qty.format.minimum = 1;
        qty.required = true;
        qty.tooltip = u"How many"_s;
        FieldSpec price = spec(FieldSpec::Kind::Text, u"Price"_s, 150, 660);
        price.format.kind = FieldFormat::Rule::Kind::Number;
        price.format.currency = u"$"_s;
        FieldSpec total = spec(FieldSpec::Kind::Text, u"Total"_s, 150, 630);
        total.readOnly = true;
        total.calculation.kind = FieldCalc::Calculation::Kind::Notation;
        total.calculation.expression = u"Qty * Price"_s;
        FieldSpec notes = spec(FieldSpec::Kind::Text, u"Notes"_s, 150, 500, 300, 100);
        notes.multiline = true;
        notes.maxLength = 500;
        FieldSpec agree = spec(FieldSpec::Kind::CheckBox, u"Agree"_s, 150, 470, 14, 14);
        FieldSpec small = spec(FieldSpec::Kind::Radio, u"Size"_s, 150, 440, 14, 14);
        small.exportValue = u"Small"_s;
        FieldSpec large = spec(FieldSpec::Kind::Radio, u"Size"_s, 200, 440, 14, 14);
        large.exportValue = u"Large"_s;
        large.checked = true;
        FieldSpec colour = spec(FieldSpec::Kind::ComboBox, u"Colour"_s, 150, 400);
        colour.options = {u"Red"_s, u"Green"_s};
        colour.editable = true;
        FieldSpec days = spec(FieldSpec::Kind::ListBox, u"Days"_s, 150, 300, 150, 60);
        days.options = {u"Mon"_s, u"Tue"_s, u"Wed"_s};
        days.multiSelect = true;
        FieldSpec sign = spec(FieldSpec::Kind::Signature, u"Signature"_s, 300, 100, 200, 50, 1);

        const FormWriter::Result r = FormWriter::addFields(blank, {qty, price, total, notes, agree, small, large, colour, days, sign});
        QVERIFY2(r.ok(), qPrintable(r.problem));

        const auto fields = fieldsOf(r.pdf);
        QCOMPARE(fields.size(), size_t(9)); // the signature is on page 2

        auto *q = dynamic_cast<Poppler::FormFieldText *>(named(fields, u"Qty"_s));
        QVERIFY(q);
        QCOMPARE(q->uiName(), u"How many"_s);
        const FieldFormat::Rule rule = FieldFormat::parse(script(q, Poppler::FormField::FieldModified), script(q, Poppler::FormField::FormatField),
                                                          script(q, Poppler::FormField::ValidateField));
        QCOMPARE(rule.kind, FieldFormat::Rule::Kind::Number);
        QCOMPARE(rule.decimals, 0);
        QCOMPARE(rule.minimum, std::optional(1.0));

        auto *t = named(fields, u"Total"_s);
        QVERIFY(t && t->isReadOnly());
        const FieldCalc::Calculation calc = FieldCalc::parse(script(t, Poppler::FormField::CalculateField));
        QCOMPARE(calc.kind, FieldCalc::Calculation::Kind::Notation);
        QCOMPARE(calc.expression, u"Qty * Price"_s);

        auto *n = dynamic_cast<Poppler::FormFieldText *>(named(fields, u"Notes"_s));
        QVERIFY(n);
        QCOMPARE(n->textType(), Poppler::FormFieldText::Multiline);
        QCOMPARE(n->maximumLength(), 500);

        auto *a = dynamic_cast<Poppler::FormFieldButton *>(named(fields, u"Agree"_s));
        QVERIFY(a);
        QCOMPARE(a->buttonType(), Poppler::FormFieldButton::CheckBox);
        QVERIFY(!a->state());

        int radios = 0;
        int on = 0;
        for (const auto &f : fields)
            if (auto *b = dynamic_cast<Poppler::FormFieldButton *>(f.get()); b && b->buttonType() == Poppler::FormFieldButton::Radio) {
                ++radios;
                QCOMPARE(b->fullyQualifiedName(), u"Size"_s);
                on += b->state() ? 1 : 0;
            }
        QCOMPARE(radios, 2);
        QCOMPARE(on, 1); // Large

        auto *c = dynamic_cast<Poppler::FormFieldChoice *>(named(fields, u"Colour"_s));
        QVERIFY(c);
        QCOMPARE(c->choiceType(), Poppler::FormFieldChoice::ComboBox);
        QVERIFY(c->isEditable());
        QCOMPARE(c->choices(), QStringList({u"Red"_s, u"Green"_s}));
        auto *d = dynamic_cast<Poppler::FormFieldChoice *>(named(fields, u"Days"_s));
        QVERIFY(d);
        QCOMPARE(d->choiceType(), Poppler::FormFieldChoice::ListBox);
        QVERIFY(d->multiSelect());

        const auto page2 = fieldsOf(r.pdf, 1);
        QCOMPARE(page2.size(), size_t(1));
        QCOMPARE(page2.front()->type(), Poppler::FormField::FormSignature);

        // Required and the calculation order, straight from the file.
        QPDF pdf;
        pdf.processMemoryFile("t.pdf", r.pdf.constData(), size_t(r.pdf.size()));
        QPDFAcroFormDocumentHelper forms(pdf);
        for (QPDFFormFieldObjectHelper &f : forms.getFormFields())
            if (f.getFullyQualifiedName() == "Qty")
                QVERIFY(f.getFlags() & 2);
        QPDFObjectHandle co = pdf.getRoot().getKey("/AcroForm").getKey("/CO");
        QVERIFY(co.isArray());
        QCOMPARE(co.getArrayNItems(), 1);
        QCOMPARE(QPDFFormFieldObjectHelper(co.getArrayItem(0)).getFullyQualifiedName(), std::string("Total"));
    }

    // The point of the app: the pages are the same bytes afterwards.
    void pagesUntouched()
    {
        const QByteArray blank = makePlainPdf();
        const FormWriter::Result r = FormWriter::addFields(blank, {spec(FieldSpec::Kind::Text, u"Qty"_s, 150, 690)});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        QCOMPARE(pageContents(r.pdf, 0), pageContents(blank, 0));
        QCOMPARE(pageContents(r.pdf, 1), pageContents(blank, 1));
    }

    void formattedAppearance()
    {
        FieldSpec price = spec(FieldSpec::Kind::Text, u"Price"_s, 150, 660);
        price.format.kind = FieldFormat::Rule::Kind::Number;
        price.format.currency = u"$"_s;
        price.value = u"1234.5"_s;
        const FormWriter::Result r = FormWriter::addFields(makePlainPdf(), {price});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        QPDF pdf;
        pdf.processMemoryFile("t.pdf", r.pdf.constData(), size_t(r.pdf.size()));
        QPDFFormFieldObjectHelper f = QPDFAcroFormDocumentHelper(pdf).getFormFields().at(0);
        QCOMPARE(f.getValueAsString(), std::string("1234.5"));
        QPDFObjectHandle ap = f.getObjectHandle().getKey("/AP").getKey("/N");
        QVERIFY(ap.isStream());
        auto data = ap.getStreamData(qpdf_dl_all);
        const QByteArray stream(reinterpret_cast<const char *>(data->getBuffer()), qsizetype(data->getSize()));
        QVERIFY2(stream.contains("($1,234.50)"), stream.constData());
    }

    void dottedNamesShareAParent()
    {
        const FormWriter::Result r = FormWriter::addFields(makePlainPdf(), {spec(FieldSpec::Kind::Text, u"Item.1"_s, 150, 690), spec(FieldSpec::Kind::Text, u"Item.2"_s, 150, 660)});
        QVERIFY2(r.ok(), qPrintable(r.problem));
        const auto fields = fieldsOf(r.pdf);
        QVERIFY(named(fields, u"Item.1"_s));
        QVERIFY(named(fields, u"Item.2"_s));
        QPDF pdf;
        pdf.processMemoryFile("t.pdf", r.pdf.constData(), size_t(r.pdf.size()));
        QCOMPARE(pdf.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayNItems(), 1);
    }

    void addsToAnExistingForm()
    {
        const FormWriter::Result first = FormWriter::addFields(makePlainPdf(), {spec(FieldSpec::Kind::Text, u"A"_s, 150, 690)});
        QVERIFY(first.ok());
        const FormWriter::Result second = FormWriter::addFields(first.pdf, {spec(FieldSpec::Kind::Text, u"B"_s, 150, 660)});
        QVERIFY2(second.ok(), qPrintable(second.problem));
        const auto fields = fieldsOf(second.pdf);
        QVERIFY(named(fields, u"A"_s));
        QVERIFY(named(fields, u"B"_s));
    }

    void refusals_data()
    {
        QTest::addColumn<QList<FieldSpec>>("fields");
        QTest::newRow("duplicate name") << QList<FieldSpec>{spec(FieldSpec::Kind::Text, u"A"_s, 10, 10), spec(FieldSpec::Kind::CheckBox, u"A"_s, 10, 50, 14, 14)};
        QTest::newRow("missing page") << QList<FieldSpec>{spec(FieldSpec::Kind::Text, u"A"_s, 10, 10, 100, 20, 5)};
        QTest::newRow("no name") << QList<FieldSpec>{spec(FieldSpec::Kind::Text, u""_s, 10, 10)};
        QTest::newRow("empty part") << QList<FieldSpec>{spec(FieldSpec::Kind::Text, u"A..B"_s, 10, 10)};
        QTest::newRow("no size") << QList<FieldSpec>{spec(FieldSpec::Kind::Text, u"A"_s, 10, 10, 0, 20)};
        QTest::newRow("field under a field") << QList<FieldSpec>{spec(FieldSpec::Kind::Text, u"A"_s, 10, 10), spec(FieldSpec::Kind::Text, u"A.B"_s, 10, 50)};
        QTest::newRow("empty list") << QList<FieldSpec>{spec(FieldSpec::Kind::ComboBox, u"A"_s, 10, 10)};
        FieldSpec comb = spec(FieldSpec::Kind::Text, u"A"_s, 10, 10);
        comb.comb = true;
        QTest::newRow("comb without length") << QList<FieldSpec>{comb};
        FieldSpec product = spec(FieldSpec::Kind::Text, u"A"_s, 10, 10);
        product.calculation.kind = FieldCalc::Calculation::Kind::Simple;
        product.calculation.operation = u"PRD"_s; // and no fields ticked
        QTest::newRow("product of nothing") << QList<FieldSpec>{product};
        FieldSpec calc = spec(FieldSpec::Kind::Text, u"A"_s, 10, 10);
        calc.calculation.kind = FieldCalc::Calculation::Kind::Notation;
        calc.calculation.expression = u"B *"_s;
        QTest::newRow("bad notation") << QList<FieldSpec>{calc};
    }

    void refusals()
    {
        QFETCH(QList<FieldSpec>, fields);
        const FormWriter::Result r = FormWriter::addFields(makePlainPdf(), fields);
        QVERIFY(!r.ok());
        QVERIFY(r.pdf.isEmpty());
    }

    // On a turned page, a field's text reads upright and left to right as shown, in
    // Poppler's drawing (what Okular shows), and the widget carries /MK /R as Acrobat's do.
    void turnedPages_data()
    {
        QTest::addColumn<int>("rotate");
        QTest::newRow("0") << 0;
        QTest::newRow("90") << 90;
        QTest::newRow("180") << 180;
        QTest::newRow("270") << 270;
    }

    void turnedPages()
    {
        QFETCH(int, rotate);
        QByteArray blank;
        {
            const QByteArray plain = makePlainPdf();
            QPDF pdf;
            pdf.processMemoryFile("t.pdf", plain.constData(), size_t(plain.size()));
            QPDFPageDocumentHelper(pdf).getAllPages().at(0).getObjectHandle().replaceKey("/Rotate", QPDFObjectHandle::newInteger(rotate));
            blank = bytesOf(pdf);
        }
        // A box 200 wide and 20 tall as shown, 100 in and 100 down.
        const PageGeometry g = PageGeometry::fromBox(0, 0, 612, 792, rotate);
        const QRectF shown(100, 100, 200, 20);
        const QRectF user = QRectF(g.toUser(shown.topLeft()), g.toUser(shown.bottomRight())).normalized();
        FieldSpec name = spec(FieldSpec::Kind::Text, u"Name"_s, user.x(), user.y(), user.width(), user.height());
        name.value = u"MMMMMMMM"_s;
        name.fontSize = 12;
        FieldSpec tick = spec(FieldSpec::Kind::CheckBox, u"Tick"_s, 0, 0, 0, 0);
        const QRectF tickUser = QRectF(g.toUser({100, 200}), g.toUser({130, 214})).normalized();
        tick.rect = tickUser;
        tick.checked = true;
        const FormWriter::Result r = FormWriter::addFields(blank, {name, tick});
        QVERIFY2(r.ok(), qPrintable(r.problem));

        QPDF pdf;
        pdf.processMemoryFile("t.pdf", r.pdf.constData(), size_t(r.pdf.size()));
        for (QPDFFormFieldObjectHelper &f : QPDFAcroFormDocumentHelper(pdf).getFormFields()) {
            QPDFObjectHandle w = f.getObjectHandle();
            const QPDFObjectHandle mkR = w.getKey("/MK").getKey("/R");
            QCOMPARE(mkR.isInteger() ? int(mkR.getIntValue()) : 0, rotate);
            QPDFObjectHandle n = w.getKey("/AP").getKey("/N");
            if (f.getFullyQualifiedName() == "Tick")
                n = n.getKey("/Yes");
            // Drawn in the box as shown: 200 x 20 (30 x 14 for the tick).
            const auto box = n.getDict().getKey("/BBox").getArrayAsRectangle();
            const QSizeF expected = f.getFullyQualifiedName() == "Tick" ? QSizeF(30, 14) : QSizeF(200, 20);
            QCOMPARE(QSizeF(box.urx - box.llx, box.ury - box.lly), expected);
        }

        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(r.pdf);
        const QImage page = doc->page(0)->renderToImage(72, 72);
        QCOMPARE(page.size(), g.shownSize().toSize());
        // Where the ink is in the field's box as shown.
        QRect ink;
        for (int y = int(shown.top()); y < int(shown.bottom()); ++y)
            for (int x = int(shown.left()); x < int(shown.right()); ++x)
                if (qGray(page.pixel(x, y)) < 128)
                    ink |= QRect(x, y, 1, 1);
        QVERIFY(!ink.isEmpty());
        QVERIFY2(ink.width() > 4 * ink.height(), qPrintable(u"ink %1 x %2"_s.arg(ink.width()).arg(ink.height())));
        QVERIFY2(ink.left() < shown.left() + 10, qPrintable(u"text starts at %1"_s.arg(ink.left()))); // left to right, not upside down
        // The ink is near the top of the box only if upside down would put it there; the
        // baseline sits in the lower part of the box.
        QVERIFY2(ink.bottom() > shown.top() + 10, qPrintable(u"ink bottom %1"_s.arg(ink.bottom())));
    }

    void refusesNotAPdf()
    {
        const FormWriter::Result r = FormWriter::addFields("not a pdf", {spec(FieldSpec::Kind::Text, u"A"_s, 10, 10)});
        QVERIFY(!r.ok());
    }

    void refusesASignedPdf()
    {
        QPDF pdf;
        const QByteArray blank = makePlainPdf();
        pdf.processMemoryFile("t.pdf", blank.constData(), size_t(blank.size()));
        QPDFObjectHandle sig = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/FT", QPDFObjectHandle::newName("/Sig")},
                                                                                       {"/T", QPDFObjectHandle::newUnicodeString("S")},
                                                                                       {"/V", QPDFObjectHandle::newDictionary({{"/Type", QPDFObjectHandle::newName("/Sig")}})}}));
        pdf.getRoot().replaceKey("/AcroForm", QPDFObjectHandle::newDictionary({{"/Fields", QPDFObjectHandle::newArray({sig})}}));
        const FormWriter::Result r = FormWriter::addFields(bytesOf(pdf), {spec(FieldSpec::Kind::Text, u"A"_s, 10, 10)});
        QVERIFY(!r.ok());
    }
};

QTEST_GUILESS_MAIN(FormWriterTest)
#include "formwritertest.moc"
