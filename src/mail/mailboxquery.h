// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "thread.h"

#include <QStringList>

namespace KStream::Mail
{

/// A sidebar destination as Gmail defines it: the labels a thread must carry.
/// No labels means All Mail. Spam and trash messages only appear in their own
/// mailboxes; the rest of their thread still appears everywhere else.
struct MailboxQuery {
    QStringList requiredLabels;

    [[nodiscard]] bool matches(const Thread &thread) const;

    bool operator==(const MailboxQuery &) const = default;
};

}
