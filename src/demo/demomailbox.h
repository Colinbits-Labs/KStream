#pragma once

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

}
