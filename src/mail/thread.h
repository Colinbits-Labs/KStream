// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QColor>
#include <QDateTime>
#include <QList>
#include <QSet>
#include <QString>

#include <optional>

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

/// A file attached to a message. Its contents stay on Gmail until the user
/// opens or saves it.
struct Attachment {
    /// Gmail's attachment id, for messages.attachments.get.
    QString id;
    QString name;
    QString mimeType;
    qint64 size = 0;
};

/// What a message says, from its MIME parts. Either text part may be empty.
struct Body {
    QString text;
    QString html;
    QList<Attachment> attachments;
};

struct Message {
    QString id;
    Contact from;
    QList<Contact> to;
    QList<Contact> cc;
    /// Where the sender asked replies to go instead of From; usually empty.
    QList<Contact> replyTo;
    /// The RFC 5322 Message-ID with its angle brackets, which replies cite.
    QString internetMessageId;
    /// The References header's ids, oldest first, for threading replies.
    QStringList references;
    QDateTime date;
    QString snippet;
    /// Missing until downloaded: threads load as metadata without MIME parts.
    std::optional<Body> body;
    QSet<QString> labelIds;
    bool hasAttachment = false;

    [[nodiscard]] bool hasLabel(const QString &labelId) const
    {
        return labelIds.contains(labelId);
    }
};

/// A user-created Gmail label. System labels are the ids in labels.h.
struct Label {
    QString id;
    /// The full name; a "/" nests the label under the one named before it.
    QString name;
    /// The background colour picked in Gmail; invalid when none was picked.
    QColor color;
};

/// Labels added to and removed from one message, as history.list reports them.
struct LabelChange {
    QString threadId;
    QString messageId;
    QStringList add;
    QStringList remove;
};

/// How many threads carry a label, as Gmail counts them across the mailbox.
struct LabelCounts {
    int threadsTotal = 0;
    int threadsUnread = 0;

    bool operator==(const LabelCounts &) const = default;
};

/// A Gmail conversation. Gmail labels messages, not threads: a thread's
/// labels are the union of its messages', so it is unread while any message
/// carries UNREAD and in the Inbox while any message carries INBOX.
struct Thread {
    QString id;
    QString subject;
    QList<Message> messages;

    [[nodiscard]] QSet<QString> labelIds() const;
    [[nodiscard]] bool hasLabel(const QString &labelId) const;
    [[nodiscard]] bool hasAttachment() const;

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
