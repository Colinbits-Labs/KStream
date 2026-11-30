// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/client.h"

#include <QObject>

namespace KStream::Ui
{

class ThreadListModel;

/// What one new-mail notification says.
struct NewMailSummary {
    QString title;
    QString text;
    /// The thread Open shows; empty when the messages span several threads.
    QString threadId;
};

/// The arrived messages worth a notification: unread mail in the Primary
/// Inbox, as Gmail's own apps notify by default, that the user did not send.
[[nodiscard]] QList<Gmail::HistoryMessage> notifiable(const QList<Gmail::HistoryMessage> &arrived);

/// One notification for @p messages, which must not be empty, named from
/// their threads in @p threads.
[[nodiscard]] NewMailSummary summarize(const QList<Gmail::HistoryMessage> &messages, const ThreadListModel &threads);

/// Raises the "newMail" event from kstream.notifyrc, so it can be configured
/// in System Settings. Several messages at once make a single notification.
class NewMailNotifier : public QObject
{
    Q_OBJECT

public:
    explicit NewMailNotifier(const ThreadListModel *threads, QObject *parent = nullptr);

    /// Notifies about the notifiable() messages in @p arrived, if any.
    void notify(const QList<Gmail::HistoryMessage> &arrived);

Q_SIGNALS:
    /// The user chose Open. @p threadId is empty for several threads;
    /// @p activationToken lets the window raise itself on Wayland.
    void openRequested(const QString &threadId, const QString &activationToken);

private:
    const ThreadListModel *m_threads;
};

}
