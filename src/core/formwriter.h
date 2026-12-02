// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldspec.h"

#include <QByteArray>
#include <QList>
#include <QString>

// Adds fill-in fields to an existing PDF, in place: the pages' content streams, fonts and
// images are kept as they are, and only the AcroForm, the fields and their widget
// annotations are added. The page is never drawn again, which is what keeps a real form
// intact (a program that rebuilds the pages, as Scribus does on import, mangles it).
//
// What it writes is plain AcroForm with Acrobat's form JavaScript, so Acrobat, Okular and
// Kachet read the same fields, formats, checks and calculations.
namespace FormWriter
{
struct Result {
    QByteArray pdf;  // empty if it failed
    QString problem; // why, for the person designing the form
    bool ok() const { return problem.isEmpty(); }
};

// Adds `fields` to `pdf`. Calculated fields are added to the form's calculation order
// (/CO) after any already there, in the order given.
//
// Refuses, leaving nothing half done: a file qpdf can't read, an encrypted file, a
// digitally signed file (rewriting it would break the signatures), a page that isn't
// there, and a name already used by another field (radio buttons excepted: buttons with
// the same name are one group).
Result addFields(const QByteArray &pdf, const QList<FieldSpec> &fields);

// Makes the form's fields `fields`: the ones read from it (FormReader) that are listed
// are changed in place where they differ, the ones not listed are removed, and the new
// ones (no origin) are added. Fields FormReader locks are never touched. Only what
// changed is written, so what Blankett doesn't model about a field stays as it was.
//
// `calculationOrder` is the order calculated fields are worked out in (/CO), as indexes
// into `fields`; fields that calculate but aren't listed follow, in the order of
// `fields`. Without one, the fields keep their places and fields that start calculating
// join the end. Locked fields keep their own places in /CO either way, and /CO is left
// as it is when the order of Blankett's fields in it doesn't change.
Result writeForm(const QByteArray &pdf, const QList<FieldSpec> &fields, const QList<int> &calculationOrder = {});
}
