# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: GPL-3.0-or-later

include(ECMAddTests)
find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Test)

# What Blankett writes, read back with Kachet's reader.
ecm_add_tests(
    fieldscriptstest.cpp
    fieldrenametest.cpp
    fieldcopytest.cpp
    LINK_LIBRARIES blankettcore KF6::I18n Qt6::Test
)

# The written PDF, read the way a viewer reads it (Poppler) and checked with qpdf.
ecm_add_tests(
    formwritertest.cpp
    LINK_LIBRARIES blankettcore PkgConfig::POPPLER_QT6 Qt6::Test
)

# Text and list fields drawn by Blankett, checked in Poppler's drawing.
ecm_add_tests(
    appearancetest.cpp
    LINK_LIBRARIES blankettcore PkgConfig::POPPLER_QT6 Qt6::Test
)

# A form Blankett made, filled in with Poppler as Kachet and Okular fill one.
ecm_add_tests(
    filltest.cpp
    LINK_LIBRARIES blankettcore PkgConfig::POPPLER_QT6 Qt6::Test
)

# A form's own fields read back and changed in place.
ecm_add_tests(
    formedittest.cpp
    LINK_LIBRARIES blankettcore KF6::I18n Qt6::Test
)

# The design window, with its real actions, off-screen.
ecm_add_test(designtest.cpp
    ${CMAKE_SOURCE_DIR}/src/blankett.qrc
    TEST_NAME designtest
    LINK_LIBRARIES blankettui PkgConfig::QPDF PkgConfig::POPPLER_QT6 Qt6::Test
)
set_tests_properties(designtest PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
