// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mailboxloader.h"

#include "gmail/parse.h"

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

}

QCoro::Task<Gmail::Result<ThreadPage>> threadPage(Gmail::Client client, QStringList labelIds, QString pageToken, int count, QSet<QString> loaded)
{
    const Gmail::Result<Gmail::ThreadPage> page = co_await client.threads(labelIds, pageToken, count);
    if (!page) {
        co_return std::unexpected(page.error());
    }
    QStringList missing = page->threadIds;
    missing.removeIf([&](const QString &id) {
        return loaded.contains(id);
    });
    const Gmail::Result<QList<QJsonObject>> json = co_await fetchAll<QJsonObject>(missing, [&client](const QString &id) {
        return client.thread(id);
    });
    if (!json) {
        co_return std::unexpected(json.error());
    }
    ThreadPage result{.threads = {}, .nextPageToken = page->nextPageToken};
    for (const QJsonObject &thread : *json) {
        result.threads.append(Gmail::parseThread(thread));
    }
    co_return result;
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
