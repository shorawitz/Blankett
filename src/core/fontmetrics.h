// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QString>

#include <array>

// How wide text is in a field's font, so Blankett can place it (right-aligned, centred,
// wrapped, one character per box) when drawing the field's appearance.
namespace FontMetrics
{
struct Font {
    bool known = false;
    std::array<double, 256> widths{}; // per code, in thousandths of the font size
    double ascent = 0.718;            // of the font size: Helvetica's, unless the font says
    double descent = -0.207;

    double width(const QByteArray &codes, double size) const;
};

// The widths of one of the standard fonts readers have built in, by its /BaseFont:
// Helvetica (and Arial), Helvetica-Bold (and Arial bold), Times-Roman (and Times New
// Roman) and Courier. Not known for any other.
Font standard(const QString &baseFont);

// Text as WinAnsiEncoding codes, as a simple font's strings hold it; a character the
// encoding doesn't have becomes "?".
QByteArray winAnsi(const QString &text);
}
