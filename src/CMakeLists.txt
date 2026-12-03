# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: GPL-3.0-or-later

# PDF work with no window: shared by the app and its tests.
add_library(blankettcore STATIC
    core/fieldcalc.cpp core/fieldcalc.h
    core/fieldflags.h
    core/fieldrename.cpp core/fieldrename.h
    core/fieldcopy.cpp core/fieldcopy.h
    core/fieldformat.cpp core/fieldformat.h
    core/fieldscripts.cpp core/fieldscripts.h
    core/fieldspec.h
    core/fontmetrics.cpp core/fontmetrics.h
    core/formreader.cpp core/formreader.h
    core/formwriter.cpp core/formwriter.h
    core/pagegeometry.cpp core/pagegeometry.h
    core/pdfpages.cpp core/pdfpages.h
    core/qpdfbytes.h
    core/textappearance.cpp core/textappearance.h
)
target_include_directories(blankettcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/core)
target_link_libraries(blankettcore PUBLIC Qt6::Gui PkgConfig::QPDF PRIVATE KF6::I18n)
# qpdf reports bad input by throwing; only the core catches, so only it needs exceptions.
kde_target_enable_exceptions(blankettcore PRIVATE)

# The window, the page view and the field items.
add_library(blankettui STATIC
    ui/calculationorderdialog.cpp ui/calculationorderdialog.h
    ui/fielditem.cpp ui/fielditem.h
    ui/mainwindow.cpp ui/mainwindow.h
    ui/pageview.cpp ui/pageview.h
    ui/propertiespanel.cpp ui/propertiespanel.h
    ui/thumbnailpanel.cpp ui/thumbnailpanel.h
)
target_include_directories(blankettui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ui)
target_link_libraries(blankettui PUBLIC
    blankettcore
    Qt6::Widgets
    PkgConfig::POPPLER_QT6
    KF6::ConfigWidgets
    KF6::CoreAddons
    KF6::I18n
    KF6::WidgetsAddons
    KF6::XmlGui
)

add_executable(blankett main.cpp blankett.qrc)
target_compile_definitions(blankett PRIVATE BLANKETT_VERSION="${PROJECT_VERSION}")
target_link_libraries(blankett PRIVATE blankettui)

install(TARGETS blankett ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
