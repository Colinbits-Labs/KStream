// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "threadlistmodel.h"

#include "mail/labels.h"

#include <algorithm>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{

namespace L = Mail::Labels;

ThreadListModel::ThreadListModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

void ThreadListModel::setThreads(QList<Mail::Thread> threads)
{
    beginResetModel();
    m_threads = std::move(threads);
    endResetModel();
}

void ThreadListModel::mergeThreads(const QList<Mail::Thread> &threads)
{
    QList<Mail::Thread> added;
    for (const Mail::Thread &thread : threads) {
        const QModelIndex idx = indexOf(thread.id);
        if (!idx.isValid()) {
            added.append(thread);
            continue;
        }
        m_threads[idx.row()] = thread;
        Q_EMIT dataChanged(idx, idx);
    }
    if (added.isEmpty()) {
        return;
    }
    const auto first = static_cast<int>(m_threads.size());
    beginInsertRows({}, first, first + static_cast<int>(added.size()) - 1);
    m_threads.append(added);
    endInsertRows();
}

QSet<QString> ThreadListModel::threadIds() const
{
    QSet<QString> ids;
    ids.reserve(m_threads.size());
    for (const Mail::Thread &thread : m_threads) {
        ids.insert(thread.id);
    }
    return ids;
}

QHash<QString, QSet<QString>> ThreadListModel::messageIds() const
{
    QHash<QString, QSet<QString>> ids;
    ids.reserve(m_threads.size());
    for (const Mail::Thread &thread : m_threads) {
        QSet<QString> &messages = ids[thread.id];
        for (const Mail::Message &message : thread.messages) {
            messages.insert(message.id);
        }
    }
    return ids;
}

int ThreadListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(m_threads.size());
}

QVariant ThreadListModel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid)) {
        return {};
    }
    const Mail::Thread &t = m_threads.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case SubjectRole:
        return t.subject;
    case Qt::ToolTipRole:
        return t.snippet();
    case ThreadIdRole:
        return t.id;
    case SendersRole:
        return t.senders();
    case SnippetRole:
        return t.snippet();
    case DateRole:
        return t.lastDate();
    case MessageCountRole:
        return static_cast<int>(t.messages.size());
    case UnreadRole:
        return t.hasLabel(L::Unread);
    case StarredRole:
        return t.hasLabel(L::Starred);
    case AttachmentRole:
        return t.hasAttachment();
    default:
        return {};
    }
}

QHash<int, QByteArray> ThreadListModel::roleNames() const
{
    auto names = QAbstractListModel::roleNames();
    names.insert({
        {ThreadIdRole, "threadId"},
        {SubjectRole, "subject"},
        {SendersRole, "senders"},
        {SnippetRole, "snippet"},
        {DateRole, "date"},
        {MessageCountRole, "messageCount"},
        {UnreadRole, "unread"},
        {StarredRole, "starred"},
        {AttachmentRole, "attachment"},
    });
    return names;
}

const Mail::Thread &ThreadListModel::thread(int row) const
{
    return m_threads.at(row);
}

QModelIndex ThreadListModel::indexOf(const QString &threadId) const
{
    const auto it = std::ranges::find(m_threads, threadId, &Mail::Thread::id);
    return it == m_threads.cend() ? QModelIndex() : index(static_cast<int>(std::distance(m_threads.cbegin(), it)));
}

const Mail::Thread *ThreadListModel::find(const QString &threadId) const
{
    const QModelIndex idx = indexOf(threadId);
    return idx.isValid() ? &m_threads.at(idx.row()) : nullptr;
}

void ThreadListModel::modifyLabels(const QStringList &threadIds, const QStringList &add, const QStringList &remove)
{
    for (const QString &id : threadIds) {
        const QModelIndex idx = indexOf(id);
        if (!idx.isValid()) {
            continue;
        }
        // threads.modify applies the change to every message in the thread.
        for (auto &message : m_threads[idx.row()].messages) {
            for (const QString &label : remove) {
                message.labelIds.remove(label);
            }
            for (const QString &label : add) {
                message.labelIds.insert(label);
            }
        }
        Q_EMIT dataChanged(idx, idx);
    }
}

void ThreadListModel::applyLabelChanges(const QList<Mail::LabelChange> &changes)
{
    for (const Mail::LabelChange &change : changes) {
        const QModelIndex idx = indexOf(change.threadId);
        if (!idx.isValid()) {
            continue;
        }
        auto &messages = m_threads[idx.row()].messages;
        const auto message = std::ranges::find(messages, change.messageId, &Mail::Message::id);
        if (message == messages.end()) {
            continue;
        }
        for (const QString &label : change.remove) {
            message->labelIds.remove(label);
        }
        for (const QString &label : change.add) {
            message->labelIds.insert(label);
        }
        Q_EMIT dataChanged(idx, idx);
    }
}

void ThreadListModel::removeMessages(const QSet<QString> &messageIds)
{
    QSet<QString> emptied;
    for (int row = 0; row < m_threads.size(); ++row) {
        Mail::Thread &thread = m_threads[row];
        const auto removed = thread.messages.removeIf([&](const Mail::Message &message) {
            return messageIds.contains(message.id);
        });
        if (removed == 0) {
            continue;
        }
        if (thread.messages.isEmpty()) {
            emptied.insert(thread.id);
            continue;
        }
        Q_EMIT dataChanged(index(row), index(row));
    }
    removeThreads(emptied);
}

void ThreadListModel::removeThreads(const QSet<QString> &threadIds)
{
    // Backwards, so removing a row does not shift the rows still to visit.
    for (auto row = static_cast<int>(m_threads.size()) - 1; row >= 0; --row) {
        if (!threadIds.contains(m_threads.at(row).id)) {
            continue;
        }
        beginRemoveRows({}, row, row);
        m_threads.removeAt(row);
        endRemoveRows();
    }
}

int ThreadListModel::unreadCount(const Mail::MailboxQuery &query) const
{
    return static_cast<int>(std::ranges::count_if(m_threads, [&](const Mail::Thread &t) {
        return t.hasLabel(L::Unread) && query.matches(t);
    }));
}

int ThreadListModel::count(const Mail::MailboxQuery &query) const
{
    return static_cast<int>(std::ranges::count_if(m_threads, [&](const Mail::Thread &t) {
        return query.matches(t);
    }));
}

ThreadFilterModel::ThreadFilterModel(ThreadListModel *source, QObject *parent)
    : QSortFilterProxyModel(parent)
    , m_threads(source)
{
    setSourceModel(source);
    // Re-filter on label changes so an archived thread leaves the Inbox at once.
    setDynamicSortFilter(true);
    setSortRole(ThreadListModel::DateRole);
    sort(0, Qt::DescendingOrder);
}

void ThreadFilterModel::setQuery(const Mail::MailboxQuery &query)
{
    if (query == m_query) {
        return;
    }
    beginFilterChange();
    m_query = query;
    endFilterChange(Direction::Rows);
}

const Mail::MailboxQuery &ThreadFilterModel::query() const
{
    return m_query;
}

void ThreadFilterModel::setSearchText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed == m_search) {
        return;
    }
    beginFilterChange();
    m_search = trimmed;
    endFilterChange(Direction::Rows);
}

QString ThreadFilterModel::threadId(const QModelIndex &proxyIndex) const
{
    return proxyIndex.data(ThreadListModel::ThreadIdRole).toString();
}

void ThreadFilterModel::setCanFetchMore(bool canFetchMore)
{
    m_canFetchMore = canFetchMore;
}

bool ThreadFilterModel::canFetchMore(const QModelIndex &parent) const
{
    return !parent.isValid() && m_canFetchMore;
}

void ThreadFilterModel::fetchMore(const QModelIndex &parent)
{
    if (canFetchMore(parent)) {
        Q_EMIT moreRequested();
    }
}

bool ThreadFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex & /*sourceParent*/) const
{
    const Mail::Thread &t = m_threads->thread(sourceRow);
    if (!m_query.matches(t)) {
        return false;
    }
    if (m_search.isEmpty()) {
        return true;
    }
    const auto hit = [&](const QString &text) {
        return text.contains(m_search, Qt::CaseInsensitive);
    };
    return hit(t.subject) || hit(t.snippet()) || std::ranges::any_of(t.senders(), hit);
}

}
