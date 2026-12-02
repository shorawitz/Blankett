// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pdfpages.h"

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>

QList<PageGeometry> pageGeometries(const QByteArray &bytes)
{
    QList<PageGeometry> pages;
    try {
        QPDF pdf;
        pdf.setSuppressWarnings(true);
        pdf.processMemoryFile("form.pdf", bytes.constData(), size_t(bytes.size()));
        for (QPDFPageObjectHelper &page : QPDFPageDocumentHelper(pdf).getAllPages()) {
            // /Rotate is inheritable, so it is looked up the page tree.
            const QPDFObjectHandle rotate = page.getAttribute("/Rotate", false);
            const auto r = page.getCropBox(false, false).getArrayAsRectangle();
            pages << PageGeometry::fromBox(r.llx, r.lly, r.urx, r.ury, rotate.isNumber() ? int(rotate.getNumericValue()) : 0);
        }
    } catch (const std::exception &) {
        pages.clear();
    }
    return pages;
}
