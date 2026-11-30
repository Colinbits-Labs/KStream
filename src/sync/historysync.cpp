// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "historysync.h"

#include "mail/mailboxquery.h"
#include "mailboxloader.h"

#include <algorithm>

namespace KStream::Sync
{
namespace
{

/// Beyond this many changed threads, reloading the mailbox is cheaper and
/// simpler than fetching each one.
constexpr qsizetype MaxFetched = 50;

/// Whether a message with @p labels would show in one of @p mailboxes.
bool shownIn(const QStringList &labels, const QList<QStringList> &mailboxes)
{
    Mail::Message message;
    message.labelIds = QSet<QString>(labels.cbegin(), labels.cend());
    Mail::Thread thread;
    thread.messages.append(message);
    return std::ranges::any_of(mailboxes, [&](const QStringList &required) {
        return Mail::MailboxQuery{required}.matches(thread);
    });
}

/// Whether one of @p mailboxes requires a label in @p added.
bool requiredByAny(const QStringList &added, const QList<QStringList> &mailboxes)
{
    return std::ranges::any_of(mailboxes, [&](const QStringList &required) {
        return std::ranges::any_of(added, [&](const QString &label) {
            return required.contains(label);
        });
    });
}

}

HistoryPlan planHistory(const QList<Gmail::HistoryPage> &pages, const QHash<QString, QSet<QString>> &loadedMessages, const QList<QStringList> &openedMailboxes)
{
    HistoryPlan plan;
    // Collected per message first: history.list reports additions and
    // removals in separate lists, so a label both added and removed in one
    // batch has no knowable final state and the thread is fetched instead.
    QHash<QString, Mail::LabelChange> changes;
    const auto record = [&](const Gmail::HistoryMessage &message, bool added) {
        const auto thread = loadedMessages.constFind(message.threadId);
        if (thread == loadedMessages.cend()) {
            if (added && requiredByAny(message.labelIds, openedMailboxes)) {
                plan.fetch.insert(message.threadId);
            }
            return;
        }
        if (!thread->contains(message.id)) {
            plan.fetch.insert(message.threadId);
            return;
        }
        Mail::LabelChange &change = changes[message.id];
        change.threadId = message.threadId;
        change.messageId = message.id;
        (added ? change.add : change.remove).append(message.labelIds);
    };

    for (const Gmail::HistoryPage &page : pages) {
        for (const Gmail::HistoryMessage &message : page.messagesAdded) {
            plan.arrived.append(message);
            if (loadedMessages.contains(message.threadId) || shownIn(message.labelIds, openedMailboxes)) {
                plan.fetch.insert(message.threadId);
            }
        }
        for (const Gmail::HistoryMessage &message : page.messagesDeleted) {
            plan.deletedMessages.insert(message.id);
        }
        for (const Gmail::HistoryMessage &message : page.labelsAdded) {
            record(message, true);
        }
        for (const Gmail::HistoryMessage &message : page.labelsRemoved) {
            record(message, false);
        }
    }

    for (const Mail::LabelChange &change : std::as_const(changes)) {
        const bool conflict = std::ranges::any_of(change.add, [&](const QString &label) {
            return change.remove.contains(label);
        });
        if (conflict) {
            plan.fetch.insert(change.threadId);
        }
    }
    for (const Mail::LabelChange &change : std::as_const(changes)) {
        if (!plan.fetch.contains(change.threadId)) {
            plan.labelChanges.append(change);
        }
    }
    return plan;
}

QCoro::Task<Gmail::Result<HistoryUpdate>>
changesSince(Gmail::Client client, QString startHistoryId, QHash<QString, QSet<QString>> loadedMessages, QList<QStringList> openedMailboxes)
{
    QList<Gmail::HistoryPage> pages;
    while (pages.isEmpty() || !pages.constLast().nextPageToken.isEmpty()) {
        const QString pageToken = pages.isEmpty() ? QString() : pages.constLast().nextPageToken;
        Gmail::Result<Gmail::HistoryPage> page = co_await client.history(startHistoryId, pageToken);
        if (!page) {
            co_return std::unexpected(page.error());
        }
        pages.append(std::move(*page));
    }

    HistoryUpdate update{
        .plan = planHistory(pages, loadedMessages, openedMailboxes),
        .threads = {},
        .goneThreads = {},
        .reloadNeeded = false,
        .historyId = pages.constLast().historyId,
    };
    if (update.plan.fetch.size() > MaxFetched) {
        update.reloadNeeded = true;
        co_return update;
    }
    Gmail::Result<QList<Mail::Thread>> fetched = co_await threads(client, QStringList(update.plan.fetch.cbegin(), update.plan.fetch.cend()));
    if (!fetched) {
        co_return std::unexpected(fetched.error());
    }
    update.goneThreads = update.plan.fetch;
    for (const Mail::Thread &thread : std::as_const(*fetched)) {
        update.goneThreads.remove(thread.id);
    }
    update.threads = std::move(*fetched);
    co_return update;
}

}
