// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "thread.h"

#include <QByteArray>
#include <QList>
#include <QString>

#include <expected>

namespace KStream::Mail
{

/// A recipient that is not a usable email address, and why.
struct AddressError {
    QString address;
    QString reason;
};

/// Parses a recipient field as typed: comma-separated addresses, each bare or
/// with a display name ("Ada Lovelace <ada@example.com>"). Fails on the first
/// entry that is not an address.
[[nodiscard]] std::expected<QList<Contact>, AddressError> parseAddresses(const QString &text);

/// A file sent along with a message.
struct OutgoingAttachment {
    QString name;
    QString mimeType;
    QByteArray data;
};

/// @p contacts as a recipient field shows them: "Ada <ada@example.com>, …",
/// with names quoted where they need it. parseAddresses() reads it back.
[[nodiscard]] QString formatAddresses(const QList<Contact> &contacts);

/// A new message, as written in the composer.
struct OutgoingMessage {
    /// Empty lets Gmail fill in the account's address and the name set in Gmail.
    Contact from;
    QList<Contact> to;
    QList<Contact> cc;
    QList<Contact> bcc;
    QString subject;
    QString text;
    /// The same content as text, formatted; empty for plain-text mail.
    QString html;
    QList<OutgoingAttachment> attachments;
    /// The Gmail thread a reply or forward belongs in; empty for a new one.
    QString threadId;
    /// The Message-ID answered, which other mail clients thread by.
    QString inReplyTo;
    /// The Message-IDs of the conversation so far, oldest first.
    QStringList references;
};

/// The message as RFC 5322 bytes, for messages.send. Bcc is kept: Gmail
/// delivers to it and strips it from the copies recipients get.
[[nodiscard]] QByteArray toMime(const OutgoingMessage &message);

}
