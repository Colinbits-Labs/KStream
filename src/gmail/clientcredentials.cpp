// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "clientcredentials.h"

#include "googleclient.h"

#include <KLocalizedString>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

namespace KStream::Gmail
{
namespace
{

Error configurationError(const QString &message)
{
    return {.kind = Error::Kind::Configuration, .message = message};
}

}

Result<ClientCredentials> ClientCredentials::fromJson(const QByteArray &json)
{
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::unexpected(configurationError(i18n("The Google client file is not valid JSON: %1", parseError.errorString())));
    }
    // Console downloads nest the client under its type; "installed" is a Desktop app.
    const QJsonObject root = doc.object();
    const QJsonObject client = root.contains("installed"_L1) ? root["installed"_L1].toObject() : root["web"_L1].toObject();
    ClientCredentials credentials{
        .clientId = client["client_id"_L1].toString(),
        .clientSecret = client["client_secret"_L1].toString(),
    };
    if (credentials.clientId.isEmpty() || credentials.clientSecret.isEmpty()) {
        return std::unexpected(configurationError(i18n("The Google client file has no client_id or client_secret.")));
    }
    return credentials;
}

Result<ClientCredentials> ClientCredentials::load()
{
    QString path = qEnvironmentVariable("KSTREAM_GOOGLE_CLIENT_FILE");
    if (path.isEmpty() && QFile::exists(defaultFilePath())) {
        path = defaultFilePath();
    }
    if (!path.isEmpty()) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return std::unexpected(configurationError(i18n("Cannot read the Google client file %1: %2", path, file.errorString())));
        }
        return fromJson(file.readAll());
    }

    // Not QStringLiteral: builds without a client (CI, fresh clones) make these
    // empty literals, which clazy rejects.
    ClientCredentials builtIn{
        .clientId = QString::fromLatin1(KSTREAM_GOOGLE_CLIENT_ID),
        .clientSecret = QString::fromLatin1(KSTREAM_GOOGLE_CLIENT_SECRET),
    };
    if (builtIn.clientId.isEmpty() || builtIn.clientSecret.isEmpty()) {
        return std::unexpected(configurationError(
            i18n("This build of KStream has no Google client. Save a Google Cloud \"Desktop app\" OAuth client file as %1.", defaultFilePath())));
    }
    return builtIn;
}

QString ClientCredentials::defaultFilePath()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/kstream/google-client.json"_s;
}

}
