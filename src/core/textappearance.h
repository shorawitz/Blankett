// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldspec.h"
#include "fontmetrics.h"

#include <QByteArray>
#include <QColor>
#include <QSizeF>
#include <QStringList>

// Draws a text or list field's normal appearance the way Acrobat lays one out: its
// background and border, then the text inside them in the field's font, aligned (/Q),
// sized to fit when the size is automatic, wrapped on several lines, or one character
// per box (comb). qpdf's own drawing can't align text, so Blankett draws these.
namespace TextAppearance
{
struct Input {
    QSizeF box;              // the field as shown (sides swapped for a quarter turn)
    QByteArray fontName;     // the font's name in the resources, without the slash
    double fontSize = 0;     // 0: automatic
    QByteArray colour = "0 g"; // the colour operators of the field's /DA
    FieldSpec::Align align = FieldSpec::Align::Left;
    bool multiline = false;
    bool comb = false;
    bool password = false;
    int maxLength = 0;
    QString text;            // what the field shows (formatted)
    // A list box shows its items, with the chosen one marked; text is then unused.
    bool listBox = false;
    QStringList items;
    QColor border;           // invalid: none
    QColor background;       // invalid: none
};

// The content stream of the appearance, for a form XObject with /BBox [0 0 w h].
QByteArray content(const Input &input, const FontMetrics::Font &font);

// A field's background and border (1 point, inside the box), as the start of an
// appearance of `box`; `round` draws them as the circle a radio button is. Nothing for
// invalid colours.
QByteArray frame(QSizeF box, const QColor &border, const QColor &background, bool round = false);
}
