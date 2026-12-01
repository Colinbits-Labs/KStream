// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/mailboxquery.h"
#include "mail/thread.h"

#include <QTreeView>

#include <functional>

class QStandardItem;
class QStandardItemModel;

namespace KStream::Ui
{

class ThreadListModel;

/// Mailboxes, categories and user labels, with unread counts, in the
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

    /// Item data roles of the sidebar's model.
    enum Role {
        /// The mailbox's labels, a QStringList for MailboxQuery.
        QueryRole = Qt::UserRole + 1,
        /// The number shown next to the mailbox; 0 hides it.
        CountRole,
        /// Count all threads rather than unread ones, as Drafts does.
        ShowTotalRole,
        HeaderRole,
    };

    explicit Sidebar(ThreadListModel *threads, QWidget *parent = nullptr);

    /// Rebuilds the tree for @p account: fixed mailboxes, then @p labels.
    void setAccount(const QString &account, const QList<Mail::Label> &labels);

    void select(Mailbox mailbox);

    /// The label each mailbox's count comes from. All Mail has none.
    [[nodiscard]] QStringList countedLabelIds() const;
    /// Shows Gmail's counts instead of counting the loaded threads, which are
    /// only part of the mailbox. Cleared by setAccount().
    void setLabelCounts(const QHash<QString, Mail::LabelCounts> &counts);

Q_SIGNALS:
    void mailboxSelected(const KStream::Mail::MailboxQuery &query, const QString &title);

protected:
    void drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const override;

private:
    QStandardItem *addMailbox(QStandardItem *parent, const QString &title, const QString &icon, const QStringList &labels);
    /// Adds @p labels under @p header as a tree nested by their "/"-separated
    /// names, siblings in the order given.
    void addLabels(QStandardItem *header, const QList<Mail::Label> &labels);
    void refreshCounts();
    /// Calls @p visit for every mailbox item, skipping section headers.
    void forEachMailbox(const std::function<void(QStandardItem *)> &visit) const;

    QStandardItemModel *m_model;
    ThreadListModel *m_threads;
    QHash<Mailbox, QStandardItem *> m_mailboxes;
    QHash<QString, Mail::LabelCounts> m_labelCounts;
};

}
