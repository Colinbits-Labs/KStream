// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "parse.h"

#include <KMime/Types>

#include <QJsonArray>
#include <QTextDocumentFragment>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace KStream::Gmail
{
namespace
{

/// Header names are case-insensitive and Gmail keeps the sender's spelling.
QString header(const QJsonArray &headers, QLatin1StringView name)
{
    for (const auto &value : headers) {
        const QJsonObject h = value.toObject();
        if (h["name"_L1].toString().compare(name, Qt::CaseInsensitive) == 0) {
            return h["value"_L1].toString();
        }
    }
    return {};
}

/// Gmail has already decoded RFC 2047 words, so headers are parsed as Unicode;
/// KMime handles quoted display names that contain commas.
QList<Mail::Contact> contacts(const QString &value)
{
    QList<Mail::Contact> list;
    const QList<KMime::Types::Mailbox> mailboxes = KMime::Types::Mailbox::listFromUnicodeString(value);
    for (const auto &mailbox : mailboxes) {
        list.append({.name = mailbox.name(), .address = QString::fromUtf8(mailbox.address())});
    }
    return list;
}

}

Mail::Message parseMessage(const QJsonObject &message)
{
    const QJsonObject payload = message["payload"_L1].toObject();
    const QJsonArray headers = payload["headers"_L1].toArray();
    const QList<Mail::Contact> from = contacts(header(headers, "From"_L1));

    QSet<QString> labelIds;
    const QJsonArray labels = message["labelIds"_L1].toArray();
    for (const auto &label : labels) {
        labelIds.insert(label.toString());
    }

    return {
        .id = message["id"_L1].toString(),
        .from = from.value(0),
        .to = contacts(header(headers, "To"_L1)),
        // internalDate is when Gmail received the message, in epoch ms sent as
        // a string; Gmail sorts by it, whereas the Date header is sender-supplied.
        .date = QDateTime::fromMSecsSinceEpoch(message["internalDate"_L1].toString().toLongLong()),
        // Snippets arrive HTML-escaped (&#39;, &amp;).
        .snippet = QTextDocumentFragment::fromHtml(message["snippet"_L1].toString()).toPlainText(),
        .body = {},
        .labelIds = std::move(labelIds),
        // format=metadata has no MIME parts; multipart/mixed is how mail with
        // attachments is almost always structured.
        .hasAttachment = payload["mimeType"_L1].toString() == "multipart/mixed"_L1,
    };
}

Mail::Thread parseThread(const QJsonObject &thread)
{
    Mail::Thread result{.id = thread["id"_L1].toString(), .subject = {}, .messages = {}};
    const QJsonArray messages = thread["messages"_L1].toArray();
    for (const auto &message : messages) {
        result.messages.append(parseMessage(message.toObject()));
    }
    if (!messages.isEmpty()) {
        const QJsonArray headers = messages.first()["payload"_L1]["headers"_L1].toArray();
        result.subject = header(headers, "Subject"_L1);
    }
    return result;
}

QList<Mail::Label> parseUserLabels(const QList<QJsonObject> &labels)
{
    QList<Mail::Label> result;
    for (const auto &label : labels) {
        if (label["type"_L1].toString() == "user"_L1) {
            result.append({
                .id = label["id"_L1].toString(),
                .name = label["name"_L1].toString(),
                .color = QColor::fromString(label["color"_L1]["backgroundColor"_L1].toString()),
            });
        }
    }
    std::ranges::sort(result, [](const Mail::Label &a, const Mail::Label &b) {
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    return result;
}

}
