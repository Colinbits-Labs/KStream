// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/thread.h"

#include <QHash>
#include <QUrl>
#include <QWidget>

#include <functional>
#include <memory>

class QLabel;
class QStackedLayout;
class QTemporaryDir;
class QVBoxLayout;

namespace KStream::Gmail
{
class Transfer;
}

namespace KStream::Ui
{

/// The conversation pane: subject, labels, then one card per message. Read
/// messages start collapsed to a one-line snippet, as in Mimestream.
///
/// A message without a body asks for it with bodyNeeded() the first time it
/// is expanded. HTML bodies render in a sandboxed MailView; plain-text-only
/// mail shows as text.
class ReaderView : public QWidget
{
    Q_OBJECT

public:
    /// What happens to an attachment once downloaded. Tests replace these so
    /// nothing opens a dialog or launches an application.
    struct AttachmentHandlers {
        /// Asks where to save the attachment named @p name; an empty URL
        /// means the user changed their mind.
        std::function<QUrl(QWidget *parent, const QString &name)> saveLocation;
        /// Opens a local copy of an attachment in the user's application for
        /// @p mimeType.
        std::function<void(QWidget *parent, const QUrl &file, const QString &mimeType)> open;
    };

    explicit ReaderView(QWidget *parent = nullptr);
    ~ReaderView() override;

    void setAttachmentHandlers(AttachmentHandlers handlers);

    /// Display names for the labels worth showing above a conversation.
    void setLabelNames(QHash<QString, QString> labelNames);

    void setThread(const Mail::Thread &thread);
    /// Refreshes the label line without rebuilding (and re-collapsing) the messages.
    void updateLabels(const Mail::Thread &thread);
    void clear();

    /// Shows a downloaded body; ignored once its conversation is closed.
    void showBody(const QString &messageId, const Mail::Body &body);
    /// Shows why a body could not be downloaded, with a way to retry.
    void showBodyError(const QString &messageId, const QString &error);
    /// Opens or saves a downloaded attachment, as the user asked.
    void showAttachment(const QString &messageId, const QString &attachmentId, const QByteArray &data);
    /// Shows why an attachment could not be downloaded.
    void showAttachmentError(const QString &messageId, const QString &attachmentId, const QString &error);

    /// Shows web images in the open messages the user now allows them for,
    /// after trusting a sender or allowing every message.
    void loadRemoteImages();

    [[nodiscard]] QString threadId() const;
    [[nodiscard]] QString subject() const;

Q_SIGNALS:
    /// An expanded message has no body yet; answer with showBody() or showBodyError().
    void bodyNeeded(const QString &messageId);
    /// The user opened or saved an attachment that is not downloaded yet;
    /// answer with showAttachment() or showAttachmentError(). @p transfer
    /// follows the download, and is cancelled or destroyed if the user stops it.
    void attachmentNeeded(const QString &messageId, const QString &attachmentId, KStream::Gmail::Transfer *transfer);

private:
    /// An attachment being downloaded, and where to save it; an empty URL
    /// means open it.
    struct PendingAttachment {
        QString messageId;
        Mail::Attachment attachment;
        QUrl saveTo;
    };

    void fetchAttachment(const QString &messageId, const Mail::Attachment &attachment, const QUrl &saveTo);
    void deliver(const PendingAttachment &pending, const QByteArray &data);
    void forgetAttachments();

    AttachmentHandlers m_handlers;
    /// Local copies of opened attachments, which other applications read;
    /// removed when the reader goes away.
    std::unique_ptr<QTemporaryDir> m_openedFiles;
    int m_openedCount = 0;
    /// Keyed by message id and attachment id, for the open conversation only.
    QHash<QString, PendingAttachment> m_pendingAttachments;
    QHash<QString, QByteArray> m_downloadedAttachments;
    QHash<QString, QString> m_labelNames;
    QString m_threadId;
    QStackedLayout *m_stack;
    QWidget *m_placeholder;
    QWidget *m_conversation;
    QLabel *m_subject;
    QLabel *m_labels;
    QVBoxLayout *m_messages;
};

}
