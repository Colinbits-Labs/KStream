// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "error.h"
#include "mail/thread.h"
#include "quota.h"

#include <QCoroTask>
#include <QCoroTimer>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>

class QNetworkAccessManager;

namespace KStream::Gmail
{

/// unique_ptr deleter for QObjects that may still be inside a signal emission
/// (network replies, keychain jobs) when their owner is done with them.
struct DeleteLater {
    void operator()(QObject *object) const;
};

struct Profile {
    QString emailAddress;
    qint64 messagesTotal = 0;
    qint64 threadsTotal = 0;
    QString historyId;
};

/// One page of threads.list: ids only, newest first.
struct ThreadPage {
    QStringList threadIds;
    /// Empty on the last page.
    QString nextPageToken;
};

/// A message named by a history record. For label changes, labelIds are the
/// labels added or removed, not the message's full set.
struct HistoryMessage {
    QString id;
    QString threadId;
    QStringList labelIds;
};

/// Where Gmail filed a message it sent.
struct SentMessage {
    QString id;
    QString threadId;
};

/// One page of history.list, flattened across its records in order.
struct HistoryPage {
    QList<HistoryMessage> messagesAdded;
    QList<HistoryMessage> messagesDeleted;
    QList<HistoryMessage> labelsAdded;
    QList<HistoryMessage> labelsRemoved;
    /// The mailbox's current historyId, to start the next sync from.
    QString historyId;
    /// Empty on the last page.
    QString nextPageToken;
};

/// Follows one long download and lets the user stop it. Destroying the
/// Transfer stops the download too, so one owned by a widget ends with it.
class Transfer : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    void cancel();
    [[nodiscard]] bool isCancelled() const;

Q_SIGNALS:
    void progress(qint64 received, qint64 total);
    void cancelRequested();

private:
    bool m_cancelled = false;
};

/// How a Client reads the time and waits; tests pass a fake clock. Outside
/// Client because a nested struct's member initializers cannot be used in a
/// default argument of the class that encloses it.
struct Timing {
    QuotaBudget::Clock clock = [] {
        return std::chrono::steady_clock::now();
    };
    std::function<QCoro::Task<>(std::chrono::milliseconds)> sleep = [](std::chrono::milliseconds delay) {
        return QCoro::sleepFor(delay);
    };
};

/// Calls the Gmail REST API for the signed-in user.
///
/// Requests are paced to Gmail's per-user quota, and ones refused for rate
/// limits or server errors are retried with exponential backoff. Copies share
/// one quota budget.
class Client
{
public:
    /// Supplies an OAuth access token; `true` asks for a freshly refreshed one
    /// after the API rejected the previous token.
    using TokenSource = std::function<QCoro::Task<Result<QString>>(bool forceRefresh)>;

    [[nodiscard]] static QUrl defaultBaseUrl();

    Client(QNetworkAccessManager *network, TokenSource tokens, QUrl baseUrl = defaultBaseUrl(), Timing timing = {});

    /// GET @p path relative to the user's API root, which costs @p cost units
    /// of the user's quota (see Gmail's quota table). Retries once with a
    /// refreshed token if rejected as unauthorized, and up to four times with
    /// growing delays if rate limited or Gmail fails with a server error.
    /// A @p transfer, if given, reports progress and can cancel the request,
    /// which then fails with Error::Kind::Cancelled.
    [[nodiscard]] QCoro::Task<Result<QJsonObject>> get(QString path, QUrlQuery query, int cost, QPointer<Transfer> transfer = {});
    /// POST @p body as JSON to @p path, with the same quota pacing, token
    /// refresh and retries as get().
    [[nodiscard]] QCoro::Task<Result<QJsonObject>> post(QString path, QJsonObject body, int cost);

    [[nodiscard]] QCoro::Task<Result<Profile>> profile();
    /// Every label, system and user, as raw Label resources (see parse.h).
    [[nodiscard]] QCoro::Task<Result<QList<QJsonObject>>> labels();
    /// Gmail's thread counts for one label.
    [[nodiscard]] QCoro::Task<Result<Mail::LabelCounts>> labelCounts(QString id);
    /// Threads carrying every label in @p labelIds, newest first; no labels
    /// means All Mail. A non-empty @p search, in the syntax of Gmail's search
    /// box (`from:`, `has:attachment`, `label:`), narrows them further. Spam
    /// and trash are only included when asked for by label. An empty
    /// @p pageToken asks for the first page.
    [[nodiscard]] QCoro::Task<Result<ThreadPage>> threads(QStringList labelIds, QString search, QString pageToken, int maxResults);
    /// One thread with its messages' labels and headers but no bodies, as the
    /// raw Thread resource (see parse.h).
    [[nodiscard]] QCoro::Task<Result<QJsonObject>> thread(QString id);
    /// One message with its MIME structure and text parts, as the raw
    /// Message resource (see parseBody() in parse.h). Attachments are only
    /// described; attachment() downloads them.
    [[nodiscard]] QCoro::Task<Result<QJsonObject>> message(QString id);
    /// The contents of one attachment of message @p messageId.
    [[nodiscard]] QCoro::Task<Result<QByteArray>> attachment(QString messageId, QString attachmentId, QPointer<Transfer> transfer);
    /// Mailbox changes since @p startHistoryId. Fails with Error::Kind::NotFound
    /// once Gmail has expired that id, which calls for a full resync.
    [[nodiscard]] QCoro::Task<Result<HistoryPage>> history(QString startHistoryId, QString pageToken);
    /// Adds and removes labels on every message of thread @p id, including
    /// messages KStream has not loaded (threads.modify).
    [[nodiscard]] QCoro::Task<Result<void>> modifyThread(QString id, QStringList add, QStringList remove);
    /// Adds and removes labels on the messages with @p ids (messages.batchModify),
    /// in one request per 1000 ids, the most Gmail takes at once. Stops at the
    /// first request that fails; the ones before it stay applied.
    [[nodiscard]] QCoro::Task<Result<void>> modifyMessages(QStringList ids, QStringList add, QStringList remove);

    /// Sends @p mime, a complete RFC 5322 message, from the signed-in user
    /// (messages.send). Gmail files a copy under SENT, in thread @p threadId
    /// if given and the message's subject and References match it.
    [[nodiscard]] QCoro::Task<Result<SentMessage>> sendMessage(QByteArray mime, QString threadId);

private:
    /// get() and post() in one, so both share pacing, token refresh and
    /// retries. A @p body makes it a POST.
    [[nodiscard]] QCoro::Task<Result<QJsonObject>> send(QUrl url, std::optional<QJsonObject> body, int cost, QPointer<Transfer> transfer);

    QNetworkAccessManager *m_network;
    TokenSource m_tokens;
    QUrl m_baseUrl;
    Timing m_timing;
    /// Shared because coroutines take the client by value, and every copy
    /// spends from the same per-user quota.
    std::shared_ptr<QuotaBudget> m_quota;
};

}
