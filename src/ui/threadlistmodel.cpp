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
    m_edits.clear();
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

ThreadListModel::LabelEdit ThreadListModel::modifyLabels(const QStringList &threadIds, const QStringList &add, const QStringList &remove)
{
    // threads.modify applies the change to every message in the thread.
    QList<Mail::LabelChange> changes;
    for (const QString &id : threadIds) {
        const Mail::Thread *thread = find(id);
        if (!thread) {
            continue;
        }
        for (const auto &message : thread->messages) {
            changes.append({.threadId = id, .messageId = message.id, .add = add, .remove = remove});
        }
    }
    return modifyMessageLabels(changes);
}

ThreadListModel::LabelEdit ThreadListModel::modifyMessageLabels(const QList<Mail::LabelChange> &changes)
{
    LabelEdit edit{.id = m_nextEditId++, .threadIds = {}, .messageIds = {}, .undo = {}};
    PendingEdit pending{.id = edit.id, .undo = {}, .confirmed = false};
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
        // Every label touched records what was there, even when the edit did
        // not flip it: revertEdit() hands those over between pending edits.
        Mail::LabelChange before{.threadId = change.threadId, .messageId = change.messageId, .add = {}, .remove = {}};
        Mail::LabelChange undo = before;
        for (const QString &label : change.add) {
            (message->hasLabel(label) ? before.add : before.remove).append(label);
            if (!message->hasLabel(label)) {
                undo.remove.append(label);
            }
        }
        for (const QString &label : change.remove) {
            (message->hasLabel(label) ? before.add : before.remove).append(label);
            if (message->hasLabel(label)) {
                undo.add.append(label);
            }
        }
        for (const QString &label : change.remove) {
            message->labelIds.remove(label);
        }
        for (const QString &label : change.add) {
            message->labelIds.insert(label);
        }
        if (!edit.threadIds.contains(change.threadId)) {
            edit.threadIds.append(change.threadId);
        }
        edit.messageIds.append(change.messageId);
        pending.undo.append(std::move(before));
        if (!undo.add.isEmpty() || !undo.remove.isEmpty()) {
            edit.undo.append(std::move(undo));
        }
        Q_EMIT dataChanged(idx, idx);
    }
    m_edits.append(std::move(pending));
    return edit;
}

void ThreadListModel::confirmEdit(quint64 id)
{
    const auto edit = std::ranges::find(m_edits, id, &PendingEdit::id);
    if (edit == m_edits.end()) {
        return;
    }
    edit->confirmed = true;
    dropSettledEdits();
}

void ThreadListModel::revertEdit(quint64 id)
{
    const auto edit = std::ranges::find(m_edits, id, &PendingEdit::id);
    if (edit == m_edits.end()) {
        return;
    }
    const auto position = std::distance(m_edits.begin(), edit);
    const QList<Mail::LabelChange> undo = std::move(edit->undo);
    m_edits.removeAt(position);

    // The oldest younger edit that touched the same label on the same message
    // recorded this edit's result as "before". That label is now its to
    // settle, and if it is reverted too, it must restore what was there
    // before this edit.
    const auto handOver = [&](const Mail::LabelChange &change, const QString &label, bool had) {
        for (auto later = m_edits.begin() + position; later != m_edits.end(); ++later) {
            for (Mail::LabelChange &theirs : later->undo) {
                const bool sameMessage = theirs.threadId == change.threadId && theirs.messageId == change.messageId;
                if (!sameMessage || (!theirs.add.contains(label) && !theirs.remove.contains(label))) {
                    continue;
                }
                theirs.add.removeOne(label);
                theirs.remove.removeOne(label);
                (had ? theirs.add : theirs.remove).append(label);
                return true;
            }
        }
        return false;
    };
    QList<Mail::LabelChange> restore;
    for (const Mail::LabelChange &change : undo) {
        Mail::LabelChange back{.threadId = change.threadId, .messageId = change.messageId, .add = {}, .remove = {}};
        for (const QString &label : change.add) {
            if (!handOver(change, label, true)) {
                back.add.append(label);
            }
        }
        for (const QString &label : change.remove) {
            if (!handOver(change, label, false)) {
                back.remove.append(label);
            }
        }
        restore.append(std::move(back));
    }
    applyLabelChanges(restore);
    dropSettledEdits();
}

bool ThreadListModel::hasPendingEdits() const
{
    return !m_edits.isEmpty();
}

void ThreadListModel::dropSettledEdits()
{
    while (!m_edits.isEmpty() && m_edits.constFirst().confirmed) {
        m_edits.removeFirst();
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

void ThreadFilterModel::setSearchResults(std::optional<QSet<QString>> threadIds)
{
    beginFilterChange();
    m_results = std::move(threadIds);
    endFilterChange(Direction::Rows);
}

void ThreadFilterModel::addSearchResults(const QStringList &threadIds)
{
    beginFilterChange();
    if (!m_results) {
        m_results.emplace();
    }
    m_results->unite(QSet<QString>(threadIds.cbegin(), threadIds.cend()));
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
    if (m_results) {
        return m_results->contains(t.id);
    }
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
