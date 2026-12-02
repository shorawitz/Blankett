// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldcalc.h"
#include "fieldformat.h"

#include <QColor>
#include <QRectF>
#include <QString>
#include <QStringList>

// Where a field came from in the opened PDF: the field's object and the widget's (the
// same object when they are merged, as they usually are). All zero for a new field.
struct FieldRef {
    int field = 0;
    int fieldGen = 0;
    int widget = 0;
    int widgetGen = 0;
    bool isNew() const { return field == 0; }
    friend bool operator==(const FieldRef &, const FieldRef &) = default;
};

// One fill-in field as the form's maker designs it: what kind it is, where it sits and
// what it accepts. FormWriter turns it into an AcroForm field and widget in the PDF.
struct FieldSpec {
    enum class Kind { Text, CheckBox, Radio, ComboBox, ListBox, Signature };
    enum class Align { Left = 0, Centre = 1, Right = 2 }; // the PDF's /Q

    Kind kind = Kind::Text;
    // Fully qualified name, such as "Price" or "Item.1". Radio buttons that share a name
    // are one group, one button each.
    QString name;
    QString tooltip; // /TU: what screen readers and hover text say

    int page = 0;  // 0-based
    // In the page's default user space: PDF points, origin at the bottom left, so
    // rect.y() is the lower edge.
    QRectF rect;

    bool required = false;
    bool readOnly = false;
    bool noExport = false;

    // Text
    bool multiline = false;
    bool password = false;
    bool doNotScroll = false;
    bool comb = false; // needs maxLength
    int maxLength = 0; // 0: no limit

    // Text and choices
    double fontSize = 0; // 0: auto
    Align align = Align::Left;
    QString value;        // /V, and /DV
    QStringList options;  // ComboBox and ListBox: the items, in order
    bool editable = false; // ComboBox: may type something not in the list
    bool sorted = false;
    bool multiSelect = false; // ListBox

    // CheckBox and Radio: the name of the "on" state, such as "Yes" or "Small".
    QString exportValue = QStringLiteral("Yes");
    bool checked = false;

    // Text: format, keystroke and validation (Acrobat's AF functions), and calculation.
    FieldFormat::Rule format;
    FieldCalc::Calculation calculation;

    // Invalid: none. A printed form has its own lines and boxes, so new fields have no
    // border or background of their own unless asked for.
    QColor border;
    QColor background;

    // For a field read from the PDF: where it is, so saving changes it in place.
    FieldRef origin;
    // Its format, check or calculation is JavaScript Blankett doesn't read: saving keeps
    // those scripts exactly as they are, whatever `format` and `calculation` say.
    bool customScripts = false;
    // Its calculation is JavaScript Blankett doesn't read (so `calculation` is None),
    // but it still calculates, and has a place in the calculation order.
    bool ownCalculation = false;

    // Whether it is worked out from other fields, and so has a place in /CO.
    bool calculates() const
    {
        return kind == Kind::Text && (calculation.kind != FieldCalc::Calculation::Kind::None || ownCalculation);
    }
};
