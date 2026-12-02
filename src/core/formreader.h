// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldspec.h"

#include <QByteArray>
#include <QList>
#include <QString>

class QPDF;

// Reads a PDF's own fill-in fields back as FieldSpecs, so they can be changed like new
// ones. Each spec carries its origin, and saving changes that field in place.
//
// A field Blankett can't show faithfully is read as locked instead: it is shown, its
// name is kept, and saving leaves it exactly as it is.
namespace FormReader
{
struct LockedField {
    QString name;
    int page = 0;
    QRectF rect; // the page's user space, as FieldSpec::rect
    QString reason;
};

struct Form {
    QList<FieldSpec> fields; // radio buttons: one spec per button, sharing the group's name
    QList<LockedField> locked;
    // The form's calculation order (/CO): indexes into `fields`, first worked out first.
    // Locked fields keep their own places in it, so they aren't listed.
    QList<int> calculationOrder;
    bool hasXfa = false;  // the form also has an XFA version, which some readers prefer
    QString problem;      // if it couldn't be read at all
    bool ok() const { return problem.isEmpty(); }
};

Form read(const QByteArray &pdf);
// The same, on a document qpdf already has open (the writer uses it).
Form read(QPDF &pdf);
}
