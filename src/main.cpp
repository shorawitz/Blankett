// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QIcon>
#include <QLoggingCategory>

#include <poppler-qt6.h>

#include <KAboutData>
#include <KLocalizedString>

using namespace Qt::StringLiterals;

// What Poppler says while drawing pages (a font the PDF doesn't embed, a damaged
// object it worked around) is for whoever is looking into a PDF, not for everyone who
// starts Blankett from a terminal: QT_LOGGING_RULES="blankett.poppler.debug=true" shows it.
Q_LOGGING_CATEGORY(POPPLER_LOG, "blankett.poppler", QtWarningMsg)

namespace
{
void popplerMessage(const QString &message, const QVariant &)
{
    qCDebug(POPPLER_LOG).noquote() << message;
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    Poppler::setDebugErrorFunction(popplerMessage, QVariant());
    KLocalizedString::setApplicationDomain("blankett");

    KAboutData about(u"blankett"_s,
                     i18n("Blankett"),
                     QStringLiteral(BLANKETT_VERSION),
                     i18n("Add fill-in fields to existing PDFs"),
                     KAboutLicense::GPL_V3,
                     i18n("© 2026 David Christensen"));
    about.setDesktopFileName(u"io.github.shorawitz.Blankett"_s);
    KAboutData::setApplicationData(about);
    QApplication::setWindowIcon(QIcon::fromTheme(u"io.github.shorawitz.Blankett"_s, QIcon(u":/icons/blankett.svg"_s)));

    QCommandLineParser parser;
    about.setupCommandLine(&parser);
    parser.addPositionalArgument(u"file"_s, i18n("PDF to open"), u"[file]"_s);
    // Developer aid: render the window off-screen and save it as a PNG, then quit.
    const QCommandLineOption grabOption(u"grab"_s, i18n("Save a screenshot of the window to <file> and quit."), u"file"_s);
    parser.addOption(grabOption);
    parser.process(app);
    about.processCommandLine(&parser);

    auto *window = new MainWindow;
    if (!parser.positionalArguments().isEmpty())
        window->openFile(parser.positionalArguments().constFirst());
    window->show();

    if (parser.isSet(grabOption)) {
        window->resize(1200, 850);
        QElapsedTimer settle;
        settle.start();
        while (settle.elapsed() < 400)
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        window->grab().save(parser.value(grabOption));
        return 0;
    }
    return app.exec();
}
