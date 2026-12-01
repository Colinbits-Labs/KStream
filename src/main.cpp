// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "demo/demomailbox.h"
#include "gmail/account.h"
#include "kstream_version.h"
#include "ui/mailview.h"
#include "ui/mainwindow.h"

#include <KAboutData>
#include <KCrash>
#include <KIconTheme>
#include <KLocalizedString>
#include <KStyleManager>

#include <QApplication>
#include <QCommandLineParser>
#include <QTimer>

using namespace Qt::StringLiterals;

int main(int argc, char *argv[])
{
    // Breeze icons and style even outside Plasma; must run before QApplication.
    KIconTheme::initTheme();
    KStream::Ui::MailView::registerScheme();
    QApplication app(argc, argv);
    KStyleManager::initStyle();
    KLocalizedString::setApplicationDomain("kstream");

    KAboutData about(u"kstream"_s,
                     i18nc("@title application name", "KStream"),
                     QStringLiteral(KSTREAM_VERSION_STRING),
                     i18nc("@info application description", "A native KDE client for Gmail"),
                     KAboutLicense::GPL_V3,
                     i18nc("@info copyright", "© 2026 Colin Wood"));
    about.setDesktopFileName(u"io.github.colinbits_labs.kstream"_s);
    about.setLicense(KAboutLicense::GPL_V3, KAboutLicense::OrLaterVersions);
    about.setHomepage(u"https://github.com/Colinbits-Labs/KStream"_s);
    about.setBugAddress("https://github.com/Colinbits-Labs/KStream/issues");
    KAboutData::setApplicationData(about);
    QApplication::setWindowIcon(QIcon::fromTheme(u"internet-mail"_s));
    KCrash::initialize();

    QCommandLineParser parser;
    const QCommandLineOption screenshot(u"screenshot"_s, i18nc("@info:shell", "Render the window to <file> and exit."), u"file"_s);
    parser.addOption(screenshot);
    const QCommandLineOption demo(u"demo"_s, i18nc("@info:shell", "Show a built-in demo mailbox instead of signing in."));
    parser.addOption(demo);
    about.setupCommandLine(&parser);
    parser.process(app);
    about.processCommandLine(&parser);

    if (parser.isSet(screenshot)) {
        // A global menu would not appear in the grab, and creating its platform
        // menubar crashes Qt under the offscreen platform.
        QApplication::setAttribute(Qt::AA_DontUseNativeMenuBar);
    }

    KStream::Gmail::Account account;
    auto *window = new KStream::Ui::MainWindow(parser.isSet(demo) ? nullptr : &account);
    window->setAttribute(Qt::WA_DeleteOnClose);
    if (parser.isSet(demo)) {
        auto mailbox = KStream::Demo::generate(300, QDateTime::currentDateTime());
        window->showMailbox(mailbox.account, mailbox.labels, std::move(mailbox.threads));
    } else {
        window->start();
    }
    window->show();

    if (parser.isSet(screenshot)) {
        const QString path = parser.value(screenshot);
        // Give the style and fonts one event-loop turn to settle before grabbing.
        QTimer::singleShot(500, window, [window, path] {
            const bool saved = window->grab().save(path);
            QApplication::exit(saved ? 0 : 1);
        });
    }
    return QApplication::exec();
}
