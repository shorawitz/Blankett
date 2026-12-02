# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: GPL-3.0-or-later

# PDF work with no window: shared by the app and its tests.
add_library(blankettcore STATIC
    core/fieldcalc.cpp core/fieldcalc.h
    core/fieldformat.cpp core/fieldformat.h
    core/fieldscripts.cpp core/fieldscripts.h
    core/fieldspec.h
    core/formwriter.cpp core/formwriter.h
    core/qpdfbytes.h
)
target_include_directories(blankettcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core)
target_link_libraries(blankettcore PUBLIC Qt6::Gui PkgConfig::QPDF PRIVATE KF6::I18n)
# qpdf reports bad input by throwing; only the core catches, so only it needs exceptions.
kde_target_enable_exceptions(blankettcore PRIVATE)
