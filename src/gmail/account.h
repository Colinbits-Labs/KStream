// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "client.h"
#include "error.h"

#include <QCoroTask>
#include <QObject>

#include <chrono>
#include <functional>
#include <optional>

class QNetworkAccessManager;
class QOAuth2AuthorizationCodeFlow;
class QOAuthOobReplyHandler;

namespace KStream::Gmail
{

/// The signed-in Google account: OAuth sign-in through the system browser
/// (loopback redirect + PKCE), the refresh token in the system keyring, and a
/// Client that always holds a valid access token.
///
/// One account for now; the email of the saved account lives in kstreamrc.
class Account : public QObject
{
    Q_OBJECT

public:
    explicit Account(QObject *parent = nullptr);
    /// An account already signed in as @p email that calls Gmail through
    /// @p client, for tests against a fake Gmail. Nothing is saved, and
    /// restore() and signOut() still use the system keyring.
    Account(QString email, Client client, QObject *parent = nullptr);
    ~Account() override;

    /// True when an earlier sign-in was saved; restore() can still fail.
    [[nodiscard]] bool hasSavedSession() const;
    [[nodiscard]] QString email() const;
    [[nodiscard]] Client &client();

    /// Opens Google's consent page in the browser and waits for the redirect.
    [[nodiscard]] QCoro::Task<Result<Profile>> signIn();
    /// Signs the saved account back in with its stored refresh token.
    [[nodiscard]] QCoro::Task<Result<Profile>> restore();
    /// Abandons a sign-in that is waiting on the browser.
    void cancelSignIn();
    /// Revokes the tokens and forgets the account.
    [[nodiscard]] QCoro::Task<> signOut();

Q_SIGNALS:
    /// Internal: the OAuth flow granted tokens or failed (see m_flowError).
    void flowFinished();

private:
    [[nodiscard]] Result<void> configure();
    [[nodiscard]] QCoro::Task<Result<void>> runFlow(std::function<void()> start, std::chrono::milliseconds timeout);
    [[nodiscard]] QCoro::Task<Result<QString>> accessToken(bool forceRefresh);
    [[nodiscard]] QCoro::Task<Result<Profile>> finishSignIn();
    void finishFlow(std::optional<Error> error);

    QNetworkAccessManager *m_network;
    QOAuth2AuthorizationCodeFlow *m_flow;
    QOAuthOobReplyHandler *m_tokenReplyHandler;
    Client m_client;
    QString m_email;
    std::optional<Error> m_flowError;
    bool m_flowPending = false;
    bool m_configured = false;
};

}
