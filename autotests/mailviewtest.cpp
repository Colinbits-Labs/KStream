// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/mailview.h"

#include <QApplication>
#include <QDesktopServices>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTest>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineScript>

using namespace Qt::StringLiterals;
using namespace KStream;

class MailViewTest : public QObject
{
    Q_OBJECT

public Q_SLOTS:
    /// Stands in for the system browser.
    void openUrl(const QUrl &url)
    {
        m_opened.append(url);
    }

private:
    QList<QUrl> m_opened;
    /// Hosts the view the way a message card does.
    std::unique_ptr<QWidget> m_window;
    Ui::MailView *m_view = nullptr;

    void load(const QString &html)
    {
        QSignalSpy loaded(m_view->page(), &QWebEnginePage::loadFinished);
        m_view->setMessage(u"m"_s, html);
        QVERIFY(loaded.wait(15000));
        QVERIFY(loaded.constFirst().constFirst().toBool());
    }

    /// Runs @p script in the application's isolated world, which works with
    /// the mail's scripts off.
    QVariant evaluate(const QString &script)
    {
        QVariant result;
        bool done = false;
        m_view->page()->runJavaScript(script, QWebEngineScript::ApplicationWorld, [&](const QVariant &value) {
            result = value;
            done = true;
        });
        if (!QTest::qWaitFor([&] {
                return done;
            })) {
            qFatal("script did not finish: %s", qPrintable(script));
        }
        return result;
    }

    /// Clicks the element with @p id the way a user would.
    void click(const QString &id)
    {
        const QVariantList centre =
            evaluate(
                u"(() => { const r = document.getElementById('%1').getBoundingClientRect(); return [r.x + r.width / 2, r.y + r.height / 2]; })()"_s.arg(id))
                .toList();
        QWidget *input = m_view->focusProxy();
        QVERIFY(input);
        const QPoint at(centre.at(0).toInt(), centre.at(1).toInt());
        // Chromium drops input that arrives before its first painted frame.
        QTest::mouseMove(input, at);
        QTest::qWait(300);
        QTest::mouseClick(input, Qt::LeftButton, {}, at);
    }

    [[nodiscard]] static QString css(const QColor &colour)
    {
        return u"rgb(%1, %2, %3)"_s.arg(colour.red()).arg(colour.green()).arg(colour.blue());
    }

private Q_SLOTS:
    void initTestCase()
    {
        QDesktopServices::setUrlHandler(u"https"_s, this, "openUrl");
    }

    void cleanupTestCase()
    {
        QDesktopServices::unsetUrlHandler(u"https"_s);
    }

    void init()
    {
        m_opened.clear();
        m_window = std::make_unique<QWidget>();
        auto *layout = new QVBoxLayout(m_window.get());
        m_view = new Ui::MailView(m_window.get());
        layout->addWidget(m_view);
        layout->addStretch();
        m_window->resize(400, 1000);
        m_window->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_window.get()));
    }

    void cleanup()
    {
        m_window.reset();
    }

    void scriptsDoNotRun()
    {
        load(u"<title>before</title><script>document.title = 'script';</script><img src='missing' onerror=\"document.title = 'handler'\">"_s);
        QCOMPARE(m_view->page()->title(), u"before"_s);
        QCOMPARE(evaluate(u"document.title"_s).toString(), u"before"_s);
    }

    void remoteRequestsAreBlocked()
    {
        QTcpServer tracker;
        QVERIFY(tracker.listen(QHostAddress::LocalHost));
        int connections = 0;
        connect(&tracker, &QTcpServer::newConnection, this, [&] {
            ++connections;
        });
        const QString base = u"http://127.0.0.1:%1/"_s.arg(tracker.serverPort());
        load(u"<link rel='stylesheet' href='%1style.css'><img src='%1pixel.png'><p style='background-image: url(%1bg.png)'>Hi</p>"_s.arg(base));
        QTest::qWait(500);
        QCOMPARE(connections, 0);
    }

    void linksOpenInTheBrowser()
    {
        load(u"<p><a id='same' href='https://example.com/same'>same</a></p><p><a id='blank' target='_blank' href='https://example.com/blank'>blank</a></p>"_s);
        const QUrl document = m_view->url();
        click(u"same"_s);
        QTRY_COMPARE(m_opened, QList<QUrl>{QUrl(u"https://example.com/same"_s)});
        click(u"blank"_s);
        QTRY_COMPARE(m_opened.size(), 2);
        QCOMPARE(m_opened.at(1), QUrl(u"https://example.com/blank"_s));
        QCOMPARE(m_view->url(), document);
    }

    void plainMailFollowsTheTheme()
    {
        load(u"<p>Hello</p>"_s);
        QCOMPARE(evaluate(u"getComputedStyle(document.documentElement).color"_s).toString(), css(m_view->palette().color(QPalette::Text)));
        QCOMPARE(evaluate(u"getComputedStyle(document.documentElement).backgroundColor"_s).toString(), css(m_view->palette().color(QPalette::Base)));
    }

    void styledMailKeepsItsColours()
    {
        load(u"<table bgcolor='#fafafa'><tr><td>Hello</td></tr></table>"_s);
        QCOMPARE(evaluate(u"getComputedStyle(document.documentElement).color"_s).toString(), css(Qt::black));
    }

    void spotsMailWithItsOwnColours_data()
    {
        QTest::addColumn<QString>("html");
        QTest::addColumn<bool>("own");
        QTest::newRow("plain") << u"<p>Colors are nice</p>"_s << false;
        QTest::newRow("bgcolor") << u"<td bgcolor=\"#fff\">"_s << true;
        QTest::newRow("style") << u"<p style=\"COLOR: red\">"_s << true;
        QTest::newRow("background") << u"<div style=\"background-image: url(x)\">"_s << true;
    }

    void spotsMailWithItsOwnColours()
    {
        QFETCH(QString, html);
        QFETCH(bool, own);
        QCOMPARE(Ui::hasOwnColours(html), own);
    }

    void heightFollowsTheContent()
    {
        // Nothing shows until the message is laid out.
        QCOMPARE(m_view->height(), 0);
        QSignalSpy rendered(m_view, &Ui::MailView::rendered);
        load(u"<div style='height: 900px'></div>"_s);
        QTRY_COMPARE(m_view->height(), 900);
        QCOMPARE(rendered.count(), 1);
        load(u"<div style='height: 40px'></div>"_s);
        QTRY_COMPARE(m_view->height(), 40);
    }
};

int main(int argc, char *argv[])
{
    Ui::MailView::registerScheme();
    QApplication app(argc, argv);
    MailViewTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "mailviewtest.moc"
