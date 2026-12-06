// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/client.h"
#include "mail/thread.h"

#include <QCoroTask>
#include <QHash>
#include <QSet>
#include <QStringList>

/// Loads mailboxes and their counts from Gmail on demand. The client is taken
/// by value so no coroutine holds a reference across co_await.
namespace KStream::Sync
{

/// One page of a mailbox or search, newest first.
struct ThreadPage {
    /// Every thread on the page, in Gmail's order, loaded before or not.
    QStringList threadIds;
    /// The threads on the page that were not loaded yet.
    QList<Mail::Thread> threads;
    /// Where the next page starts; empty on the last page.
    QString nextPageToken;
};

/// Up to @p count threads carrying every label in @p labelIds (none means All
/// Mail) and matching @p search (Gmail's search syntax; empty matches all),
/// starting at @p pageToken (empty for the newest). Threads whose ids are in
/// @p loaded are listed but not fetched again, so they are only in the
/// page's threadIds.
[[nodiscard]] QCoro::Task<Gmail::Result<ThreadPage>>
threadPage(Gmail::Client client, QStringList labelIds, QString search, QString pageToken, int count, QSet<QString> loaded);

/// The threads with @p ids, in that order, with their messages' metadata.
/// Threads deleted since their ids were listed are left out.
[[nodiscard]] QCoro::Task<Gmail::Result<QList<Mail::Thread>>> threads(Gmail::Client client, QStringList ids);

/// Gmail's thread counts for each of @p labelIds.
[[nodiscard]] QCoro::Task<Gmail::Result<QHash<QString, Mail::LabelCounts>>> labelCounts(Gmail::Client client, QStringList labelIds);

}
