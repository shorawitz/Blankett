// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldcalc.h"
#include "fieldformat.h"

#include <QString>

// The JavaScript a field carries for its format, keystroke, validation and calculation,
// written the way Acrobat writes it from its field properties, so Acrobat, Okular and
// Kachet all read it: AFNumber_*, AFPercent_*, AFDate_*, AFTime_*, AFSpecial_*,
// AFRange_Validate, AFSimple_Calculate and simplified field notation.
//
// This is the writing half of FieldFormat::parse and FieldCalc::parse: whatever these
// functions write, those read back as the same rule (autotests/fieldscriptstest.cpp).
namespace FieldScripts
{
struct Scripts {
    QString keystroke; // /AA /K
    QString format;    // /AA /F
    QString validate;  // /AA /V
};

Scripts forRule(const FieldFormat::Rule &rule);

// The calculate script (/AA /C); empty for Kind::None or a notation that doesn't parse.
// Simplified field notation keeps the expression in Acrobat's /** BVCALC … EVCALC **/
// comment, followed by the JavaScript that works it out, which is what Acrobat runs.
QString forCalculation(const FieldCalc::Calculation &calculation);

// A JavaScript string literal: "text", with quotes, backslashes and line breaks escaped.
QString literal(const QString &text);
}
