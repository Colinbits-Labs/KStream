// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "account.h"

#include "clientcredentials.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KSharedConfig>

#include <QCoroNetworkReply>
#include <QCoroSignal>
#include <QDesktopServices>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QOAuth2AuthorizationCodeFlow>
#include <QOAuthHttpServerReplyHandler>
#include <QOAuthOobReplyHandler>
#include <QTimer>
#include <QUrlQuery>

#include <qt6keychain/keychain.h>

#include <memory>

using namespace Qt::StringLiterals;
using namespace std::chrono_literals;

namespace KStream::Gmail
{
namespace
{

// gmail.modify covers reading, labelling, drafts and sending; only permanent
// deletion needs the broader https://mail.google.com/ scope.
constexpr QByteArrayView GmailScope = "https://www.googleapis.com/auth/gmail.modify";
const QString KeychainService = u"KStream"_s;
const QString ConfigGroup = u"Account"_s;

// The user may read the consent screen at leisure; refreshes should be quick.
constexpr auto SignInTimeout = 10min;
constexpr auto RefreshTimeout = 1min;

Error keyringError(const QKeychain::Job &job)
{
    return {.kind = Error::Kind::Keyring, .message = i18n("The system keyring could not be used: %1", job.errorString())};
}

/// Runs a keychain job to completion. Jobs report back through the event
/// loop, so start() is deferred until the coroutine is already awaiting.
template<typename Job>
QCoro::Task<std::unique_ptr<Job, DeleteLater>> runJob(std::unique_ptr<Job, DeleteLater> job)
{
    job->setAutoDelete(false);
    QTimer::singleShot(0, job.get(), &QKeychain::Job::start);
    co_await qCoro(job.get(), &QKeychain::Job::finished);
    co_return job;
}

// Coroutine parameters are taken by value: references could dangle across co_await.
QCoro::Task<Result<QString>> readRefreshToken(QString email)
{
    std::unique_ptr<QKeychain::ReadPasswordJob, DeleteLater> job(new QKeychain::ReadPasswordJob(KeychainService));
    job->setKey(email);
    job = co_await runJob(std::move(job));
    if (job->error() == QKeychain::EntryNotFound) {
        co_return std::unexpected(Error{.kind = Error::Kind::Auth, .message = i18n("The saved sign-in for %1 was not found in the keyring.", email)});
    }
    if (job->error() != QKeychain::NoError) {
        co_return std::unexpected(keyringError(*job));
    }
    co_return job->textData();
}

QCoro::Task<Result<void>> writeRefreshToken(QString email, QString token)
{
    std::unique_ptr<QKeychain::WritePasswordJob, DeleteLater> job(new QKeychain::WritePasswordJob(KeychainService));
    job->setKey(email);
    job->setTextData(token);
    job = co_await runJob(std::move(job));
    if (job->error() != QKeychain::NoError) {
        co_return std::unexpected(keyringError(*job));
    }
    co_return {};
}

QCoro::Task<> deleteRefreshToken(QString email)
{
    std::unique_ptr<QKeychain::DeletePasswordJob, DeleteLater> job(new QKeychain::DeletePasswordJob(KeychainService));
    job->setKey(email);
    co_await runJob(std::move(job));
}

Error flowError(const QString &error, const QString &description)
{
    if (error == "access_denied"_L1) {
        return {.kind = Error::Kind::Cancelled, .message = i18n("Sign-in was cancelled in the browser.")};
    }
    if (error == "invalid_grant"_L1) {
        return {.kind = Error::Kind::Auth, .message = i18n("Google no longer accepts the saved sign-in. Please sign in again.")};
    }
    return {.kind = Error::Kind::Api, .message = description.isEmpty() ? error : description};
}

}

Account::Account(QObject *parent)
    : QObject(parent)
    , m_network(new QNetworkAccessManager(this))
    , m_flow(new QOAuth2AuthorizationCodeFlow(m_network, this))
    , m_tokenReplyHandler(new QOAuthOobReplyHandler(this))
    , m_client(m_network, [this](bool forceRefresh) {
        return accessToken(forceRefresh);
    })
{
    m_network->setTransferTimeout(30s);
    m_email = KConfigGroup(KSharedConfig::openConfig(), ConfigGroup).readEntry("Email");

    m_flow->setAuthorizationUrl(QUrl(u"https://accounts.google.com/o/oauth2/v2/auth"_s));
    m_flow->setTokenUrl(QUrl(u"https://oauth2.googleapis.com/token"_s));
    m_flow->setRequestedScopeTokens({GmailScope.toByteArray()});
    m_flow->setPkceMethod(QOAuth2AuthorizationCodeFlow::PkceMethod::S256);
    m_flow->setReplyHandler(m_tokenReplyHandler);
    // Without these Google issues no refresh token, or only on the first consent.
    m_flow->setModifyParametersFunction([](QAbstractOAuth::Stage stage, QMultiMap<QString, QVariant> *parameters) {
        if (stage == QAbstractOAuth::Stage::RequestingAuthorization) {
            parameters->replace(u"access_type"_s, u"offline"_s);
            parameters->replace(u"prompt"_s, u"consent"_s);
        }
    });

    connect(m_flow, &QAbstractOAuth::authorizeWithBrowser, this, &QDesktopServices::openUrl);
    // Queued so every token field is stored before a waiting coroutine reads them.
    const auto succeeded = [this] {
        QMetaObject::invokeMethod(
            this,
            [this] {
                finishFlow(std::nullopt);
            },
            Qt::QueuedConnection);
    };
    connect(m_flow, &QAbstractOAuth::granted, this, succeeded);
    connect(m_flow, &QAbstractOAuth::statusChanged, this, [succeeded](QAbstractOAuth::Status status) {
        if (status == QAbstractOAuth::Status::Granted) {
            succeeded();
        }
    });
    connect(m_flow, &QAbstractOAuth2::serverReportedErrorOccurred, this, [this](const QString &error, const QString &description) {
        QMetaObject::invokeMethod(
            this,
            [this, e = flowError(error, description)] {
                finishFlow(e);
            },
            Qt::QueuedConnection);
    });
    connect(m_flow, &QAbstractOAuth::requestFailed, this, [this](QAbstractOAuth::Error error) {
        const Error e{.kind = error == QAbstractOAuth::Error::NetworkError ? Error::Kind::Network : Error::Kind::Auth,
                      .message = i18n("Signing in to Google failed (error %1).", static_cast<int>(error))};
        QMetaObject::invokeMethod(
            this,
            [this, e] {
                finishFlow(e);
            },
            Qt::QueuedConnection);
    });
}

Account::Account(QString email, Client client, QObject *parent)
    : Account(parent)
{
    m_client = std::move(client);
    m_email = std::move(email);
}

Account::~Account() = default;

bool Account::hasSavedSession() const
{
    return !m_email.isEmpty();
}

QString Account::email() const
{
    return m_email;
}

Client &Account::client()
{
    return m_client;
}

Result<void> Account::configure()
{
    if (m_configured) {
        return {};
    }
    const Result<ClientCredentials> credentials = ClientCredentials::load();
    if (!credentials) {
        return std::unexpected(credentials.error());
    }
    m_flow->setClientIdentifier(credentials->clientId);
    m_flow->setClientIdentifierSharedKey(credentials->clientSecret);
    m_configured = true;
    return {};
}

QCoro::Task<Result<Profile>> Account::signIn()
{
    if (const Result<void> configured = configure(); !configured) {
        co_return std::unexpected(configured.error());
    }
    // Port 0 picks a free port; Google accepts any loopback port for desktop clients.
    const std::unique_ptr<QOAuthHttpServerReplyHandler, DeleteLater> browserHandler(
        new QOAuthHttpServerReplyHandler(QHostAddress(QHostAddress::LocalHost), 0, this));
    if (!browserHandler->isListening()) {
        co_return std::unexpected(Error{.kind = Error::Kind::Network, .message = i18n("Could not open a local port for the Google sign-in redirect.")});
    }
    browserHandler->setCallbackText(i18n("KStream is signed in. You can close this tab and return to the app."));
    m_flow->setReplyHandler(browserHandler.get());
    const Result<void> granted = co_await runFlow(
        [this] {
            m_flow->grant();
        },
        SignInTimeout);
    browserHandler->close();
    m_flow->setReplyHandler(m_tokenReplyHandler);
    if (!granted) {
        co_return std::unexpected(granted.error());
    }
    // Google's consent screen lets the user untick Gmail access while still "allowing".
    if (!m_flow->grantedScopeTokens().contains(GmailScope.toByteArray())) {
        co_return std::unexpected(
            Error{.kind = Error::Kind::Auth, .message = i18n("KStream needs permission to read and manage your Gmail. Sign in again and allow Gmail access.")});
    }
    co_return co_await finishSignIn();
}

QCoro::Task<Result<Profile>> Account::finishSignIn()
{
    const Result<Profile> profile = co_await m_client.profile();
    if (!profile) {
        co_return std::unexpected(profile.error());
    }
    if (const Result<void> saved = co_await writeRefreshToken(profile->emailAddress, m_flow->refreshToken()); !saved) {
        co_return std::unexpected(saved.error());
    }
    m_email = profile->emailAddress;
    KConfigGroup group(KSharedConfig::openConfig(), ConfigGroup);
    group.writeEntry("Email", m_email);
    group.sync();
    co_return profile;
}

QCoro::Task<Result<Profile>> Account::restore()
{
    if (const Result<void> configured = configure(); !configured) {
        co_return std::unexpected(configured.error());
    }
    const Result<QString> refreshToken = co_await readRefreshToken(m_email);
    if (!refreshToken) {
        co_return std::unexpected(refreshToken.error());
    }
    m_flow->setRefreshToken(*refreshToken);
    if (const Result<QString> token = co_await accessToken(true); !token) {
        co_return std::unexpected(token.error());
    }
    // Google may rotate the refresh token; keep whichever is current.
    if (m_flow->refreshToken() != *refreshToken) {
        if (const Result<void> saved = co_await writeRefreshToken(m_email, m_flow->refreshToken()); !saved) {
            co_return std::unexpected(saved.error());
        }
    }
    co_return co_await m_client.profile();
}

void Account::cancelSignIn()
{
    finishFlow(Error{.kind = Error::Kind::Cancelled, .message = {}});
}

QCoro::Task<> Account::signOut()
{
    if (const QString token = m_flow->refreshToken(); !token.isEmpty()) {
        QNetworkRequest request(QUrl(u"https://oauth2.googleapis.com/revoke"_s));
        request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/x-www-form-urlencoded"_s);
        QUrlQuery body;
        body.addQueryItem(u"token"_s, token);
        // Best effort: an offline sign-out still forgets the account locally.
        const std::unique_ptr<QNetworkReply, DeleteLater> reply(m_network->post(request, body.toString(QUrl::FullyEncoded).toUtf8()));
        co_await reply.get();
    }
    co_await deleteRefreshToken(m_email);
    KConfigGroup group(KSharedConfig::openConfig(), ConfigGroup);
    group.deleteEntry("Email");
    group.sync();
    m_flow->setToken({});
    m_flow->setRefreshToken({});
    m_email.clear();
}

QCoro::Task<Result<QString>> Account::accessToken(bool forceRefresh)
{
    constexpr auto expiryMargin = 60s;
    const bool valid = !m_flow->token().isEmpty() && QDateTime::currentDateTimeUtc().addDuration(expiryMargin) < m_flow->expirationAt();
    if (valid && !forceRefresh) {
        co_return m_flow->token();
    }
    if (m_flow->refreshToken().isEmpty()) {
        co_return std::unexpected(Error{.kind = Error::Kind::Auth, .message = i18n("Not signed in.")});
    }
    const Result<void> refreshed = co_await runFlow(
        [this] {
            m_flow->refreshTokens();
        },
        RefreshTimeout);
    if (!refreshed) {
        co_return std::unexpected(refreshed.error());
    }
    co_return m_flow->token();
}

QCoro::Task<Result<void>> Account::runFlow(std::function<void()> start, std::chrono::milliseconds timeout)
{
    // Concurrent API calls that all need a fresh token share one refresh.
    const bool alreadyRunning = m_flowPending;
    if (!alreadyRunning) {
        m_flowPending = true;
        m_flowError.reset();
        QTimer::singleShot(0, this, std::move(start));
    }
    const auto finished = co_await qCoro(this, &Account::flowFinished, timeout);
    if (!finished) {
        m_flowPending = false;
        co_return std::unexpected(Error{.kind = Error::Kind::Cancelled, .message = i18n("Google did not respond in time. Please try again.")});
    }
    if (m_flowError) {
        co_return std::unexpected(*m_flowError);
    }
    co_return {};
}

void Account::finishFlow(std::optional<Error> error)
{
    // granted, statusChanged and the error signals can all fire for one flow.
    if (!m_flowPending) {
        return;
    }
    m_flowPending = false;
    m_flowError = std::move(error);
    Q_EMIT flowFinished();
}

}
