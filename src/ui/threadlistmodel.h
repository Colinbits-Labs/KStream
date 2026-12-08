// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/mailboxquery.h"
#include "mail/thread.h"

#include <QAbstractListModel>
#include <QSortFilterProxyModel>

#include <optional>

namespace KStream::Ui
{

/// Every thread loaded so far, from any mailbox, in arrival order. Views see a
/// ThreadFilterModel on top, which narrows to one mailbox and sorts.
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

    /// Replaces every thread and forgets pending edits: the new threads are
    /// Gmail's state, which reverting an older edit must not overwrite.
    void setThreads(QList<Mail::Thread> threads);
    /// Replaces threads that are already loaded and appends the rest.
    void mergeThreads(const QList<Mail::Thread> &threads);
    [[nodiscard]] QSet<QString> threadIds() const;
    /// Each loaded thread's message ids, by thread id.
    [[nodiscard]] QHash<QString, QSet<QString>> messageIds() const;

    [[nodiscard]] int rowCount(const QModelIndex &parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex &index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] const Mail::Thread &thread(int row) const;
    [[nodiscard]] QModelIndex indexOf(const QString &threadId) const;
    /// The thread with @p threadId, or nullptr. Invalidated by setThreads(),
    /// mergeThreads(), removeMessages() and removeThreads().
    [[nodiscard]] const Mail::Thread *find(const QString &threadId) const;

    /// A change made by modifyLabels() that Gmail has yet to accept.
    struct LabelEdit {
        quint64 id = 0;
        /// The threads changed: those asked for that are loaded.
        QStringList threadIds;
        /// Every message of those threads.
        QStringList messageIds;
        /// The labels that actually flipped, message by message, the other
        /// way round: applied with modifyMessageLabels(), it reverses the edit.
        QList<Mail::LabelChange> undo;
    };

    /// Adds and removes labels on whole threads, like Gmail's threads.modify.
    /// The change is pending until confirmEdit() or revertEdit() settles it.
    LabelEdit modifyLabels(const QStringList &threadIds, const QStringList &add, const QStringList &remove);
    /// Adds and removes labels message by message, such as a LabelEdit's
    /// undo; pending like modifyLabels().
    LabelEdit modifyMessageLabels(const QList<Mail::LabelChange> &changes);
    /// Gmail made the change; nothing will need to undo it.
    void confirmEdit(quint64 id);
    /// Gmail refused the change: puts each label it touched back as it was
    /// before, unless a later edit set that label on that message since.
    void revertEdit(quint64 id);
    /// Whether an edit is waiting for Gmail.
    [[nodiscard]] bool hasPendingEdits() const;
    /// Adds and removes labels on single messages, as history.list reports
    /// them. Messages that are not loaded are skipped.
    void applyLabelChanges(const QList<Mail::LabelChange> &changes);
    /// Removes messages; a thread left without any is removed too.
    void removeMessages(const QSet<QString> &messageIds);
    void removeThreads(const QSet<QString> &threadIds);

    [[nodiscard]] int unreadCount(const Mail::MailboxQuery &query) const;
    [[nodiscard]] int count(const Mail::MailboxQuery &query) const;

private:
    /// What revertEdit() restores: per message, the labels the edit touched
    /// that it had (add) and lacked (remove) beforehand.
    struct PendingEdit {
        quint64 id = 0;
        QList<Mail::LabelChange> undo;
        bool confirmed = false;
    };

    /// Drops settled edits from the front; later ones may still need them.
    void dropSettledEdits();

    QList<Mail::Thread> m_threads;
    /// Edits not yet settled, or settled but younger than one that is not,
    /// oldest first.
    QList<PendingEdit> m_edits;
    quint64 m_nextEditId = 0;
};

/// The threads of one mailbox, newest first, narrowed further by the search
/// field; or the results of a Gmail search instead.
///
/// Views page through the mailbox with Qt's canFetchMore()/fetchMore(); the
/// model only relays the request as moreRequested(), so it does no network I/O.
class ThreadFilterModel : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit ThreadFilterModel(ThreadListModel *source, QObject *parent = nullptr);

    void setQuery(const Mail::MailboxQuery &query);
    [[nodiscard]] const Mail::MailboxQuery &query() const;
    /// Narrows the mailbox to threads whose subject, snippet or senders
    /// contain @p text, for the demo mailbox, which has no Gmail to search.
    void setSearchText(const QString &text);
    /// Shows only the threads with @p threadIds, whatever their mailbox: the
    /// results of a Gmail search, which only Gmail can evaluate. std::nullopt
    /// shows the mailbox again.
    void setSearchResults(std::optional<QSet<QString>> threadIds);
    /// Adds a further page of search results, which start empty if none are shown.
    void addSearchResults(const QStringList &threadIds);

    [[nodiscard]] QString threadId(const QModelIndex &proxyIndex) const;

    /// Whether the mailbox has more pages that are not being loaded already.
    void setCanFetchMore(bool canFetchMore);
    [[nodiscard]] bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;

Q_SIGNALS:
    /// The view reached the end of the loaded threads.
    void moreRequested();

protected:
    [[nodiscard]] bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    ThreadListModel *m_threads;
    Mail::MailboxQuery m_query;
    QString m_search;
    std::optional<QSet<QString>> m_results;
    bool m_canFetchMore = false;
};

}
