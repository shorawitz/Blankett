// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "pagegeometry.h"

#include <QByteArray>
#include <QList>

// How each page of a PDF is shown (CropBox and /Rotate), read with qpdf, so a box drawn
// on the page as shown can be written in the page's own coordinates. Empty if the file
// can't be read.
QList<PageGeometry> pageGeometries(const QByteArray &pdf);
