// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "readerview.h"

#include "gmail/client.h"
#include "mail/labels.h"
#include "mail/quote.h"
#include "mailview.h"
#include "remoteimages.h"

#include <KFormat>
#include <KIO/JobUiDelegateFactory>
#include <KIO/OpenUrlJob>
#include <KIO/StoredTransferJob>
#include <KJobWidgets>
#include <KLocalizedString>
#include <KMessageWidget>
#include <KTextToHTML>

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QPointer>
#include <QProgressBar>
#include <QScrollArea>
#include <QStackedLayout>
#include <QStandardPaths>
#include <QStyle>
#include <QTemporaryDir>
#include <QToolButton>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{
namespace
{

QLabel *mutedLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setForegroundRole(QPalette::PlaceholderText);
    return label;
}

QString recipients(const Mail::Message &message)
{
    QStringList names;
    for (const auto &contact : message.to) {
        names.append(contact.displayName());
    }
    return i18nc("@info message recipients", "to %1", names.join(u", "_s));
}

QString attachmentKey(const QString &messageId, const QString &attachmentId)
{
    return messageId + u'/' + attachmentId;
}

ReaderView::AttachmentHandlers kioHandlers()
{
    return {
        .saveLocation =
            [](QWidget *parent, const QString &name) {
                const QString downloads = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
                return QFileDialog::getSaveFileUrl(parent, i18nc("@title:window", "Save Attachment"), QUrl::fromLocalFile(QDir(downloads).filePath(name)));
            },
        // OpenUrlJob never runs executables unless told to, so an attached
        // program or script opens as a file or not at all.
        .open =
            [](QWidget *parent, const QUrl &file, const QString &mimeType) {
                auto *job = new KIO::OpenUrlJob(file, mimeType);
                job->setUiDelegate(KIO::createDefaultJobUiDelegate(KJobUiDelegate::AutoHandlingEnabled, parent));
                job->start();
            },
    };
}

/// One message in the conversation; clicking the header toggles the body.
/// Its object name is the message id, so a downloaded body can find it.
class MessageCard : public QFrame
{
    Q_OBJECT

public:
    MessageCard(const Mail::Message &message, QWidget *parent)
        : QFrame(parent)
        , m_sender(message.from.address)
    {
        setObjectName(message.id);
        setFrameShape(QFrame::StyledPanel);
        setBackgroundRole(QPalette::Base);
        setAutoFillBackground(true);

        const int gap = fontMetrics().height() / 2;
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(gap * 2, gap * 3 / 2, gap * 2, gap * 3 / 2);
        layout->setSpacing(gap / 2);

        auto *header = new QHBoxLayout;
        auto *from = new QLabel(message.from.displayName(), this);
        QFont bold = from->font();
        bold.setWeight(QFont::DemiBold);
        from->setFont(bold);
        header->addWidget(from);
        if (!message.from.name.isEmpty()) {
            header->addWidget(mutedLabel(message.from.address, this));
        }
        header->addStretch();
        header->addWidget(mutedLabel(QLocale().toString(message.date, QLocale::ShortFormat), this));
        layout->addLayout(header);

        m_snippet = mutedLabel(message.snippet, this);
        m_snippet->setTextFormat(Qt::PlainText);
        layout->addWidget(m_snippet);

        m_details = new QWidget(this);
        auto *details = new QVBoxLayout(m_details);
        details->setContentsMargins(0, 0, 0, 0);
        details->setSpacing(gap);
        details->addWidget(mutedLabel(recipients(message), m_details));
        m_attachments = new QWidget(m_details);
        auto *attachments = new QVBoxLayout(m_attachments);
        attachments->setContentsMargins(0, 0, 0, 0);
        attachments->setSpacing(gap / 2);
        m_attachments->hide();
        details->addWidget(m_attachments);
        m_download = new QWidget(m_details);
        auto *download = new QHBoxLayout(m_download);
        download->setContentsMargins(0, 0, 0, 0);
        m_progress = new QProgressBar(m_download);
        download->addWidget(m_progress);
        auto *cancel = new QToolButton(m_download);
        cancel->setIcon(QIcon::fromTheme(u"dialog-cancel"_s));
        cancel->setToolTip(i18nc("@info:tooltip", "Stop downloading"));
        connect(cancel, &QToolButton::clicked, this, [this] {
            m_transfer->cancel();
            finishDownload();
        });
        download->addWidget(cancel);
        m_download->hide();
        details->addWidget(m_download);
        m_attachmentError = new KMessageWidget(m_details);
        m_attachmentError->setMessageType(KMessageWidget::Error);
        m_attachmentError->setWordWrap(true);
        m_attachmentError->hide();
        details->addWidget(m_attachmentError);
        m_error = new KMessageWidget(m_details);
        m_error->setMessageType(KMessageWidget::Error);
        m_error->setCloseButtonVisible(false);
        m_error->setWordWrap(true);
        auto *retry = new QAction(QIcon::fromTheme(u"view-refresh"_s), i18nc("@action:button", "Retry"), m_error);
        connect(retry, &QAction::triggered, this, &MessageCard::requestBody);
        m_error->addAction(retry);
        m_error->hide();
        details->addWidget(m_error);
        m_imagesBlocked = new KMessageWidget(i18nc("@info", "Images from the web are hidden in this message to protect your privacy."), m_details);
        m_imagesBlocked->setMessageType(KMessageWidget::Information);
        m_imagesBlocked->setCloseButtonVisible(false);
        m_imagesBlocked->setWordWrap(true);
        auto *loadImages = new QAction(QIcon::fromTheme(u"view-preview"_s), i18nc("@action:button", "Load Images"), m_imagesBlocked);
        connect(loadImages, &QAction::triggered, this, &MessageCard::loadRemoteImages);
        m_imagesBlocked->addAction(loadImages);
        auto *trust = new QAction(i18nc("@action:button %1 is an email address", "Always Load from %1", m_sender), m_imagesBlocked);
        connect(trust, &QAction::triggered, this, [this] {
            RemoteImages::trustSender(m_sender);
            Q_EMIT senderTrusted(m_sender);
        });
        m_imagesBlocked->addAction(trust);
        m_imagesBlocked->hide();
        details->addWidget(m_imagesBlocked);
        m_body = textLabel(m_details);
        details->addWidget(m_body);
        m_quoteToggle = new QToolButton(m_details);
        m_quoteToggle->setText(u"•••"_s);
        m_quoteToggle->setToolTip(i18nc("@info:tooltip", "Show or hide the quoted text"));
        m_quoteToggle->setAccessibleName(i18nc("@action:button", "Quoted text"));
        m_quoteToggle->setCheckable(true);
        m_quoteToggle->setAutoRaise(true);
        m_quoteToggle->hide();
        details->addWidget(m_quoteToggle, 0, Qt::AlignLeft);
        m_quote = textLabel(m_details);
        m_quote->setForegroundRole(QPalette::PlaceholderText);
        m_quote->hide();
        details->addWidget(m_quote);
        connect(m_quoteToggle, &QToolButton::toggled, m_quote, &QWidget::setVisible);
        layout->addWidget(m_details);

        if (message.body) {
            showBody(*message.body);
        }
    }

    void setExpanded(bool expanded)
    {
        m_expanded = expanded;
        m_details->setVisible(expanded);
        m_snippet->setVisible(!expanded);
        setCursor(expanded ? Qt::ArrowCursor : Qt::PointingHandCursor);
        if (expanded && m_state == Body::Missing) {
            requestBody();
        }
    }

    void showBody(const Mail::Body &body)
    {
        m_state = Body::Shown;
        m_error->hide();
        showAttachments(body.attachments);
        hideQuote();
        if (body.html.isEmpty()) {
            const Mail::QuoteSplit split = Mail::splitQuote(body.text);
            m_body->setText(toHtml(split.text));
            m_body->setForegroundRole(QPalette::Text);
            m_body->show();
            if (!split.quote.isEmpty()) {
                m_quote->setText(toHtml(split.quote));
                m_quoteToggle->show();
            }
            return;
        }
        // Created on demand: each view brings up a Chromium renderer. The
        // loading line stays until the view has its height, so nothing jumps.
        if (!m_html) {
            m_html = new MailView(m_details);
            connect(m_html, &MailView::rendered, m_body, &QWidget::hide);
            m_details->layout()->addWidget(m_html);
        }
        m_htmlBody = body.html;
        m_imagesAllowed = m_imagesAllowed || RemoteImages::allowedFrom(m_sender);
        m_imagesBlocked->setVisible(!m_imagesAllowed && hasRemoteImages(body.html));
        m_html->setMessage(objectName(), body.html, m_imagesAllowed);
    }

    [[nodiscard]] QString senderAddress() const
    {
        return m_sender;
    }

    /// Shows the web images this message asks for, if it has any.
    void loadRemoteImages()
    {
        if (m_imagesAllowed) {
            return;
        }
        m_imagesAllowed = true;
        if (!m_html || !hasRemoteImages(m_htmlBody)) {
            return;
        }
        m_imagesBlocked->animatedHide();
        m_html->setMessage(objectName(), m_htmlBody, true);
    }

    /// Shows download progress until finishDownload(); the returned
    /// Transfer stops the download when cancelled.
    Gmail::Transfer *startDownload()
    {
        m_attachmentError->hide();
        m_attachments->setEnabled(false);
        m_progress->setRange(0, 0);
        m_download->show();
        m_transfer = new Gmail::Transfer(this);
        connect(m_transfer, &Gmail::Transfer::progress, m_progress, [this](qint64 received, qint64 total) {
            if (total > 0) {
                m_progress->setRange(0, 100);
                m_progress->setValue(static_cast<int>(received * 100 / total));
            }
        });
        return m_transfer;
    }

    void finishDownload()
    {
        m_download->hide();
        m_attachments->setEnabled(true);
        if (m_transfer) {
            m_transfer->deleteLater();
        }
    }

    void showAttachmentError(const QString &error)
    {
        finishDownload();
        m_attachmentError->setText(i18nc("@info", "Could not download the attachment: %1", error));
        m_attachmentError->animatedShow();
    }

    void showError(const QString &error)
    {
        m_state = Body::Failed;
        m_body->hide();
        hideQuote();
        m_error->setText(i18nc("@info", "Could not download this message: %1", error));
        m_error->animatedShow();
    }

Q_SIGNALS:
    void bodyNeeded(const QString &messageId);
    void senderTrusted(const QString &address);
    void openRequested(const QString &messageId, const KStream::Mail::Attachment &attachment);
    void saveRequested(const QString &messageId, const KStream::Mail::Attachment &attachment);

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        // Only the header toggles, so selecting body text does not collapse the card.
        if (!m_expanded || event->position().y() < m_details->geometry().top()) {
            setExpanded(!m_expanded);
        }
        QFrame::mouseReleaseEvent(event);
    }

private:
    enum class Body {
        Missing,
        Loading,
        Shown,
        Failed,
    };

    void showAttachments(const QList<Mail::Attachment> &list)
    {
        qDeleteAll(m_attachments->findChildren<QToolButton *>(Qt::FindDirectChildrenOnly));
        const QMimeDatabase mimeTypes;
        for (const auto &attachment : list) {
            const QMimeType type = mimeTypes.mimeTypeForName(attachment.mimeType);
            auto *button = new QToolButton(m_attachments);
            button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            button->setIcon(QIcon::fromTheme(type.iconName(), QIcon::fromTheme(type.genericIconName(), QIcon::fromTheme(u"unknown"_s))));
            const QString name = attachment.name.isEmpty() ? i18nc("@item an attachment without a file name", "Unnamed attachment") : attachment.name;
            // Long names are shortened in the middle, which keeps the
            // extension, so the button never widens the conversation.
            const QString shortName = button->fontMetrics().elidedText(name, Qt::ElideMiddle, button->fontMetrics().averageCharWidth() * 40);
            button->setText(i18nc("@action:button attachment name and size", "%1 (%2)", shortName, KFormat().formatByteSize(attachment.size)));
            button->setToolTip(name);
            button->setPopupMode(QToolButton::MenuButtonPopup);
            const auto open = [this, attachment] {
                Q_EMIT openRequested(objectName(), attachment);
            };
            connect(button, &QToolButton::clicked, this, open);
            auto *menu = new QMenu(button);
            menu->addAction(QIcon::fromTheme(u"document-open"_s), i18nc("@action:inmenu", "Open"), this, open);
            menu->addAction(QIcon::fromTheme(u"document-save-as"_s), i18nc("@action:inmenu", "Save As…"), this, [this, attachment] {
                Q_EMIT saveRequested(objectName(), attachment);
            });
            button->setMenu(menu);
            m_attachments->layout()->addWidget(button);
            m_attachments->layout()->setAlignment(button, Qt::AlignLeft);
        }
        m_attachments->setVisible(!list.isEmpty());
    }

    /// A selectable label for plain-text mail, whose links open outside.
    QLabel *textLabel(QWidget *parent)
    {
        auto *label = new QLabel(parent);
        label->setTextFormat(Qt::RichText);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextBrowserInteraction | Qt::TextSelectableByKeyboard);
        connect(label, &QLabel::linkActivated, this, [](const QString &link) {
            openExternally(QUrl(link));
        });
        return label;
    }

    [[nodiscard]] static QString toHtml(const QString &text)
    {
        return KTextToHTML::convertToHtml(text, KTextToHTML::PreserveSpaces);
    }

    void hideQuote()
    {
        m_quoteToggle->setChecked(false);
        m_quoteToggle->hide();
        m_quote->clear();
    }

    void requestBody()
    {
        m_state = Body::Loading;
        m_error->hide();
        hideQuote();
        m_body->setText(i18nc("@info:status", "Loading message…"));
        m_body->setForegroundRole(QPalette::PlaceholderText);
        m_body->show();
        Q_EMIT bodyNeeded(objectName());
    }

    QLabel *m_snippet;
    QWidget *m_details;
    KMessageWidget *m_error;
    QString m_sender;
    QWidget *m_attachments;
    QWidget *m_download;
    QProgressBar *m_progress;
    QPointer<Gmail::Transfer> m_transfer;
    KMessageWidget *m_attachmentError;
    KMessageWidget *m_imagesBlocked;
    QLabel *m_body;
    /// Folds away the quoted history a plain-text reply ends with.
    QToolButton *m_quoteToggle;
    QLabel *m_quote;
    MailView *m_html = nullptr;
    QString m_htmlBody;
    bool m_imagesAllowed = false;
    bool m_expanded = false;
    Body m_state = Body::Missing;
};

MessageCard *cardFor(const QWidget *conversation, const QString &messageId)
{
    return conversation->findChild<MessageCard *>(messageId, Qt::FindDirectChildrenOnly);
}
}

ReaderView::ReaderView(QWidget *parent)
    : QWidget(parent)
    , m_handlers(kioHandlers())
    , m_stack(new QStackedLayout(this))
    , m_placeholder(new QWidget(this))
    , m_conversation(new QWidget)
    , m_subject(new QLabel(m_conversation))
    , m_labels(mutedLabel({}, m_conversation))
    , m_messages(new QVBoxLayout)
{
    setBackgroundRole(QPalette::Base);
    setAutoFillBackground(true);

    // QtWebEngine draws through the GPU, and Qt rebuilds a window's native
    // surface the first time such a view joins it: on Wayland the window
    // closes and reopens. Loading a hidden view now, before the window is
    // shown, has it created with that surface from the start, and starts
    // Chromium before the first message needs it.
    auto *warmUp = new MailView(this);
    warmUp->hide();
    warmUp->setMessage({}, {});

    auto *placeholderLayout = new QVBoxLayout(m_placeholder);
    placeholderLayout->addStretch();
    auto *icon = new QLabel(m_placeholder);
    const int iconSize = style()->pixelMetric(QStyle::PM_LargeIconSize) * 2;
    icon->setPixmap(QIcon::fromTheme(u"mail-message"_s).pixmap(iconSize, QIcon::Disabled));
    icon->setAlignment(Qt::AlignCenter);
    placeholderLayout->addWidget(icon);
    auto *placeholderText = mutedLabel(i18nc("@info:placeholder", "No conversation selected"), m_placeholder);
    QFont large = placeholderText->font();
    large.setPointSizeF(large.pointSizeF() * 1.3);
    placeholderText->setFont(large);
    placeholderText->setAlignment(Qt::AlignCenter);
    placeholderLayout->addWidget(placeholderText);
    placeholderLayout->addStretch();
    m_stack->addWidget(m_placeholder);

    auto *scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(m_conversation);
    m_conversation->setBackgroundRole(QPalette::Base);

    const int gap = fontMetrics().height();
    auto *layout = new QVBoxLayout(m_conversation);
    layout->setContentsMargins(gap * 3 / 2, gap * 3 / 2, gap * 3 / 2, gap * 3 / 2);
    layout->setSpacing(gap / 2);
    QFont title = m_subject->font();
    title.setPointSizeF(title.pointSizeF() * 1.5);
    title.setWeight(QFont::DemiBold);
    m_subject->setFont(title);
    m_subject->setWordWrap(true);
    m_subject->setTextFormat(Qt::PlainText);
    m_subject->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_subject);
    layout->addWidget(m_labels);
    layout->addSpacing(gap / 2);
    m_messages->setSpacing(gap / 2);
    layout->addLayout(m_messages);
    layout->addStretch();
    m_stack->addWidget(scroll);
}

void ReaderView::setLabelNames(QHash<QString, QString> labelNames)
{
    m_labelNames = std::move(labelNames);
}

ReaderView::~ReaderView() = default;

void ReaderView::setThread(const Mail::Thread &thread)
{
    forgetAttachments();
    m_threadId = thread.id;
    m_subject->setText(thread.subject.isEmpty() ? i18nc("@info thread without a subject", "(no subject)") : thread.subject);
    updateLabels(thread);

    qDeleteAll(m_conversation->findChildren<MessageCard *>(Qt::FindDirectChildrenOnly));
    for (qsizetype i = 0; i < thread.messages.size(); ++i) {
        const auto &message = thread.messages.at(i);
        auto *card = new MessageCard(message, m_conversation);
        connect(card, &MessageCard::bodyNeeded, this, &ReaderView::bodyNeeded);
        connect(card, &MessageCard::senderTrusted, this, &ReaderView::loadRemoteImages);
        connect(card, &MessageCard::openRequested, this, [this](const QString &messageId, const Mail::Attachment &attachment) {
            fetchAttachment(messageId, attachment, {});
        });
        connect(card, &MessageCard::saveRequested, this, [this](const QString &messageId, const Mail::Attachment &attachment) {
            const QUrl saveTo = m_handlers.saveLocation(this, attachment.name);
            if (!saveTo.isEmpty()) {
                fetchAttachment(messageId, attachment, saveTo);
            }
        });
        m_messages->addWidget(card);
        card->setExpanded(message.hasLabel(Mail::Labels::Unread) || i == thread.messages.size() - 1);
    }
    m_stack->setCurrentIndex(1);
}

void ReaderView::loadRemoteImages()
{
    const auto cards = m_conversation->findChildren<MessageCard *>(Qt::FindDirectChildrenOnly);
    for (MessageCard *card : cards) {
        if (RemoteImages::allowedFrom(card->senderAddress())) {
            card->loadRemoteImages();
        }
    }
}

void ReaderView::updateLabels(const Mail::Thread &thread)
{
    QStringList labels;
    for (const auto &[id, name] : m_labelNames.asKeyValueRange()) {
        if (thread.hasLabel(id)) {
            labels.append(name);
        }
    }
    labels.sort(Qt::CaseInsensitive);
    m_labels->setText(labels.join(u"  ·  "_s));
    m_labels->setVisible(!labels.isEmpty());
}

void ReaderView::clear()
{
    forgetAttachments();
    m_threadId.clear();
    m_stack->setCurrentIndex(0);
}

void ReaderView::showBody(const QString &messageId, const Mail::Body &body)
{
    if (auto *card = cardFor(m_conversation, messageId)) {
        card->showBody(body);
    }
}

void ReaderView::showBodyError(const QString &messageId, const QString &error)
{
    if (auto *card = cardFor(m_conversation, messageId)) {
        card->showError(error);
    }
}

void ReaderView::setAttachmentHandlers(AttachmentHandlers handlers)
{
    m_handlers = std::move(handlers);
}

void ReaderView::fetchAttachment(const QString &messageId, const Mail::Attachment &attachment, const QUrl &saveTo)
{
    const QString key = attachmentKey(messageId, attachment.id);
    const PendingAttachment pending{.messageId = messageId, .attachment = attachment, .saveTo = saveTo};
    if (const auto data = m_downloadedAttachments.constFind(key); data != m_downloadedAttachments.constEnd()) {
        deliver(pending, *data);
        return;
    }
    auto *card = cardFor(m_conversation, messageId);
    m_pendingAttachments.insert(key, pending);
    Q_EMIT attachmentNeeded(messageId, attachment.id, card->startDownload());
}

void ReaderView::showAttachment(const QString &messageId, const QString &attachmentId, const QByteArray &data)
{
    auto *card = cardFor(m_conversation, messageId);
    const QString key = attachmentKey(messageId, attachmentId);
    if (!card || !m_pendingAttachments.contains(key)) {
        return;
    }
    card->finishDownload();
    m_downloadedAttachments.insert(key, data);
    deliver(m_pendingAttachments.take(key), data);
}

void ReaderView::showAttachmentError(const QString &messageId, const QString &attachmentId, const QString &error)
{
    auto *card = cardFor(m_conversation, messageId);
    if (!card || !m_pendingAttachments.remove(attachmentKey(messageId, attachmentId))) {
        return;
    }
    card->showAttachmentError(error);
}

void ReaderView::deliver(const PendingAttachment &pending, const QByteArray &data)
{
    if (!pending.saveTo.isEmpty()) {
        // KIO, so the user can save to any place the file dialog offers,
        // remote folders included. The dialog already asked about overwriting.
        auto *job = KIO::storedPut(data, pending.saveTo, -1, KIO::Overwrite);
        KJobWidgets::setWindow(job, window());
        return;
    }
    if (!m_openedFiles) {
        // The runtime directory is private to the user and cleared at logout.
        m_openedFiles = std::make_unique<QTemporaryDir>(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + u"/kstream-XXXXXX"_s);
    }
    // A folder per file, so attachments with the same name do not collide.
    const QDir folder(m_openedFiles->filePath(QString::number(++m_openedCount)));
    folder.mkpath(u"."_s);
    // The name comes from the sender; only its last component is a file name.
    QString name = QFileInfo(pending.attachment.name).fileName();
    if (name.isEmpty() || name == ".."_L1) {
        name = i18nc("@info file name for an attachment without one", "attachment");
    }
    QFile file(folder.filePath(name));
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size()) {
        if (auto *card = cardFor(m_conversation, pending.messageId)) {
            card->showAttachmentError(file.errorString());
        }
        return;
    }
    file.close();
    // Read-only, so nobody edits the copy thinking it saves back to the mail.
    file.setPermissions(QFileDevice::ReadOwner);
    m_handlers.open(this, QUrl::fromLocalFile(file.fileName()), pending.attachment.mimeType);
}

void ReaderView::forgetAttachments()
{
    m_pendingAttachments.clear();
    m_downloadedAttachments.clear();
}

QString ReaderView::threadId() const
{
    return m_threadId;
}

QString ReaderView::subject() const
{
    return m_threadId.isEmpty() ? QString() : m_subject->text();
}

}

#include "readerview.moc"
