// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

/// The user's choices about loading images from the web in mail: for every
/// message, or only for senders they trust. Kept in KConfig.
namespace KStream::Ui::RemoteImages
{

[[nodiscard]] bool loadAutomatically();
void setLoadAutomatically(bool load);

/// Whether mail from @p address may load remote images without asking.
[[nodiscard]] bool allowedFrom(const QString &address);
void trustSender(const QString &address);

}
