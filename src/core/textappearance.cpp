// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "textappearance.h"

#include <QList>

#include <algorithm>
#include <cmath>

namespace TextAppearance
{
namespace
{
constexpr double Padding = 2;     // between the border and the text, as Acrobat leaves
constexpr double Leading = 1.15;  // line height, in font sizes
constexpr double MinimumSize = 4; // automatic sizes never go smaller
// A list's automatic size, and the most an automatic size on several lines grows to.
constexpr double MultilineAutoSize = 12;
// An automatic size is the field's inside height over this, as pdf.js does to match
// Acrobat: room above and below the letters, not letters filling the box.
constexpr double AutoSizeFactor = 1.35;

QByteArray num(double v)
{
    QByteArray s = QByteArray::number(v, 'f', 2);
    while (s.contains('.') && (s.endsWith('0') || s.endsWith('.')))
        s.chop(1);
    return s == "-0" ? QByteArray("0") : s;
}

QByteArray colourOperator(const QColor &c, bool stroke)
{
    return num(c.redF()) + ' ' + num(c.greenF()) + ' ' + num(c.blueF()) + (stroke ? " RG" : " rg");
}

// A PDF string literal of WinAnsi codes.
QByteArray literal(const QByteArray &codes)
{
    QByteArray s = "(";
    for (const char c : codes) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '(' || c == ')' || c == '\\')
            s += '\\' + QByteArray(1, c);
        else if (u < 32 || u > 126)
            s += '\\' + QByteArray::number(u, 8).rightJustified(3, '0');
        else
            s += c;
    }
    return s + ')';
}

// Lines of `text` that fit `width` at `size`: broken at line breaks, then between words;
// a word longer than a line is broken between characters.
QList<QByteArray> wrap(const QString &text, const FontMetrics::Font &font, double size, double width)
{
    QList<QByteArray> lines;
    const QStringList paragraphs = QString(text).replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(u'\r', u'\n').split(u'\n');
    for (const QString &paragraph : paragraphs) {
        QByteArray line;
        for (const QString &word : paragraph.split(u' ')) {
            const QByteArray w = FontMetrics::winAnsi(word);
            const QByteArray candidate = line.isEmpty() ? w : line + ' ' + w;
            if (font.width(candidate, size) <= width || line.isEmpty()) {
                line = candidate;
            } else {
                lines << line;
                line = w;
            }
            while (font.width(line, size) > width && line.size() > 1) {
                qsizetype fit = 1;
                while (fit < line.size() && font.width(line.left(fit + 1), size) <= width)
                    ++fit;
                lines << line.left(fit);
                line = line.mid(fit);
            }
        }
        lines << line;
    }
    return lines;
}

double alignedX(FieldSpec::Align align, double left, double right, double textWidth)
{
    switch (align) {
    case FieldSpec::Align::Centre:
        return left + (right - left - textWidth) / 2;
    case FieldSpec::Align::Right:
        return right - textWidth;
    case FieldSpec::Align::Left:
        break;
    }
    return left;
}

// The automatic size of text on several lines: the largest, to a tenth of a point and
// no more than 12, at which the wrapped text fits in `height`; never below the smallest.
double multilineSize(const QString &text, const FontMetrics::Font &font, double height, double width)
{
    if (height <= 0 || width <= 0)
        return MinimumSize;
    for (int tenths = int(MultilineAutoSize * 10); tenths > int(MinimumSize * 10); --tenths) {
        const double size = tenths / 10.0;
        if (wrap(text, font, size, width).size() * size * Leading <= height)
            return size;
    }
    return MinimumSize;
}
} // namespace

QByteArray content(const Input &in, const FontMetrics::Font &font)
{
    const double w = in.box.width();
    const double h = in.box.height();
    const double bw = in.border.isValid() ? 1 : 0;
    QByteArray out = frame(in.box, in.border, in.background);

    // The text goes inside the border and padding, clipped there.
    const double left = bw + Padding;
    const double right = w - bw - Padding;
    const double lineHeight = font.ascent - font.descent;
    out += "/Tx BMC\nq\n" + num(bw) + ' ' + num(bw) + ' ' + num(w - 2 * bw) + ' ' + num(h - 2 * bw) + " re W n\n";

    auto show = [&](double size, double x, double y, const QByteArray &codes) {
        out += "BT\n/" + in.fontName + ' ' + num(size) + " Tf " + in.colour + '\n' + num(x) + ' ' + num(y) + " Td\n" + literal(codes) + " Tj\nET\n";
    };

    if (in.listBox) {
        const double size = in.fontSize > 0 ? in.fontSize : MultilineAutoSize;
        const double step = size * Leading;
        double top = h - bw;
        for (const QString &item : in.items) {
            if (top <= bw)
                break;
            if (item == in.text) // the chosen item, marked as Acrobat does
                out += "0.6 0.75 0.85 rg " + num(bw) + ' ' + num(top - step) + ' ' + num(w - 2 * bw) + ' ' + num(step) + " re f\n";
            const QByteArray codes = FontMetrics::winAnsi(item);
            show(size, alignedX(in.align, left, right, font.width(codes, size)), top - step - font.descent * size + (step - lineHeight * size) / 2, codes);
            top -= step;
        }
        return out + "Q\nEMC\n";
    }

    const QString text = in.password ? QString(in.text.size(), u'*') : in.text;
    if (text.isEmpty())
        return out + "Q\nEMC\n";

    if (in.comb && in.maxLength > 0) {
        // One character in the middle of each box, from the first box.
        const QByteArray codes = FontMetrics::winAnsi(text).left(in.maxLength);
        const double cell = w / in.maxLength;
        double size = in.fontSize > 0 ? in.fontSize : std::max(MinimumSize, (h - 2 * bw) / AutoSizeFactor);
        const double y = (h - lineHeight * size) / 2 - font.descent * size;
        for (qsizetype i = 0; i < codes.size(); ++i) {
            const QByteArray one = codes.mid(i, 1);
            show(size, i * cell + (cell - font.width(one, size)) / 2, y, one);
        }
        return out + "Q\nEMC\n";
    }

    if (in.multiline) {
        const double size = in.fontSize > 0 ? in.fontSize : multilineSize(text, font, h - 2 * bw - 2 * Padding, right - left);
        const QList<QByteArray> lines = wrap(text, font, size, right - left);
        double baseline = h - bw - Padding - font.ascent * size;
        for (const QByteArray &line : lines) {
            if (baseline + font.ascent * size < bw)
                break;
            show(size, alignedX(in.align, left, right, font.width(line, size)), baseline, line);
            baseline -= size * Leading;
        }
        return out + "Q\nEMC\n";
    }

    // One line, in the middle of the field's height; an automatic size fills the height
    // and shrinks until the text fits the width.
    const QByteArray codes = FontMetrics::winAnsi(text);
    double size = in.fontSize;
    if (size <= 0) {
        size = std::max(MinimumSize, (h - 2 * bw) / AutoSizeFactor);
        const double needed = font.width(codes, size);
        if (needed > right - left && needed > 0)
            size = std::max(MinimumSize, size * (right - left) / needed);
    }
    const double y = (h - lineHeight * size) / 2 - font.descent * size;
    show(size, alignedX(in.align, left, right, font.width(codes, size)), y, codes);
    return out + "Q\nEMC\n";
}

QByteArray frame(QSizeF box, const QColor &border, const QColor &background, bool round)
{
    const double w = box.width();
    const double h = box.height();
    const double bw = border.isValid() ? 1 : 0;
    QByteArray out;
    if (!round) {
        if (background.isValid())
            out += colourOperator(background, false) + " 0 0 " + num(w) + ' ' + num(h) + " re f\n";
        if (bw > 0)
            out += colourOperator(border, true) + ' ' + num(bw) + " w " + num(bw / 2) + ' ' + num(bw / 2) + ' ' + num(w - bw) + ' ' + num(h - bw) + " re S\n";
        return out;
    }
    // A circle in the middle of the box, from four Bézier quarters.
    auto circle = [&](double r) {
        const double cx = w / 2;
        const double cy = h / 2;
        const double k = r * 0.5523; // the control points' distance for a quarter circle
        auto p = [](double x, double y) {
            return num(x) + ' ' + num(y);
        };
        return p(cx + r, cy) + " m\n" + p(cx + r, cy + k) + ' ' + p(cx + k, cy + r) + ' ' + p(cx, cy + r) + " c\n" + p(cx - k, cy + r) + ' '
            + p(cx - r, cy + k) + ' ' + p(cx - r, cy) + " c\n" + p(cx - r, cy - k) + ' ' + p(cx - k, cy - r) + ' ' + p(cx, cy - r) + " c\n" + p(cx + k, cy - r)
            + ' ' + p(cx + r, cy - k) + ' ' + p(cx + r, cy) + " c\n";
    };
    const double r = std::min(w, h) / 2;
    if (background.isValid())
        out += colourOperator(background, false) + '\n' + circle(r) + "f\n";
    if (bw > 0)
        out += colourOperator(border, true) + ' ' + num(bw) + " w\n" + circle(r - bw / 2) + "S\n";
    return out;
}
}
