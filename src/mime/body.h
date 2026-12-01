// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/thread.h"

#include <QByteArray>

namespace KStream::Mime
{

/// The first HTML and first plain-text part of an RFC 822 message, decoded
/// from their transfer encoding and charset. Attachments are skipped, even
/// when they are text.
[[nodiscard]] Mail::Body parseBody(const QByteArray &rfc822);

}
