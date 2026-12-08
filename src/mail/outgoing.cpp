// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "outgoing.h"

#include <KEmailAddress>
#include <KMime/Message>

#include <memory>

using namespace Qt::StringLiterals;

namespace KStream::Mail
{
namespace
{

KMime::Types::Mailbox mailbox(const Contact &contact)
{
    KMime::Types::Mailbox mailbox;
    mailbox.setAddress(contact.address.toUtf8());
    mailbox.setName(contact.name);
    return mailbox;
}

void addAddresses(KMime::Headers::Generics::AddressList *header, const QList<Contact> &contacts)
{
    for (const auto &contact : contacts) {
        header->addAddress(mailbox(contact));
    }
}

/// UTF-8 text in quoted-printable, which keeps mostly-ASCII text readable
/// and lines short enough for every mail server on the way.
void setText(KMime::Content *content, const QByteArray &mimeType, const QString &text)
{
    content->contentType()->setMimeType(mimeType);
    content->contentType()->setCharset("utf-8");
    content->contentTransferEncoding()->setEncoding(KMime::Headers::CEquPr);
    content->setBody(text.toUtf8());
}

/// The text of @p message into @p content: one text/plain part, or
/// multipart/alternative when there is HTML too.
void setBody(KMime::Content *content, const OutgoingMessage &message)
{
    if (message.html.isEmpty()) {
        setText(content, "text/plain", message.text);
        return;
    }
    content->contentType()->setMimeType("multipart/alternative");
    content->contentType()->setBoundary(KMime::multiPartBoundary());
    // Plain text first: RFC 2046 orders alternatives from least to most
    // faithful, and readers show the last one they understand.
    for (const auto &[mimeType, text] : {std::pair{QByteArray("text/plain"), message.text}, std::pair{QByteArray("text/html"), message.html}}) {
        auto part = std::make_unique<KMime::Content>();
        setText(part.get(), mimeType, text);
        content->appendContent(std::move(part));
    }
}
}

std::expected<QList<Contact>, AddressError> parseAddresses(const QString &text)
{
    QList<Contact> contacts;
    const QStringList entries = KEmailAddress::splitAddressList(text);
    for (const QString &entry : entries) {
        const QString address = entry.trimmed();
        if (address.isEmpty()) {
            continue;
        }
        if (const auto result = KEmailAddress::isValidAddress(address); result != KEmailAddress::AddressOk) {
            return std::unexpected(AddressError{.address = address, .reason = KEmailAddress::emailParseResultToString(result)});
        }
        Contact contact;
        KEmailAddress::extractEmailAddressAndName(address, contact.address, contact.name);
        contacts.append(contact);
    }
    return contacts;
}

QString formatAddresses(const QList<Contact> &contacts)
{
    QStringList list;
    for (const auto &contact : contacts) {
        list.append(KEmailAddress::normalizedAddress(contact.name, contact.address));
    }
    return list.join(u", "_s);
}

QByteArray toMime(const OutgoingMessage &message)
{
    KMime::Message mime;
    // Headers are created only when used: an empty Cc: is legal but looks broken.
    if (!message.from.address.isEmpty()) {
        mime.from()->addAddress(mailbox(message.from));
    }
    if (!message.to.isEmpty()) {
        addAddresses(mime.to(), message.to);
    }
    if (!message.cc.isEmpty()) {
        addAddresses(mime.cc(), message.cc);
    }
    if (!message.bcc.isEmpty()) {
        addAddresses(mime.bcc(), message.bcc);
    }
    mime.subject()->fromUnicodeString(message.subject);
    mime.date()->setDateTime(QDateTime::currentDateTime());

    if (!message.inReplyTo.isEmpty()) {
        mime.inReplyTo()->appendIdentifier(message.inReplyTo.toLatin1());
    }
    for (const QString &id : message.references) {
        mime.references()->appendIdentifier(id.toLatin1());
    }

    if (message.attachments.isEmpty()) {
        setBody(&mime, message);
    } else {
        mime.contentType()->setMimeType("multipart/mixed");
        mime.contentType()->setBoundary(KMime::multiPartBoundary());
        auto body = std::make_unique<KMime::Content>();
        setBody(body.get(), message);
        mime.appendContent(std::move(body));
        for (const auto &attachment : message.attachments) {
            auto part = std::make_unique<KMime::Content>();
            part->contentType()->setMimeType(attachment.mimeType.toLatin1());
            part->contentType()->setName(attachment.name);
            part->contentDisposition()->setDisposition(KMime::Headers::CDattachment);
            part->contentDisposition()->setFilename(attachment.name);
            part->contentTransferEncoding()->setEncoding(KMime::Headers::CEbase64);
            part->setBody(attachment.data);
            mime.appendContent(std::move(part));
        }
    }
    mime.assemble();
    return mime.encodedContent(KMime::NewlineType::CRLF);
}

}
