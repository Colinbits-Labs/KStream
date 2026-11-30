// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "error.h"

#include <QByteArray>
#include <QString>

namespace KStream::Gmail
{

/// A Google OAuth "Desktop app" client.
struct ClientCredentials {
    QString clientId;
    QString clientSecret;

    /// Parses the JSON Google Cloud Console downloads for an OAuth client.
    [[nodiscard]] static Result<ClientCredentials> fromJson(const QByteArray &json);

    /// The developer's client file if one exists, else the client compiled in.
    ///
    /// Lookup order: $KSTREAM_GOOGLE_CLIENT_FILE, then
    /// ~/.config/kstream/google-client.json, then the build-time
    /// KSTREAM_GOOGLE_CLIENT_ID/SECRET CMake options.
    [[nodiscard]] static Result<ClientCredentials> load();

    /// Where load() looks for a developer client file by default.
    [[nodiscard]] static QString defaultFilePath();
};

}
