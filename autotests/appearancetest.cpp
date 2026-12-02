// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Text and list fields drawn by Blankett: aligned, sized, wrapped and spread the way the
// field asks, checked in Poppler's drawing (what Okular shows) and in the stream itself.

#include "fontmetrics.h"
#include "formreader.h"
#include "formwriter.h"
#include "pdffixture.h"

#include <poppler-qt6.h>

#include <qpdf/QPDFFormFieldObjectHelper.hh>

#include <QFile>
#include <QImage>
#include <QRegularExpression>
#include <QTest>

using namespace Qt::StringLiterals;

namespace
{
// A field on the first page of the plain fixture, 200 x 24 at (100, 600) in user space;
// as shown (612 x 792, not turned), its box is (100, 168) to (300, 192).
FieldSpec textField(const QString &value, FieldSpec::Align align = FieldSpec::Align::Left)
{
    FieldSpec f;
    f.kind = FieldSpec::Kind::Text;
    f.name = u"F"_s;
    f.rect = QRectF(100, 600, 200, 24);
    f.value = value;
    f.align = align;
    return f;
}

QRectF shownBox(const FieldSpec &f)
{
    return QRectF(f.rect.left(), 792 - f.rect.bottom(), f.rect.width(), f.rect.height());
}

struct Drawn {
    QByteArray pdf;
    QRect ink;     // where the dark pixels are inside the field's box, as shown
    QByteArray stream;
};

Drawn draw(const FieldSpec &f)
{
    Drawn d;
    const FormWriter::Result r = FormWriter::addFields(makePlainPdf(), {f});
    if (!r.ok()) {
        qWarning() << r.problem;
        return d;
    }
    d.pdf = r.pdf;
    QPDF pdf;
    pdf.processMemoryFile("t.pdf", d.pdf.constData(), size_t(d.pdf.size()));
    QPDFObjectHandle field = pdf.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayItem(0);
    auto data = field.getKey("/AP").getKey("/N").getStreamData(qpdf_dl_all);
    d.stream = QByteArray(reinterpret_cast<const char *>(data->getBuffer()), qsizetype(data->getSize()));

    std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(d.pdf);
    const QImage page = doc->page(0)->renderToImage(72, 72);
    const QRectF box = shownBox(f);
    for (int y = int(box.top()); y < int(box.bottom()); ++y)
        for (int x = int(box.left()); x < int(box.right()); ++x)
            if (qGray(page.pixel(x, y)) < 128)
                d.ink |= QRect(x, y, 1, 1);
    return d;
}

QString describe(const QRect &r)
{
    return u"ink at %1,%2 %3 x %4"_s.arg(r.left()).arg(r.top()).arg(r.width()).arg(r.height());
}
} // namespace

class AppearanceTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void alignment()
    {
        const FieldSpec left = textField(u"Hello"_s, FieldSpec::Align::Left);
        const QRectF box = shownBox(left);
        const Drawn l = draw(left);
        QVERIFY2(l.ink.left() < box.left() + 6, qPrintable(describe(l.ink)));

        const Drawn c = draw(textField(u"Hello"_s, FieldSpec::Align::Centre));
        QVERIFY2(std::abs(c.ink.center().x() - box.center().x()) < 3, qPrintable(describe(c.ink)));

        const Drawn r = draw(textField(u"Hello"_s, FieldSpec::Align::Right));
        QVERIFY2(r.ink.right() > box.right() - 6, qPrintable(describe(r.ink)));
        QVERIFY(r.ink.left() > c.ink.left() && c.ink.left() > l.ink.left());
        // The text sits in the middle of the field's height.
        QVERIFY2(std::abs(r.ink.center().y() - box.center().y()) < 4, qPrintable(describe(r.ink)));
    }

    // Developer aid: BLANKETT_SAMPLE=<file.pdf> writes a page of every kind of drawing.
    void sample()
    {
        const QByteArray path = qgetenv("BLANKETT_SAMPLE");
        if (path.isEmpty())
            QSKIP("BLANKETT_SAMPLE not set");
        QList<FieldSpec> fields;
        int n = 0;
        auto add = [&](FieldSpec f, double y) {
            f.name = u"F%1"_s.arg(++n);
            f.rect.moveTop(y);
            f.border = QColor(127, 140, 141);
            fields << f;
        };
        add(textField(u"Left"_s, FieldSpec::Align::Left), 700);
        add(textField(u"Centre"_s, FieldSpec::Align::Centre), 670);
        add(textField(u"Right $1,234.50"_s, FieldSpec::Align::Right), 640);
        FieldSpec comb = textField(u"123456789"_s);
        comb.comb = true;
        comb.maxLength = 9;
        add(comb, 610);
        FieldSpec lines = textField(u"Several lines of text, wrapped between words to fit the width of the field."_s, FieldSpec::Align::Centre);
        lines.rect.setHeight(60);
        lines.multiline = true;
        lines.fontSize = 10;
        add(lines, 540);
        FieldSpec autoLines = textField(u"Several lines at an automatic size: the text gets smaller as it grows, so all of it stays inside the box."_s);
        autoLines.rect = QRectF(320, 540, 140, 60);
        autoLines.multiline = true;
        add(autoLines, 540);
        FieldSpec list = textField(u"Green"_s);
        list.kind = FieldSpec::Kind::ListBox;
        list.rect.setHeight(50);
        list.options = {u"Red"_s, u"Green"_s, u"Blue"_s};
        add(list, 480);
        // Coloured: a check box (on), a radio button (off) and a signature field.
        for (const auto &[kind, x, w, on] : {std::tuple{FieldSpec::Kind::CheckBox, 100.0, 20.0, true}, std::tuple{FieldSpec::Kind::Radio, 140.0, 20.0, false},
                                             std::tuple{FieldSpec::Kind::Signature, 180.0, 120.0, false}}) {
            FieldSpec f;
            f.kind = kind;
            f.rect = QRectF(x, 0, w, kind == FieldSpec::Kind::Signature ? 40 : 20);
            f.checked = on;
            add(f, 420);
            fields.last().background = QColor(255, 255, 204);
            fields.last().border = QColor(41, 128, 185);
        }
        QFile out(QString::fromLocal8Bit(path));
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(FormWriter::addFields(makePlainPdf(), fields).pdf);
    }

    void automaticSize()
    {
        // Short text fills the height; long text shrinks to fit the width.
        const Drawn shortText = draw(textField(u"Hi"_s));
        QVERIFY2(shortText.ink.height() > 10, qPrintable(describe(shortText.ink)));
        FieldSpec longField = textField(u"A rather long answer that would never fit at full size"_s);
        const Drawn longText = draw(longField);
        const QRectF box = shownBox(longField);
        QVERIFY2(longText.ink.right() < box.right() - 1, qPrintable(describe(longText.ink)));
        QVERIFY2(longText.ink.width() > box.width() * 0.8, qPrintable(describe(longText.ink)));
        QVERIFY(longText.ink.height() < shortText.ink.height());

        // A set size is kept.
        FieldSpec set = textField(u"HHHH"_s);
        set.fontSize = 10;
        const Drawn d = draw(set);
        QVERIFY(d.stream.contains("/Helv 10 Tf"));
        QVERIFY2(std::abs(d.ink.height() - 7) <= 1, qPrintable(describe(d.ink))); // capital H: 0.718 em
    }

    void severalLines()
    {
        FieldSpec f = textField(u"one two three four five six seven eight nine ten eleven twelve"_s, FieldSpec::Align::Right);
        f.rect = QRectF(100, 500, 120, 100);
        f.multiline = true;
        f.fontSize = 10;
        const Drawn d = draw(f);
        const QRectF box = shownBox(f);
        QVERIFY2(d.ink.height() > 2 * 11.5, qPrintable(describe(d.ink))); // wrapped: three lines of 11.5 points
        QVERIFY2(d.ink.right() > box.right() - 6, qPrintable(describe(d.ink)));
        QVERIFY2(d.ink.top() < box.top() + 6, qPrintable(describe(d.ink))); // from the top
        QCOMPARE(d.stream.count(" Tj"), 3);

        // Line breaks in the value start new lines.
        FieldSpec breaks = f;
        breaks.value = u"a\nb\nc"_s;
        QCOMPARE(draw(breaks).stream.count(" Tj"), 3);
    }

    // Several lines at an automatic size: 12 points while the text fits, smaller as it
    // grows, so every line is inside the box.
    void severalLinesAutomaticSize()
    {
        static const QRegularExpression sizeRe(u"/Helv ([0-9.]+) Tf"_s);
        static const QRegularExpression tdRe(u"([0-9.]+) ([0-9.-]+) Td"_s);
        auto sizeOf = [](const QByteArray &stream) {
            return QString::fromLatin1(stream).contains(sizeRe) ? sizeRe.match(QString::fromLatin1(stream)).captured(1).toDouble() : 0.0;
        };
        // The lowest baseline less the font's descent: where the text ends, from the bottom.
        auto bottomOf = [&](const QByteArray &stream) {
            double lowest = 1e9;
            auto it = tdRe.globalMatch(QString::fromLatin1(stream));
            while (it.hasNext())
                lowest = std::min(lowest, it.next().captured(2).toDouble());
            return lowest - 0.207 * sizeOf(stream);
        };

        FieldSpec few = textField(u"A short note."_s);
        few.rect = QRectF(100, 500, 200, 100);
        few.multiline = true;
        const Drawn small = draw(few);
        QCOMPARE(sizeOf(small.stream), 12.0);

        FieldSpec many = few;
        many.rect = QRectF(100, 500, 120, 60);
        many.value = u"one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen eighteen nineteen twenty"_s;
        const Drawn d = draw(many);
        const double size = sizeOf(d.stream);
        QVERIFY2(size < 12 && size >= 4, qPrintable(QString::number(size)));
        QVERIFY2(bottomOf(d.stream) >= 0, qPrintable(QString::fromLatin1(d.stream)));
        QVERIFY(d.stream.contains("twenty) Tj"));
        // As large as fits, not the smallest that does.
        QVERIFY2(size > 6, qPrintable(QString::number(size)));

        // A multi-line field only one line high: smaller than 12 points, inside the box.
        FieldSpec low = few;
        low.rect = QRectF(100, 500, 200, 12);
        const Drawn l = draw(low);
        QVERIFY2(sizeOf(l.stream) < 12, qPrintable(QString::fromLatin1(l.stream)));
        QVERIFY2(bottomOf(l.stream) >= 0, qPrintable(QString::fromLatin1(l.stream)));

        // Far too much text for the box: the smallest size, clipped.
        FieldSpec flood = many;
        flood.value = many.value.repeated(20);
        QCOMPARE(sizeOf(draw(flood).stream), 4.0);
    }

    void oneCharacterPerBox()
    {
        FieldSpec f = textField(u"1234"_s);
        f.comb = true;
        f.maxLength = 4;
        const Drawn d = draw(f);
        const QRectF box = shownBox(f);
        QCOMPARE(d.stream.count(" Tj"), 4);
        // The first character is in the middle of the first quarter, the last of the last.
        QVERIFY2(std::abs(d.ink.left() - (box.left() + 25)) < 6, qPrintable(describe(d.ink)));
        QVERIFY2(std::abs(d.ink.right() - (box.left() + 175)) < 6, qPrintable(describe(d.ink)));
    }

    void passwordShowsStars()
    {
        FieldSpec f = textField(u"secret"_s);
        f.password = true;
        const Drawn d = draw(f);
        QVERIFY(d.stream.contains("(******)"));
        QVERIFY(!d.stream.contains("secret"));
    }

    void specialCharacters()
    {
        const Drawn d = draw(textField(u"a(b)c\\ é €"_s));
        QVERIFY2(d.stream.contains("(a\\(b\\)c\\\\ \\351 \\200)"), d.stream.constData());
        QCOMPARE(FontMetrics::winAnsi(u"€é✓"_s), QByteArray("\x80\xe9?"));
    }

    void borderAndBackground()
    {
        FieldSpec f = textField(u"x"_s);
        f.border = QColor(255, 0, 0);
        f.background = QColor(0, 0, 255);
        const Drawn d = draw(f);
        QVERIFY(d.stream.contains("1 0 0 RG"));
        QVERIFY(d.stream.contains("0 0 1 rg 0 0 200 24 re f"));
    }

    // Check boxes, radio buttons and signature fields draw their background and border
    // too: a square, a circle for a radio button, a box for a signature not yet signed.
    void buttonsAndSignaturesFramed()
    {
        auto field = [](FieldSpec::Kind kind, const QString &name, double x, double size) {
            FieldSpec f;
            f.kind = kind;
            f.name = name;
            f.rect = QRectF(x, 600, size, size);
            f.background = QColor(255, 0, 0);
            f.border = QColor(0, 0, 255);
            return f;
        };
        const FieldSpec check = field(FieldSpec::Kind::CheckBox, u"C"_s, 100, 40);
        const FieldSpec radio = field(FieldSpec::Kind::Radio, u"R"_s, 200, 40);
        FieldSpec sign = field(FieldSpec::Kind::Signature, u"S"_s, 300, 40);
        sign.rect.setWidth(120);
        const FormWriter::Result r = FormWriter::addFields(makePlainPdf(), {check, radio, sign});
        QVERIFY2(r.ok(), qPrintable(r.problem));

        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(r.pdf);
        const QImage page = doc->page(0)->renderToImage(72, 72);
        auto at = [&](const FieldSpec &f, double dx, double dy) {
            return page.pixelColor(int(f.rect.left() + dx), int(792 - f.rect.bottom() + dy));
        };
        auto red = [](const QColor &c) {
            return c.red() > 200 && c.green() < 60 && c.blue() < 60;
        };
        auto blue = [](const QColor &c) {
            return c.blue() > 200 && c.red() < 60 && c.green() < 60;
        };
        // Off, so nothing is drawn over the middle: the background shows there.
        QVERIFY(red(at(check, 20, 20)));
        QVERIFY(red(at(check, 3, 3))); // a square: to its corners
        QVERIFY(blue(at(check, 0, 20)));
        QVERIFY(red(at(radio, 20, 20)));
        QVERIFY(!red(at(radio, 3, 3))); // a circle: not in the corners
        QVERIFY(blue(at(radio, 0, 20)));
        QVERIFY(red(at(sign, 60, 20)));
        QVERIFY(blue(at(sign, 0, 20)));

        // With no colours, a signature field has no appearance to draw.
        FieldSpec plain = sign;
        plain.border = QColor();
        plain.background = QColor();
        const FormWriter::Result p = FormWriter::addFields(makePlainPdf(), {plain});
        QPDF pdf;
        pdf.processMemoryFile("t.pdf", p.pdf.constData(), size_t(p.pdf.size()));
        QVERIFY(!pdf.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayItem(0).hasKey("/AP"));
    }

    void listBoxMarksTheChoice()
    {
        FieldSpec f = textField(u"Green"_s);
        f.kind = FieldSpec::Kind::ListBox;
        f.rect = QRectF(100, 500, 150, 60);
        f.options = {u"Red"_s, u"Green"_s, u"Blue"_s};
        const Drawn d = draw(f);
        QCOMPARE(d.stream.count(" Tj"), 3);
        QVERIFY(d.stream.contains("0.6 0.75 0.85 rg"));
    }

    void dropDownAligned()
    {
        FieldSpec f = textField(u"Green"_s, FieldSpec::Align::Right);
        f.kind = FieldSpec::Kind::ComboBox;
        f.options = {u"Red"_s, u"Green"_s};
        const Drawn d = draw(f);
        QVERIFY2(d.ink.right() > shownBox(f).right() - 6, qPrintable(describe(d.ink)));
    }

    // A form's own field in a font with widths of its own: those widths place the text.
    // A font Blankett can't measure falls back to qpdf's drawing.
    void fontsOfTheForm()
    {
        QByteArray original;
        {
            FieldSpec f = textField(u"WW"_s, FieldSpec::Align::Right);
            f.fontSize = 10;
            const QByteArray made = FormWriter::addFields(makePlainPdf(), {f}).pdf;
            QPDF pdf;
            pdf.processMemoryFile("t.pdf", made.constData(), size_t(made.size()));
            QPDFObjectHandle widths = QPDFObjectHandle::newArray();
            for (int i = 32; i < 256; ++i)
                widths.appendItem(QPDFObjectHandle::newInteger(500));
            QPDFObjectHandle fonts = pdf.getRoot().getKey("/AcroForm").getKey("/DR").getKey("/Font");
            fonts.replaceKey("/Even", pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
                                          {"/Type", QPDFObjectHandle::newName("/Font")}, {"/Subtype", QPDFObjectHandle::newName("/TrueType")},
                                          {"/BaseFont", QPDFObjectHandle::newName("/Mystery")}, {"/FirstChar", QPDFObjectHandle::newInteger(32)},
                                          {"/LastChar", QPDFObjectHandle::newInteger(255)}, {"/Widths", widths},
                                          {"/Encoding", QPDFObjectHandle::newName("/WinAnsiEncoding")}})));
            fonts.replaceKey("/Odd", pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
                                         {"/Type", QPDFObjectHandle::newName("/Font")}, {"/Subtype", QPDFObjectHandle::newName("/Type0")},
                                         {"/BaseFont", QPDFObjectHandle::newName("/Mystery")}})));
            pdf.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayItem(0).replaceKey("/DA", QPDFObjectHandle::newString("/Even 10 Tf 0 0 1 rg"));
            original = bytesOf(pdf);
        }
        FormReader::Form form = FormReader::read(original);
        form.fields[0].value = u"MM"_s;
        FormWriter::Result r = FormWriter::writeForm(original, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        auto streamOf = [](const QByteArray &bytes) {
            QPDF pdf;
            pdf.processMemoryFile("t.pdf", bytes.constData(), size_t(bytes.size()));
            auto data = pdf.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayItem(0).getKey("/AP").getKey("/N").getStreamData(qpdf_dl_all);
            return QByteArray(reinterpret_cast<const char *>(data->getBuffer()), qsizetype(data->getSize()));
        };
        // Two characters 500 wide at 10 points end 2 points in from the right: 200 - 2 - 10.
        QByteArray stream = streamOf(r.pdf);
        QVERIFY2(stream.contains("/Even 10 Tf 0 0 1 rg\n188 "), stream.constData());

        // A font Blankett can't measure: qpdf draws it, and there is still an appearance.
        QByteArray odd;
        {
            QPDF pdf;
            pdf.processMemoryFile("t.pdf", original.constData(), size_t(original.size()));
            pdf.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayItem(0).replaceKey("/DA", QPDFObjectHandle::newString("/Odd 10 Tf 0 g"));
            odd = bytesOf(pdf);
        }
        form = FormReader::read(odd);
        form.fields[0].value = u"MM"_s;
        r = FormWriter::writeForm(odd, form.fields);
        QVERIFY2(r.ok(), qPrintable(r.problem));
        stream = streamOf(r.pdf);
        QVERIFY(stream.contains("/Tx BMC"));
        QVERIFY(stream.contains("MM"));
    }
};

QTEST_GUILESS_MAIN(AppearanceTest)
#include "appearancetest.moc"
