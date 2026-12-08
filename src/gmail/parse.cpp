// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "parse.h"

#include <KMime/Types>

#include <QJsonArray>
#include <QRegularExpression>
#include <QStringDecoder>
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

/// A text part's bytes in its declared charset. Gmail undoes the transfer
/// encoding (base64, quoted-printable) but leaves the charset alone.
QString decodedText(const QJsonObject &part)
{
    const QByteArray bytes = QByteArray::fromBase64(part["body"_L1]["data"_L1].toString().toLatin1(), QByteArray::Base64UrlEncoding);
    static const QRegularExpression charsetParameter(uR"(charset\s*=\s*"?([^";\s]+))"_s, QRegularExpression::CaseInsensitiveOption);
    const QString charset = charsetParameter.match(header(part["headers"_L1].toArray(), "Content-Type"_L1)).captured(1);
    // RFC 2045 says us-ascii when undeclared; UTF-8 reads that the same and
    // copes with the senders who send UTF-8 without saying so.
    QStringDecoder decoder(charset.isEmpty() ? "UTF-8" : charset.toLatin1().constData());
    if (!decoder.isValid()) {
        decoder = QStringDecoder(QStringDecoder::Utf8);
    }
    return decoder.decode(bytes);
}

/// A message's parts as found, before inline images are told apart from
/// attachments, which needs the whole HTML.
struct Parts {
    Mail::Body body;
    /// Each attachment's Content-ID, empty if it has none.
    QStringList contentIds;
};

void collect(const QJsonObject &part, Parts &parts)
{
    const QString mimeType = part["mimeType"_L1].toString().toLower();
    if (mimeType.startsWith("multipart/"_L1)) {
        const QJsonArray children = part["parts"_L1].toArray();
        for (const auto &child : children) {
            collect(child.toObject(), parts);
        }
        return;
    }
    const QJsonArray headers = part["headers"_L1].toArray();
    const QString filename = part["filename"_L1].toString();
    const bool attached = header(headers, "Content-Disposition"_L1).trimmed().startsWith("attachment"_L1, Qt::CaseInsensitive);
    // A part without a Content-Type is text/plain (RFC 2045, section 5.2).
    const bool plain = mimeType.isEmpty() || mimeType == "text/plain"_L1;
    const bool html = mimeType == "text/html"_L1;
    if (filename.isEmpty() && !attached && (plain || html)) {
        if (plain && parts.body.text.isEmpty()) {
            parts.body.text = decodedText(part);
        } else if (html && parts.body.html.isEmpty()) {
            parts.body.html = decodedText(part);
        }
        return;
    }
    parts.body.attachments.append({
        .id = part["body"_L1]["attachmentId"_L1].toString(),
        .name = filename,
        .mimeType = mimeType,
        .size = part["body"_L1]["size"_L1].toInteger(),
    });
    // Content-ID: <map@example>, referenced from HTML as cid:map@example.
    parts.contentIds.append(attached ? QString() : header(headers, "Content-ID"_L1).trimmed().remove(u'<').remove(u'>'));
}

}

Mail::Body parseBody(const QJsonObject &message)
{
    Parts parts;
    collect(message["payload"_L1].toObject(), parts);
    // As in Gmail, a part is shown in place only if the HTML refers to it;
    // Apple Mail and Outlook send ordinary files inline with a Content-ID too.
    Mail::Body &body = parts.body;
    for (qsizetype i = body.attachments.size() - 1; i >= 0; --i) {
        const QString &contentId = parts.contentIds.at(i);
        if (!contentId.isEmpty() && body.html.contains(u"cid:"_s + contentId, Qt::CaseInsensitive)) {
            body.attachments.removeAt(i);
        }
    }
    return body;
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
        .cc = contacts(header(headers, "Cc"_L1)),
        .replyTo = contacts(header(headers, "Reply-To"_L1)),
        .internetMessageId = header(headers, "Message-ID"_L1).trimmed(),
        .references = header(headers, "References"_L1).split(u' ', Qt::SkipEmptyParts),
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
