// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDateTime>
#include <QList>
#include <QSet>
#include <QString>

namespace KStream::Mail
{

struct Contact {
    QString name;
    QString address;

    /// The name if Gmail has one, else the address; what a list row shows.
    [[nodiscard]] QString displayName() const
    {
        return name.isEmpty() ? address : name;
    }
};

struct Message {
    QString id;
    Contact from;
    QList<Contact> to;
    QDateTime date;
    QString snippet;
    QString body;
    bool unread = false;
};

/// A user-created Gmail label. System labels are the ids in labels.h.
struct Label {
    QString id;
    QString name;
};

/// A Gmail conversation. Like the API, thread state is the union of its
/// messages' labels: a thread is unread while any message carries UNREAD.
struct Thread {
    QString id;
    QString subject;
    QList<Message> messages;
    QSet<QString> labelIds;
    bool hasAttachment = false;

    [[nodiscard]] bool hasLabel(const QString &labelId) const
    {
        return labelIds.contains(labelId);
    }

    [[nodiscard]] QDateTime lastDate() const
    {
        return messages.isEmpty() ? QDateTime() : messages.constLast().date;
    }

    [[nodiscard]] QString snippet() const
    {
        return messages.isEmpty() ? QString() : messages.constLast().snippet;
    }

    /// Senders in conversation order without repeats, as Gmail's list shows them.
    [[nodiscard]] QStringList senders() const;
};

}
