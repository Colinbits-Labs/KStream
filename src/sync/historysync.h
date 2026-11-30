// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/client.h"
#include "mail/thread.h"

#include <QCoroTask>
#include <QHash>
#include <QSet>
#include <QStringList>

/// Keeps loaded threads current from Gmail's history.list.
namespace KStream::Sync
{

/// What a run of mailbox history means for the threads loaded so far.
struct HistoryPlan {
    /// Threads to download, again or for the first time.
    QSet<QString> fetch;
    /// Label changes on loaded messages that can be applied in place.
    QList<Mail::LabelChange> labelChanges;
    /// Messages that no longer exist.
    QSet<QString> deletedMessages;
    /// Messages that arrived, with their labels on arrival.
    QList<Gmail::HistoryMessage> arrived;
};

/// Works out what @p pages change. @p loadedMessages maps each loaded thread
/// to its message ids. A thread that is not loaded is only fetched when it
/// gets a message that one of @p openedMailboxes would show, or gains a
/// label one of them requires.
[[nodiscard]] HistoryPlan
planHistory(const QList<Gmail::HistoryPage> &pages, const QHash<QString, QSet<QString>> &loadedMessages, const QList<QStringList> &openedMailboxes);

/// Everything needed to bring the loaded threads up to date.
struct HistoryUpdate {
    HistoryPlan plan;
    /// The threads in plan.fetch, freshly downloaded; empty if reloadNeeded.
    QList<Mail::Thread> threads;
    /// Threads in plan.fetch that no longer exist.
    QSet<QString> goneThreads;
    /// Too many threads changed to fetch one by one; reload instead.
    bool reloadNeeded = false;
    /// Where the next update starts.
    QString historyId;
};

/// The changes since @p startHistoryId, following every history page. Fails
/// with Error::Kind::NotFound once Gmail has expired that id.
[[nodiscard]] QCoro::Task<Gmail::Result<HistoryUpdate>>
changesSince(Gmail::Client client, QString startHistoryId, QHash<QString, QSet<QString>> loadedMessages, QList<QStringList> openedMailboxes);

}
