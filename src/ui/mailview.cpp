// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mailview.h"

#include "mail/quote.h"

#include <KLocalizedString>

#include <QAbstractScrollArea>
#include <QBuffer>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QHash>
#include <QMenu>
#include <QRegularExpression>
#include <QTimer>
#include <QWebEngineContextMenuRequest>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>
#include <QWebEngineUrlSchemeHandler>

#include <cmath>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{
namespace
{

constexpr QByteArrayView Scheme = "kstream-mail";

/// Mail may style itself and embed data: images; everything else, including
/// any request leaving the machine, is refused. When the reader allows
/// remote images, https images are fetched too, and http ones are upgraded
/// to https rather than sent in the clear. Inline cid: images (#19) will be
/// served on our own scheme.
QByteArray contentSecurityPolicy(bool remoteImages)
{
    QByteArray policy = "default-src 'none'; style-src 'unsafe-inline'; font-src data:; form-action 'none'; base-uri 'none'; img-src kstream-mail: data:";
    if (remoteImages) {
        policy += " https:; upgrade-insecure-requests";
    }
    return policy;
}

struct Document {
    QByteArray html;
    bool remoteImages = false;
};

/// Serves each MailView's document from memory, by path.
class SchemeHandler : public QWebEngineUrlSchemeHandler
{
public:
    using QWebEngineUrlSchemeHandler::QWebEngineUrlSchemeHandler;

    QHash<QString, Document> documents;

    void requestStarted(QWebEngineUrlRequestJob *job) override
    {
        const auto document = documents.constFind(job->requestUrl().path());
        if (document == documents.constEnd()) {
            job->fail(QWebEngineUrlRequestJob::UrlNotFound);
            return;
        }
        // frame-ancestors only works as a header; in a <meta> Chromium ignores it.
        job->setAdditionalResponseHeaders({
            {"Content-Security-Policy", contentSecurityPolicy(document->remoteImages) + "; frame-ancestors 'none'"},
            {"Referrer-Policy", "no-referrer"},
        });
        auto *buffer = new QBuffer(job);
        buffer->setData(document->html);
        buffer->open(QIODevice::ReadOnly);
        job->reply("text/html", buffer);
    }
};

/// A second wall behind the policy: nothing outside our scheme is fetched,
/// whatever the HTML manages to ask for, except https images in a message
/// the reader allowed them for.
class RequestInterceptor : public QWebEngineUrlRequestInterceptor
{
public:
    RequestInterceptor(const SchemeHandler *documents, QObject *parent)
        : QWebEngineUrlRequestInterceptor(parent)
        , m_documents(documents)
    {
    }

    void interceptRequest(QWebEngineUrlRequestInfo &info) override
    {
        const QString scheme = info.requestUrl().scheme();
        if (scheme == QLatin1StringView(Scheme) || scheme == "data"_L1) {
            return;
        }
        const QUrl page = info.firstPartyUrl();
        const bool allowedImage = scheme == "https"_L1 && info.resourceType() == QWebEngineUrlRequestInfo::ResourceTypeImage
            && page.scheme() == QLatin1StringView(Scheme) && m_documents->documents.value(page.path()).remoteImages;
        info.block(!allowedImage);
    }

private:
    const SchemeHandler *m_documents;
};

struct Sandbox {
    QWebEngineProfile *profile;
    SchemeHandler *handler;
};

/// One off-the-record profile for every message: nothing reaches the disk,
/// and no message can see another's state.
Sandbox &sandbox()
{
    static Sandbox instance = [] {
        auto *profile = new QWebEngineProfile(QCoreApplication::instance());
        QWebEngineSettings *settings = profile->settings();
        settings->setAttribute(QWebEngineSettings::JavascriptEnabled, false);
        settings->setAttribute(QWebEngineSettings::LocalStorageEnabled, false);
        settings->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
        settings->setAttribute(QWebEngineSettings::PluginsEnabled, false);
        settings->setAttribute(QWebEngineSettings::PdfViewerEnabled, false);
        settings->setAttribute(QWebEngineSettings::WebGLEnabled, false);
        settings->setAttribute(QWebEngineSettings::ScreenCaptureEnabled, false);
        settings->setAttribute(QWebEngineSettings::AutoLoadIconsForPage, false);
        settings->setAttribute(QWebEngineSettings::TouchIconsEnabled, false);
        settings->setAttribute(QWebEngineSettings::NavigateOnDropEnabled, false);
        settings->setAttribute(QWebEngineSettings::ErrorPageEnabled, false);
        settings->setAttribute(QWebEngineSettings::ShowScrollBars, false);
        auto *handler = new SchemeHandler(profile);
        profile->setUrlRequestInterceptor(new RequestInterceptor(handler, profile));
        profile->installUrlSchemeHandler(Scheme.toByteArray(), handler);
        return Sandbox{.profile = profile, .handler = handler};
    }();
    return instance;
}


/// Stands in for the window a target=_blank or middle-clicked link asks for,
/// and hands its address to the browser instead.
class LinkCatcher : public QWebEnginePage
{
public:
    explicit LinkCatcher(QObject *parent)
        : QWebEnginePage(sandbox().profile, parent)
    {
    }

protected:
    bool acceptNavigationRequest(const QUrl &url, NavigationType, bool) override
    {
        openExternally(url);
        deleteLater();
        return false;
    }
};

class MailPage : public QWebEnginePage
{
public:
    explicit MailPage(QObject *parent)
        : QWebEnginePage(sandbox().profile, parent)
    {
    }

    /// The only address this page may show.
    QUrl document;

protected:
    bool acceptNavigationRequest(const QUrl &url, NavigationType type, bool isMainFrame) override
    {
        if (type == NavigationTypeLinkClicked) {
            openExternally(url);
            return false;
        }
        // Refuses meta refreshes, frames and anything else the mail starts.
        return isMainFrame && url == document;
    }

    QWebEnginePage *createWindow(WebWindowType) override
    {
        return new LinkCatcher(this);
    }

    void javaScriptConsoleMessage(JavaScriptConsoleMessageLevel, const QString &, int, const QString &) override
    {
        // Scripts are off, so the console only reports the policy refusing
        // remote content, which is intended and would flood the log.
    }
};

/// Folds a reply's quoted history behind a "•••" button, the way Gmail
/// does. Scripts are off, so a hidden checkbox keeps the state and CSS
/// hides everything after it, at its level, until it is ticked: only the
/// quote's opening tag has to be found, not the end of it.
QString foldQuote(const QString &html, const QPalette &palette, QString &css)
{
    const qsizetype start = Mail::quoteStart(html);
    if (start < 0) {
        return html;
    }
    css +=
        u"input.kstream-quote{position:absolute;opacity:0;pointer-events:none;}"
        "label.kstream-quote{display:inline-block;margin:.5em 0;padding:0 .6em;border-radius:.6em;cursor:pointer;user-select:none;"
        "background:%1;color:%2;}"
        "input.kstream-quote:not(:checked)~*:not(label.kstream-quote){display:none!important;}"_s.arg(palette.color(QPalette::Button).name(),
                                                                                                      palette.color(QPalette::ButtonText).name());
    const QString toggle =
        u"<input type=\"checkbox\" id=\"kstream-quote\" class=\"kstream-quote\"><label for=\"kstream-quote\" id=\"kstream-quote-toggle\" class=\"kstream-quote\" title=\"%1\">•••</label>"_s
            .arg(i18nc("@info:tooltip", "Show or hide the quoted text").toHtmlEscaped());
    return QString(html).insert(start, toggle);
}

/// The mail with our defaults in front: the mail's own <html> and <head>
/// merge into these, and its styles override them.
QByteArray document(const QString &html, bool followTheme, bool remoteImages, const QFont &font, const QPalette &palette)
{
    QString css = u"html{font-family:\"%1\";font-size:%2pt;}body{margin:0;}"_s.arg(font.family()).arg(font.pointSizeF());
    const QString folded = foldQuote(html, palette, css);
    if (followTheme) {
        css += u"html{color:%1;background:%2;}a{color:%3;}"_s.arg(palette.color(QPalette::Text).name(),
                                                                  palette.color(QPalette::Base).name(),
                                                                  palette.color(QPalette::Link).name());
    }
    const QString head =
        u"<!doctype html><meta charset=\"utf-8\"><meta http-equiv=\"Content-Security-Policy\" content=\"%1\"><meta name=\"referrer\" content=\"no-referrer\"><style>%2</style>"_s
            .arg(QString::fromLatin1(contentSecurityPolicy(remoteImages)), css);
    return (head + folded).toUtf8();
}

}

void openExternally(const QUrl &url)
{
    static const QStringList schemes{u"http"_s, u"https"_s, u"mailto"_s};
    if (schemes.contains(url.scheme())) {
        QDesktopServices::openUrl(url);
    }
}

bool hasRemoteImages(const QString &html)
{
    // Image attributes and CSS url() pointing at the web, including
    // protocol-relative //host addresses.
    static const QRegularExpression remote(uR"((?:src|srcset|background)\s*=\s*["']?\s*(?:https?:)?//|url\(\s*["']?\s*(?:https?:)?//)"_s,
                                           QRegularExpression::CaseInsensitiveOption);
    return remote.match(html).hasMatch();
}

bool hasOwnColours(const QString &html)
{
    // Covers style properties (color:, background-color:, background:) and
    // the old attributes (color=, bgcolor=, background=).
    static const QRegularExpression colours(uR"((?:bg)?color\s*[=:]|background(?:-image)?\s*[=:])"_s, QRegularExpression::CaseInsensitiveOption);
    return colours.match(html).hasMatch();
}

void MailView::registerScheme()
{
    QWebEngineUrlScheme scheme(Scheme.toByteArray());
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Path);
    // Local: web content elsewhere cannot load it. NoAccessAllowed: each
    // message gets an opaque origin of its own.
    scheme.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::LocalScheme | QWebEngineUrlScheme::NoAccessAllowed);
    QWebEngineUrlScheme::registerScheme(scheme);
}

MailView::MailView(QWidget *parent)
    : QWebEngineView(parent)
{
    setPage(new MailPage(this));
    m_webCanvas = page()->backgroundColor();
    // Until fitHeightToContent() runs: no blank strip, no jump in height,
    // and no frame in Chromium's default white on a dark theme.
    page()->setBackgroundColor(palette().color(QPalette::Base));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(0);
    connect(page(), &QWebEnginePage::loadFinished, this, [this] {
        m_loaded = true;
        fitHeightToContent();
    });
    connect(page(), &QWebEnginePage::contentsSizeChanged, this, &MailView::fitHeightToContent);
}

MailView::~MailView()
{
    sandbox().handler->documents.remove(m_path);
}

void MailView::setMessage(const QString &messageId, const QString &html, bool remoteImages)
{
    static quint64 serial = 0;
    sandbox().handler->documents.remove(m_path);
    // Unique per load, so a view never shows an older document from the cache.
    m_path = u"/%1/%2"_s.arg(++serial).arg(messageId);
    const bool followTheme = !hasOwnColours(html);
    sandbox().handler->documents.insert(m_path, {.html = document(html, followTheme, remoteImages, font(), palette()), .remoteImages = remoteImages});
    // Mail with colours of its own keeps the web's default canvas, which is
    // what its sender designed against.
    page()->setBackgroundColor(followTheme ? palette().color(QPalette::Base) : m_webCanvas);
    m_loaded = false;
    m_rendered = false;
    QUrl url;
    url.setScheme(QString::fromLatin1(Scheme));
    url.setPath(m_path);
    static_cast<MailPage *>(page())->document = url;
    load(url);
}

bool MailView::eventFilter(QObject *watched, QEvent *event)
{
    // The view never scrolls itself, so wheel events go to the conversation.
    // Chromium would otherwise swallow them while the pointer is over mail.
    if (event->type() == QEvent::Wheel) {
        for (QWidget *ancestor = parentWidget(); ancestor; ancestor = ancestor->parentWidget()) {
            if (auto *area = qobject_cast<QAbstractScrollArea *>(ancestor)) {
                QCoreApplication::sendEvent(area->viewport(), event);
                return true;
            }
        }
    }
    // Unfolding a quote is pure CSS, which Chromium does not report as a
    // change in contents size, so a click re-measures once it has laid out.
    if (event->type() == QEvent::MouseButtonRelease) {
        QTimer::singleShot(std::chrono::milliseconds(50), this, &MailView::fitHeightToContent);
    }
    return QWebEngineView::eventFilter(watched, event);
}

void MailView::childEvent(QChildEvent *event)
{
    // Chromium's input arrives through a child widget created on first load.
    if (event->added() && event->child()->isWidgetType()) {
        event->child()->installEventFilter(this);
    }
    QWebEngineView::childEvent(event);
}

void MailView::contextMenuEvent(QContextMenuEvent *event)
{
    // The default menu also offers navigation, saving and the developer tools.
    QMenu menu(this);
    if (lastContextMenuRequest()->linkUrl().isValid()) {
        menu.addAction(pageAction(QWebEnginePage::CopyLinkToClipboard));
    }
    menu.addAction(pageAction(QWebEnginePage::Copy));
    menu.addAction(pageAction(QWebEnginePage::SelectAll));
    menu.exec(event->globalPos());
}

void MailView::resizeEvent(QResizeEvent *event)
{
    QWebEngineView::resizeEvent(event);
    fitHeightToContent();
}

void MailView::fitHeightToContent()
{
    // Before then the page is still the previous document, or about:blank.
    if (!m_loaded) {
        return;
    }
    // The root element's own box, not contentsSize, which never drops below
    // the view's current height and so could only ever grow. Scripts are off
    // for the mail, but the application's isolated world still runs.
    page()->runJavaScript(u"Math.ceil(document.documentElement.getBoundingClientRect().height)"_s,
                          QWebEngineScript::ApplicationWorld,
                          [this](const QVariant &height) {
                              if (height.toInt() <= 0) {
                                  return;
                              }
                              setFixedHeight(height.toInt());
                              if (!m_rendered) {
                                  m_rendered = true;
                                  Q_EMIT rendered();
                              }
                          });
}

}
