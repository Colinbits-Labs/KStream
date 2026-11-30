// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/mailboxquery.h"
#include "mail/thread.h"

#include <QTreeView>

class QStandardItem;
class QStandardItemModel;

namespace KStream::Ui
{

class ThreadListModel;

/// Mailboxes, inbox categories and user labels, with unread counts, in the
/// style of Dolphin's Places panel.
class Sidebar : public QTreeView
{
    Q_OBJECT

public:
    /// Stable keys for the fixed mailboxes, used by the Go menu actions.
    enum class Mailbox {
        Inbox,
        Starred,
        Sent,
        Drafts,
        AllMail,
        Spam,
        Trash,
    };
    Q_ENUM(Mailbox)

    explicit Sidebar(ThreadListModel *threads, QWidget *parent = nullptr);

    /// Rebuilds the tree for @p account: fixed mailboxes, then @p labels.
    void setAccount(const QString &account, const QList<Mail::Label> &labels);

    void select(Mailbox mailbox);

Q_SIGNALS:
    void mailboxSelected(const KStream::Mail::MailboxQuery &query, const QString &title);

protected:
    void drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const override;

private:
    QStandardItem *addMailbox(QStandardItem *parent, const QString &title, const QString &icon, const QStringList &labels);
    void refreshCounts();

    QStandardItemModel *m_model;
    ThreadListModel *m_threads;
    QHash<Mailbox, QStandardItem *> m_mailboxes;
};

}
