// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "thread.h"

#include <algorithm>

namespace KStream::Mail
{

QSet<QString> Thread::labelIds() const
{
    QSet<QString> labels;
    for (const auto &message : messages) {
        labels.unite(message.labelIds);
    }
    return labels;
}

bool Thread::hasLabel(const QString &labelId) const
{
    return std::ranges::any_of(messages, [&](const Message &message) {
        return message.hasLabel(labelId);
    });
}

bool Thread::hasAttachment() const
{
    return std::ranges::any_of(messages, &Message::hasAttachment);
}

QStringList Thread::senders() const
{
    QStringList names;
    for (const auto &message : messages) {
        const QString name = message.from.displayName();
        if (!names.contains(name)) {
            names.append(name);
        }
    }
    return names;
}

}
