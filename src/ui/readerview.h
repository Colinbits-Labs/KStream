// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/thread.h"

#include <QHash>
#include <QWidget>

class QLabel;
class QStackedLayout;
class QVBoxLayout;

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
    explicit ReaderView(QWidget *parent = nullptr);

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

    /// Shows web images in the open messages the user now allows them for,
    /// after trusting a sender or allowing every message.
    void loadRemoteImages();

    [[nodiscard]] QString threadId() const;
    [[nodiscard]] QString subject() const;

Q_SIGNALS:
    /// An expanded message has no body yet; answer with showBody() or showBodyError().
    void bodyNeeded(const QString &messageId);

private:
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
