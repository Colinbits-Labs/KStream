// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "error.h"
#include "mail/thread.h"

#include <QCoroTask>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

#include <functional>

class QNetworkAccessManager;
class QObject;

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

/// Calls the Gmail REST API for the signed-in user.
class Client
{
public:
    /// Supplies an OAuth access token; `true` asks for a freshly refreshed one
    /// after the API rejected the previous token.
    using TokenSource = std::function<QCoro::Task<Result<QString>>(bool forceRefresh)>;

    [[nodiscard]] static QUrl defaultBaseUrl();

    Client(QNetworkAccessManager *network, TokenSource tokens, QUrl baseUrl = defaultBaseUrl());

    /// GET @p path relative to the user's API root, retrying once with a
    /// refreshed token if the first attempt is rejected as unauthorized.
    [[nodiscard]] QCoro::Task<Result<QJsonObject>> get(QString path, QUrlQuery query = {});

    [[nodiscard]] QCoro::Task<Result<Profile>> profile();
    /// The user's own labels (type "user"), sorted by name. System labels are
    /// fixed and live in mail/labels.h.
    [[nodiscard]] QCoro::Task<Result<QList<Mail::Label>>> userLabels();

private:
    QNetworkAccessManager *m_network;
    TokenSource m_tokens;
    QUrl m_baseUrl;
};

}
