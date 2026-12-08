// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/mailview.h"
#include "gmailfixtures.h"

#include <QApplication>
#include <QDesktopServices>
#include <QHttpServer>
#include <QHttpServerRequest>
#include <QHttpServerResponse>
#include <QSignalSpy>
#include <QSslKey>
#include <QSslServer>
#include <QTcpServer>
#include <QTest>
#include <QVBoxLayout>
#include <QWebEnginePage>
#include <QWebEngineScript>

using namespace Qt::StringLiterals;
using namespace KStream;

/// A sender's image host, img.example on 127.0.0.1, over TLS, recording what is asked of it.
class ImageHost
{
public:
    // bind() hands the listener to the HTTP server, which deletes it.
    ImageHost()
        : m_tls(new QSslServer)
    {
        QSslConfiguration tls = QSslConfiguration::defaultConfiguration();
        tls.setLocalCertificate(QSslCertificate(fixture(u"localhost.crt"_s)));
        tls.setPrivateKey(QSslKey(fixture(u"localhost.key"_s), QSsl::Ec));
        m_tls->setSslConfiguration(tls);
        if (!m_tls->listen(QHostAddress::LocalHost) || !m_server.bind(m_tls)) {
            qFatal("image host did not start");
        }
        m_server.route(u"/<arg>"_s, [this](const QString &file, const QHttpServerRequest &request) {
            requests.append({file, request.headers()});
            if (file != "pixel.png"_L1) {
                return QHttpServerResponse(QHttpServerResponse::StatusCode::NotFound);
            }
            // A 1x1 transparent PNG, cacheable like a sender's logo.
            QHttpServerResponse response(
                "image/png",
                QByteArray::fromBase64("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg=="));
            QHttpHeaders headers = response.headers();
            headers.append(QHttpHeaders::WellKnownHeader::CacheControl, "max-age=3600");
            response.setHeaders(std::move(headers));
            return response;
        });
    }

    [[nodiscard]] QString url(const QString &scheme, const QString &file) const
    {
        return u"%1://img.example:%2/%3"_s.arg(scheme).arg(m_tls->serverPort()).arg(file);
    }

    [[nodiscard]] QStringList files() const
    {
        QStringList files;
        for (const auto &request : requests) {
            files.append(request.file);
        }
        return files;
    }

    struct Request {
        QString file;
        QHttpHeaders headers;
    };
    QList<Request> requests;

private:
    QHttpServer m_server;
    QSslServer *m_tls;
};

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

    void load(const QString &html, bool remoteImages = false)
    {
        QSignalSpy loaded(m_view->page(), &QWebEnginePage::loadFinished);
        m_view->setMessage(u"m"_s, html, remoteImages);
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
        const QString base = u"//127.0.0.1:%1/"_s.arg(tracker.serverPort());
        load(
            u"<link rel='stylesheet' href='http:%1style.css'><img src='http:%1pixel.png'><img src='https:%1secure.png'><p style='background-image: url(https:%1bg.png)'>Hi</p>"_s
                .arg(base));
        QTest::qWait(500);
        QCOMPARE(connections, 0);
    }

    void allowedImagesLoadPrivately()
    {
        ImageHost host;
        load(u"<link rel='stylesheet' href='%1'><img id='logo' src='%2'>"_s.arg(host.url(u"https"_s, u"style.css"_s), host.url(u"https"_s, u"pixel.png"_s)),
             true);
        QTRY_COMPARE(evaluate(u"document.getElementById('logo').naturalWidth"_s).toInt(), 1);
        QCOMPARE(host.files(), QStringList{u"pixel.png"_s});
        const QHttpHeaders &headers = host.requests.constFirst().headers;
        QVERIFY(!headers.contains(QHttpHeaders::WellKnownHeader::Referer));
        QVERIFY(!headers.contains(QHttpHeaders::WellKnownHeader::Cookie));
    }

    void insecureImagesAreUpgraded()
    {
        // The host only speaks TLS, so the image only arrives if it was upgraded.
        ImageHost host;
        load(u"<img id='logo' src='%1'>"_s.arg(host.url(u"http"_s, u"pixel.png"_s)), true);
        QTRY_COMPARE(evaluate(u"document.getElementById('logo').naturalWidth"_s).toInt(), 1);
        QCOMPARE(host.files(), QStringList{u"pixel.png"_s});
    }

    void spotsRemoteImages_data()
    {
        QTest::addColumn<QString>("html");
        QTest::addColumn<bool>("remote");
        QTest::newRow("text") << u"<p>See https://example.com/a.png</p>"_s << false;
        QTest::newRow("inline") << u"<img src=\"cid:logo@example.com\">"_s << false;
        QTest::newRow("data") << u"<img src='data:image/png;base64,AAAA'>"_s << false;
        QTest::newRow("img") << u"<IMG SRC=\"https://img.example.com/a.png\">"_s << true;
        QTest::newRow("insecure") << u"<img src=http://img.example.com/a.png>"_s << true;
        QTest::newRow("protocol relative") << u"<img src='//img.example.com/a.png'>"_s << true;
        QTest::newRow("srcset") << u"<img srcset=\"https://img.example.com/a.png 2x\">"_s << true;
        QTest::newRow("table background") << u"<td background=\"https://img.example.com/bg.png\">"_s << true;
        QTest::newRow("css") << u"<div style=\"background: url( 'https://img.example.com/bg.png' )\">"_s << true;
    }

    void spotsRemoteImages()
    {
        QFETCH(QString, html);
        QFETCH(bool, remote);
        QCOMPARE(Ui::hasRemoteImages(html), remote);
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

    void quotedHistoryUnfoldsOnClick()
    {
        load(
            u"<div>Noon works.</div><div class=\"gmail_quote\"><div id=\"attribution\">On Mon, Bob wrote:</div>"
            "<blockquote><div style='height: 600px'>Lunch?</div></blockquote></div>"_s);
        QCOMPARE(evaluate(u"document.getElementById('attribution').offsetParent === null"_s).toBool(), true);
        QTRY_VERIFY(m_view->height() > 0 && m_view->height() < 200);
        click(u"kstream-quote-toggle"_s);
        QTRY_COMPARE(evaluate(u"document.getElementById('attribution').offsetParent === null"_s).toBool(), false);
        QTRY_VERIFY(m_view->height() > 600);
    }

    void forwardsShowWhatWasForwarded()
    {
        load(u"<div>FYI</div><div class=\"gmail_quote\">---------- Forwarded message ---------<div id=\"forwarded\">From: Bob</div></div>"_s);
        QCOMPARE(evaluate(u"document.getElementById('kstream-quote') === null"_s).toBool(), true);
        QCOMPARE(evaluate(u"document.getElementById('forwarded').offsetParent === null"_s).toBool(), false);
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
    // The image host's certificate is self-signed, and it needs a real host
    // name: Chromium did not upgrade a request to 127.0.0.1. Chromium does
    // not cache responses whose certificate it ignored, so caching across
    // messages cannot be tested here.
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS",
            QByteArray(qgetenv("QTWEBENGINE_CHROMIUM_FLAGS") + " --ignore-certificate-errors --host-resolver-rules=\"MAP img.example 127.0.0.1\""));
    QApplication app(argc, argv);
    MailViewTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "mailviewtest.moc"
