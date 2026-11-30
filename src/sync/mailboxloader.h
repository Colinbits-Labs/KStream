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

/// The newest @p count threads carrying every label in @p labelIds (none
/// means All Mail), newest first. Threads whose ids are in @p loaded are
/// listed but not fetched again, so they are missing from the result.
[[nodiscard]] QCoro::Task<Gmail::Result<QList<Mail::Thread>>> newestThreads(Gmail::Client client, QStringList labelIds, int count, QSet<QString> loaded);

/// Gmail's thread counts for each of @p labelIds.
[[nodiscard]] QCoro::Task<Gmail::Result<QHash<QString, Mail::LabelCounts>>> labelCounts(Gmail::Client client, QStringList labelIds);

}
