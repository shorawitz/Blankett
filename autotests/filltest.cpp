// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// A form Blankett made, filled in the way Kachet and Okular fill one: Poppler sets the
// values (and the shown text of a formatted field), then saves with the changes. The
// values must read back, show on the page, and the form must still open in Blankett.

#include "fieldformat.h"
#include "formreader.h"
#include "formwriter.h"
#include "pdffixture.h"

#include <poppler-form.h>
#include <poppler-qt6.h>

#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
FieldSpec field(FieldSpec::Kind kind, const QString &name, double x, double y, double w, double h)
{
    FieldSpec f;
    f.kind = kind;
    f.name = name;
    f.rect = QRectF(x, y, w, h);
    return f;
}

QByteArray turned(const QByteArray &pdf, int rotate)
{
    QPDF q;
    q.processMemoryFile("t.pdf", pdf.constData(), size_t(pdf.size()));
    if (rotate)
        QPDFPageDocumentHelper(q).getAllPages().at(0).getObjectHandle().replaceKey("/Rotate", QPDFObjectHandle::newInteger(rotate));
    return bytesOf(q);
}

// Dark pixels inside a field, as Poppler draws the page.
int inkIn(const QImage &page, Poppler::FormField *f)
{
    const QRectF r = f->rect().normalized();
    const QRect box(int(r.left() * page.width()) + 2, int(r.top() * page.height()) + 2, int(r.width() * page.width()) - 4, int(r.height() * page.height()) - 4);
    int ink = 0;
    for (int y = box.top(); y <= box.bottom(); ++y)
        for (int x = box.left(); x <= box.right(); ++x)
            if (qGray(page.pixel(x, y)) < 128)
                ++ink;
    return ink;
}

struct Filled {
    std::unique_ptr<Poppler::Document> doc;
    std::unique_ptr<Poppler::Page> page;
    QHash<QString, Poppler::FormField *> byName;
    std::vector<std::unique_ptr<Poppler::FormField>> fields;
    QList<Poppler::FormFieldButton *> radios;

    explicit Filled(const QByteArray &pdf)
        : doc(Poppler::Document::loadFromData(pdf))
    {
        page = doc->page(0);
        fields = page->formFields();
        for (const auto &f : fields) {
            byName.insert(f->fullyQualifiedName(), f.get());
            if (auto *b = dynamic_cast<Poppler::FormFieldButton *>(f.get()); b && b->buttonType() == Poppler::FormFieldButton::Radio)
                radios << b;
        }
    }
    template<typename T>
    T *get(const QString &name) const
    {
        return dynamic_cast<T *>(byName.value(name));
    }
    QImage render() const { return page->renderToImage(72, 72); }
};
} // namespace

class FillTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void fillAndSave_data()
    {
        QTest::addColumn<int>("rotate");
        QTest::newRow("upright") << 0;
        QTest::newRow("turned 90") << 90;
        QTest::newRow("turned 270") << 270;
    }

    void fillAndSave()
    {
        QFETCH(int, rotate);
        FieldSpec price = field(FieldSpec::Kind::Text, u"Price"_s, 150, 720, 120, 20);
        price.format.kind = FieldFormat::Rule::Kind::Number;
        price.format.currency = u"$"_s;
        price.align = FieldSpec::Align::Right;
        FieldSpec notes = field(FieldSpec::Kind::Text, u"Notes"_s, 150, 560, 200, 80);
        notes.multiline = true;
        FieldSpec agree = field(FieldSpec::Kind::CheckBox, u"Agree"_s, 150, 520, 16, 16);
        FieldSpec small = field(FieldSpec::Kind::Radio, u"Size"_s, 150, 490, 16, 16);
        small.exportValue = u"Small"_s;
        FieldSpec large = field(FieldSpec::Kind::Radio, u"Size"_s, 200, 490, 16, 16);
        large.exportValue = u"Large"_s;
        FieldSpec colour = field(FieldSpec::Kind::ComboBox, u"Colour"_s, 150, 450, 120, 20);
        colour.options = {u"Red"_s, u"Green"_s, u"Blue"_s};
        FieldSpec day = field(FieldSpec::Kind::ListBox, u"Day"_s, 300, 400, 120, 60);
        day.options = {u"Monday"_s, u"Tuesday"_s, u"Wednesday"_s};
        const FormWriter::Result made = FormWriter::addFields(turned(makePlainPdf(), rotate), {price, notes, agree, small, large, colour, day});
        QVERIFY2(made.ok(), qPrintable(made.problem));

        QByteArray filled;
        {
            Filled p(made.pdf);
            QCOMPARE(p.byName.size(), 6);
            QCOMPARE(p.radios.size(), 2);
            const QImage blank = p.render();
            // Empty but for the list box, which shows its items.
            for (const auto &f : p.fields)
                if (f->fullyQualifiedName() != u"Day"_s)
                    QVERIFY2(inkIn(blank, f.get()) == 0, qPrintable(f->fullyQualifiedName()));

            // As Kachet does: the value, and the text the format shows.
            auto *priceField = p.get<Poppler::FormFieldText>(u"Price"_s);
            QVERIFY(priceField);
            priceField->setText(u"1234.5"_s);
            priceField->setAppearanceText(FieldFormat::shown(price.format, u"1234.5"_s));
            p.get<Poppler::FormFieldText>(u"Notes"_s)->setText(u"Several words, enough of them to need more than one line in the box."_s);
            p.get<Poppler::FormFieldButton>(u"Agree"_s)->setState(true);
            // The buttons come in the page's order: Small, then Large.
            p.radios.at(1)->setState(true);
            p.get<Poppler::FormFieldChoice>(u"Colour"_s)->setCurrentChoices({1});
            p.get<Poppler::FormFieldChoice>(u"Day"_s)->setCurrentChoices({2});

            QBuffer out(&filled);
            out.open(QIODevice::WriteOnly);
            std::unique_ptr<Poppler::PDFConverter> converter = p.doc->pdfConverter();
            converter->setOutputDevice(&out);
            converter->setPDFOptions(Poppler::PDFConverter::WithChanges);
            QVERIFY(converter->convert());
        }

        // Developer aid: BLANKETT_FILLED=<dir> keeps each filled file to look at.
        if (const QByteArray dir = qgetenv("BLANKETT_FILLED"); !dir.isEmpty()) {
            QFile keep(QString::fromLocal8Bit(dir) + u"/filled-%1.pdf"_s.arg(rotate));
            if (keep.open(QIODevice::WriteOnly))
                keep.write(filled);
        }

        // Read back, and drawn.
        Filled p(filled);
        QCOMPARE(p.get<Poppler::FormFieldText>(u"Price"_s)->text(), u"1234.5"_s);
        QVERIFY(p.get<Poppler::FormFieldText>(u"Notes"_s)->text().startsWith(u"Several words"_s));
        QVERIFY(p.get<Poppler::FormFieldButton>(u"Agree"_s)->state());
        QVERIFY(!p.radios.at(0)->state());
        QVERIFY(p.radios.at(1)->state());
        QCOMPARE(p.get<Poppler::FormFieldChoice>(u"Colour"_s)->currentChoices(), QList<int>({1}));
        QCOMPARE(p.get<Poppler::FormFieldChoice>(u"Day"_s)->currentChoices(), QList<int>({2}));
        const QImage page = p.render();
        for (const QString &name : {u"Price"_s, u"Notes"_s, u"Agree"_s, u"Colour"_s, u"Day"_s})
            QVERIFY2(inkIn(page, p.byName.value(name)) > 10, qPrintable(name));
        QCOMPARE(inkIn(page, p.radios.at(0)), 0);
        QVERIFY(inkIn(page, p.radios.at(1)) > 10);
        // The value is the chosen button's export value.
        const FormReader::Form check = FormReader::read(filled);
        for (const FieldSpec &f : check.fields)
            if (f.kind == FieldSpec::Kind::Radio)
                QCOMPARE(f.checked, f.exportValue == u"Large"_s);

        // The filled form opens in Blankett again, every field editable, the format kept.
        const FormReader::Form form = FormReader::read(filled);
        QVERIFY2(form.ok(), qPrintable(form.problem));
        QCOMPARE(form.fields.size(), 7);
        QVERIFY(form.locked.isEmpty());
        for (const FieldSpec &f : form.fields) {
            if (f.name == u"Price"_s) {
                QCOMPARE(f.format.kind, FieldFormat::Rule::Kind::Number);
                QCOMPARE(f.format.currency, u"$"_s);
                QCOMPARE(f.value, u"1234.5"_s);
            }
            if (f.name == u"Agree"_s)
                QVERIFY(f.checked);
        }
        // And saves again.
        QVERIFY(FormWriter::writeForm(filled, form.fields).ok());
    }
};

QTEST_GUILESS_MAIN(FillTest)
#include "filltest.moc"
