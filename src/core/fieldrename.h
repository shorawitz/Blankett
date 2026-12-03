// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldcalc.h"

#include <QHash>
#include <QString>

// A field's new name in the calculations that use it, so renaming a field doesn't leave
// a total adding up a field that's no longer there.
namespace FieldRename
{
// Whether `calculation` uses the field called `name` (the whole name, not part of one).
bool uses(const FieldCalc::Calculation &calculation, const QString &name);

// `calculation` with `from` as `to`. A sum's list gets the new name in the old one's
// place; a formula keeps its spacing, with the new name written as simplified field
// notation needs it (a backslash before a space or sign).
FieldCalc::Calculation renamed(const FieldCalc::Calculation &calculation, const QString &from, const QString &to);
// The same for several names at once, each read once, so "A"→"B" and "B"→"C" don't
// both end up as "C".
FieldCalc::Calculation renamed(const FieldCalc::Calculation &calculation, const QHash<QString, QString> &names);

// A field name as simplified field notation writes it: Unit\ Price.
QString inNotation(const QString &name);
}
