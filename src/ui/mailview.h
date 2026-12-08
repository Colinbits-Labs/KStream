// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QWebEngineView>

namespace KStream::Ui
{

/// Whether @p html loads images from the web, which stay blocked unless the
/// reader allows them.
[[nodiscard]] bool hasRemoteImages(const QString &html);

/// Whether @p html sets colours of its own, so it is shown as designed
/// rather than in the theme's colours.
[[nodiscard]] bool hasOwnColours(const QString &html);

/// Opens a link from a message in the user's browser or mail handler; any
/// scheme but http, https and mailto is ignored.
void openExternally(const QUrl &url);

/// One message's HTML in a locked-down QtWebEngine view.
///
/// Mail is served from the kstream-mail: scheme with a strict
/// Content-Security-Policy, scripts are off, every request for anything
/// outside that scheme is blocked, and clicked links open in the system
/// browser instead of navigating. A reply's quoted history starts folded
/// behind a toggle, which works without scripts. Remote images load only when asked for,
/// and only over https. The view is exactly as tall as the
/// message, so the conversation around it does the scrolling.
class MailView : public QWebEngineView
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(MailView)

public:
    /// Registers the kstream-mail: scheme with QtWebEngine, which only
    /// accepts schemes before the QApplication exists.
    static void registerScheme();

    explicit MailView(QWidget *parent = nullptr);
    ~MailView() override;

    void setMessage(const QString &messageId, const QString &html, bool remoteImages = false);

Q_SIGNALS:
    /// The message is laid out and the view has its height; until then the
    /// view is zero pixels tall.
    void rendered();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void childEvent(QChildEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void fitHeightToContent();

    /// Where the scheme handler serves this view's document; empty until set.
    QString m_path;
    /// Chromium's own background, for mail that brings its own colours.
    QColor m_webCanvas;
    /// The current message has loaded, so measuring it means something.
    bool m_loaded = false;
    bool m_rendered = false;
};

}
