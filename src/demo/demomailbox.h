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

/// The thread Gmail would file @p message in when sent at @p now, for
/// sending from the demo mailbox, which has no Gmail to ask.
[[nodiscard]] Mail::Thread sentThread(const Mail::OutgoingMessage &message, const QDateTime &now);
}
