// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldspec.h"

#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

#include <functional>

// Copies of fields, as new fields with names of their own: what pasting and duplicating
// make. A printed form often repeats a row of fields, so a copy's name counts on from the
// original's ("Qty 1" → "Qty 2"), and a calculation within the copied fields works on the
// copies ("Qty 2 * Price 2"), not on the row it was copied from.
namespace FieldCopy
{
// The next name after `name` that `taken` says is free: the number at its end counted
// up, keeping its leading zeros ("Item09" → "Item10"), or " 2" (or "_2") added if it
// has none.
QString nextName(const QString &name, const std::function<bool(const QString &)> &taken);

struct Target {
    // Whether a new field of `kind` can be called `name` where the copies go (another
    // radio button of the same name is fine: it joins that group).
    std::function<bool(const QString &name, FieldSpec::Kind kind)> nameFree;
    // The export values of the radio buttons called `name` there; none if there's no group.
    std::function<QStringList(const QString &name)> groupExports;
};

// Copies of `originals` (with the page and box each copy goes to) as new fields, in the
// same order. `wholeGroups` are the radio groups all of whose buttons were copied: those
// become a new group; a button copied on its own (even the only one of its group) joins
// its group as another choice.
// A field's own JavaScript isn't copied: Blankett doesn't hold it.
QList<FieldSpec> make(const QList<FieldSpec> &originals, const QSet<QString> &wholeGroups, const Target &target);
}
