// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mailboxquery.h"

#include "labels.h"

#include <algorithm>
#include <array>

namespace KStream::Mail
{

bool MailboxQuery::matches(const Thread &thread) const
{
    // Like Gmail, a trashed or spam message only hides itself: the rest of its
    // conversation still shows up in the Inbox and other mailboxes.
    const auto visible = [&](const Message &message) {
        return std::ranges::none_of(std::array{Labels::Spam, Labels::Trash}, [&](const QString &hidden) {
            return message.hasLabel(hidden) && !requiredLabels.contains(hidden);
        });
    };
    QSet<QString> labels;
    bool anyVisible = false;
    for (const Message &message : thread.messages) {
        if (visible(message)) {
            labels.unite(message.labelIds);
            anyVisible = true;
        }
    }
    return anyVisible && std::ranges::all_of(requiredLabels, [&](const QString &label) {
               return labels.contains(label);
           });
}

}
