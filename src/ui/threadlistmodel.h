// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/mailboxquery.h"
#include "mail/thread.h"

#include <QAbstractListModel>
#include <QSortFilterProxyModel>

namespace KStream::Ui
{

/// Every known thread, newest first. Views see a ThreadFilterModel on top.
class ThreadListModel : public QAbstractListModel
{
    Q_OBJECT

public:
    enum Role {
        ThreadIdRole = Qt::UserRole + 1,
        SubjectRole,
        SendersRole,
        SnippetRole,
        DateRole,
        MessageCountRole,
        UnreadRole,
        StarredRole,
        AttachmentRole,
    };

    explicit ThreadListModel(QObject *parent = nullptr);

    void setThreads(QList<Mail::Thread> threads);

    [[nodiscard]] int rowCount(const QModelIndex &parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] const Mail::Thread &thread(int row) const;
    [[nodiscard]] QModelIndex indexOf(const QString &threadId) const;
    /// The thread with @p threadId, or nullptr. Invalidated by setThreads().
    [[nodiscard]] const Mail::Thread *find(const QString &threadId) const;

    /// Adds and removes labels on whole threads, like Gmail's threads.modify.
    void modifyLabels(const QStringList &threadIds, const QStringList &add, const QStringList &remove);

    [[nodiscard]] int unreadCount(const Mail::MailboxQuery &query) const;
    [[nodiscard]] int count(const Mail::MailboxQuery &query) const;

private:
    QList<Mail::Thread> m_threads;
};

/// The threads of one mailbox, narrowed further by the search field.
class ThreadFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit ThreadFilterModel(ThreadListModel *source, QObject *parent = nullptr);

    void setQuery(const Mail::MailboxQuery &query);
    void setSearchText(const QString &text);

    [[nodiscard]] QString threadId(const QModelIndex &proxyIndex) const;

protected:
    [[nodiscard]] bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    ThreadListModel *m_threads;
    Mail::MailboxQuery m_query;
    QString m_search;
};

}
