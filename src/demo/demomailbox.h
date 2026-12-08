// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/outgoing.h"
#include "mail/thread.h"

#include <QList>

namespace KStream::Demo
{

struct Mailbox {
    QString account;
    QList<Mail::Label> labels;
    QList<Mail::Thread> threads;
};

/// A deterministic fake mailbox, newest thread first, with dates relative to
/// @p now so "today" rows always exist. Same @p threadCount, same content.
[[nodiscard]] Mailbox generate(int threadCount, const QDateTime &now);

/// @p thread with @p message added as sent at @p now, the way Gmail would
/// file it, for sending from the demo mailbox, which has no Gmail to ask. An
/// empty @p thread starts a new one.
[[nodiscard]] Mail::Thread withSent(Mail::Thread thread, const Mail::OutgoingMessage &message, const QDateTime &now);
}
