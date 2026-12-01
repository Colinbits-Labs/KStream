// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

#include <expected>

namespace KStream::Gmail
{

struct Error {
    enum class Kind {
        /// No usable OAuth client id/secret; a build or developer setup problem.
        Configuration,
        /// The user stopped it: closed the sign-in browser, denied consent,
        /// let sign-in time out, or cancelled a download.
        Cancelled,
        /// Google rejected the stored credentials; the user must sign in again.
        Auth,
        Network,
        /// The Gmail API answered with an error (quota, permissions, bad request).
        Api,
        /// The requested resource does not exist, or a history id has expired.
        NotFound,
        /// Gmail kept refusing requests for exceeding the user's rate limit,
        /// even after backing off.
        RateLimited,
        /// The system keyring was unavailable or refused access.
        Keyring,
    };

    Kind kind;
    /// Already user-presentable (translated where it comes from KStream).
    QString message;
};

template<typename T>
using Result = std::expected<T, Error>;

}
