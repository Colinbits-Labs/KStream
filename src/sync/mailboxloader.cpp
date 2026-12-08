// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mailboxloader.h"

#include "gmail/parse.h"

#include <optional>
#include <ranges>
#include <vector>

namespace KStream::Sync
{
namespace
{

/// threads.get costs 10 of the 250 quota units Gmail allows per user per
/// second, so requests go out in chunks rather than all at once.
constexpr int Concurrent = 10;

/// Calls @p fetch for every id, Concurrent at a time, keeping the ids' order.
/// @p fetch must return a QCoro::Task<Gmail::Result<T>>.
template<typename T, typename Fetch>
QCoro::Task<Gmail::Result<QList<T>>> fetchAll(QStringList ids, Fetch fetch)
{
    QList<T> results;
    for (const auto chunk : ids | std::views::chunk(Concurrent)) {
        // QCoro tasks start eagerly, so the whole chunk is in flight before the first co_await.
        std::vector<QCoro::Task<Gmail::Result<T>>> pending;
        for (const QString &id : chunk) {
            pending.push_back(fetch(id));
        }
        for (auto &task : pending) {
            Gmail::Result<T> result = co_await std::move(task);
            if (!result) {
                co_return std::unexpected(result.error());
            }
            results.append(std::move(*result));
        }
    }
    co_return results;
}

/// A thread, or nothing if it was deleted after its id was listed.
QCoro::Task<Gmail::Result<std::optional<QJsonObject>>> threadIfExists(Gmail::Client client, QString id)
{
    Gmail::Result<QJsonObject> thread = co_await client.thread(id);
    if (!thread) {
        if (thread.error().kind == Gmail::Error::Kind::NotFound) {
            co_return std::optional<QJsonObject>();
        }
        co_return std::unexpected(thread.error());
    }
    co_return std::move(*thread);
}

}

QCoro::Task<Gmail::Result<QList<Mail::Thread>>> threads(Gmail::Client client, QStringList ids)
{
    const Gmail::Result<QList<std::optional<QJsonObject>>> json = co_await fetchAll<std::optional<QJsonObject>>(ids, [&client](const QString &id) {
        return threadIfExists(client, id);
    });
    if (!json) {
        co_return std::unexpected(json.error());
    }
    QList<Mail::Thread> result;
    for (const std::optional<QJsonObject> &thread : *json) {
        if (thread) {
            result.append(Gmail::parseThread(*thread));
        }
    }
    co_return result;
}

QCoro::Task<Gmail::Result<ThreadPage>>
threadPage(Gmail::Client client, QStringList labelIds, QString search, QString pageToken, int count, QSet<QString> loaded)
{
    const Gmail::Result<Gmail::ThreadPage> page = co_await client.threads(labelIds, search, pageToken, count);
    if (!page) {
        co_return std::unexpected(page.error());
    }
    QStringList missing = page->threadIds;
    missing.removeIf([&](const QString &id) {
        return loaded.contains(id);
    });
    Gmail::Result<QList<Mail::Thread>> fetched = co_await threads(client, missing);
    if (!fetched) {
        co_return std::unexpected(fetched.error());
    }
    co_return ThreadPage{.threadIds = page->threadIds, .threads = std::move(*fetched), .nextPageToken = page->nextPageToken};
}

QCoro::Task<Gmail::Result<QHash<QString, Mail::LabelCounts>>> labelCounts(Gmail::Client client, QStringList labelIds)
{
    const Gmail::Result<QList<Mail::LabelCounts>> counts = co_await fetchAll<Mail::LabelCounts>(labelIds, [&client](const QString &id) {
        return client.labelCounts(id);
    });
    if (!counts) {
        co_return std::unexpected(counts.error());
    }
    QHash<QString, Mail::LabelCounts> byLabel;
    for (qsizetype i = 0; i < labelIds.size(); ++i) {
        byLabel.insert(labelIds.at(i), counts->at(i));
    }
    co_return byLabel;
}

}
