// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "outgoing.h"

#include <KEmailAddress>
#include <KMime/Message>

#include <memory>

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

    if (message.html.isEmpty()) {
        setText(&mime, "text/plain", message.text);
    } else {
        mime.contentType()->setMimeType("multipart/alternative");
        mime.contentType()->setBoundary(KMime::multiPartBoundary());
        // Plain text first: RFC 2046 orders alternatives from least to most
        // faithful, and readers show the last one they understand.
        for (const auto &[mimeType, text] : {std::pair{QByteArray("text/plain"), message.text}, std::pair{QByteArray("text/html"), message.html}}) {
            auto part = std::make_unique<KMime::Content>();
            setText(part.get(), mimeType, text);
            mime.appendContent(std::move(part));
        }
    }
    mime.assemble();
    return mime.encodedContent(KMime::NewlineType::CRLF);
}

}
