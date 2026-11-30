// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mailboxquery.h"

#include "labels.h"

#include <algorithm>

namespace KStream::Mail
{

bool MailboxQuery::matches(const Thread &thread) const
{
    for (const auto &hidden : {Labels::Spam, Labels::Trash}) {
        if (thread.hasLabel(hidden) && !requiredLabels.contains(hidden)) {
            return false;
        }
    }
    return std::ranges::all_of(requiredLabels, [&](const QString &label) {
        return thread.hasLabel(label);
    });
}

}
