// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>

inline QByteArray bytesOf(QPDF &pdf)
{
    QPDFWriter w(pdf);
    w.setOutputMemory();
    w.write();
    auto buf = w.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
}

// A printed-only form: two Letter pages of text and lines, no fields.
inline QByteArray makePlainPdf()
{
    QPDF pdf;
    pdf.emptyPDF();
    auto name = [](const char *n) { return QPDFObjectHandle::newName(n); };
    QPDFObjectHandle helv = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name("/Helvetica")}}));
    for (const char *content : {"BT /F1 12 Tf 72 700 Td (Quantity:) Tj ET 150 695 m 400 695 l S\n", "BT /F1 12 Tf 72 700 Td (Page two) Tj ET\n"}) {
        QPDFObjectHandle page = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
            {"/Type", name("/Page")},
            {"/MediaBox", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(0, 0, 612, 792))},
            {"/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/F1", helv}})}})},
            {"/Contents", pdf.newStream(content)},
        }));
        QPDFPageDocumentHelper(pdf).addPage(QPDFPageObjectHelper(page), false);
    }
    return bytesOf(pdf);
}
