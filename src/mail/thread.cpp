// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "thread.h"

namespace KStream::Mail
{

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
