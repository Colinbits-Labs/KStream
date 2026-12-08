// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "outgoing.h"
#include "thread.h"

#include <QStringList>

namespace KStream::Mail
{

enum class Response {
    Reply,
    ReplyAll,
    Forward,
};

/// The message to answer in @p thread: the newest one that is not a draft,
/// or null when there is none.
[[nodiscard]] const Message *respondedMessage(const Thread &thread);

/// A new message that answers or forwards @p original, a message of
/// @p thread whose text is @p body, the way Gmail writes one: recipients,
/// "Re:"/"Fwd:" subject, the original quoted below an empty first line, and
/// the headers that thread it in Gmail and other clients. @p ownAddresses are
/// the user's, which Reply All leaves out. Forwarded attachments are not
/// included: their contents have to be downloaded first.
[[nodiscard]] OutgoingMessage respond(const Thread &thread, const Message &original, const Body &body, Response response, const QStringList &ownAddresses);

}
