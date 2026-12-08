// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "reply.h"

#include "labels.h"

#include <KLocalizedString>

#include <QLocale>
#include <QTextDocumentFragment>

#include <ranges>

using namespace Qt::StringLiterals;

namespace KStream::Mail
{
namespace
{

/// "Re: " in front, unless it is there already. These prefixes are not
/// translated: other mail clients match them to recognise replies.
QString prefixed(const QString &subject, const QString &prefix, const QStringList &existing)
{
    const bool present = std::ranges::any_of(existing, [&subject](const QString &p) {
        return subject.startsWith(p, Qt::CaseInsensitive);
    });
    return present ? subject : prefix + subject;
}

bool isOwn(const Contact &contact, const QStringList &ownAddresses)
{
    return ownAddresses.contains(contact.address, Qt::CaseInsensitive);
}

QString plainText(const Body &body)
{
    QString text = body.text.isEmpty() ? QTextDocumentFragment::fromHtml(body.html).toPlainText() : body.text;
    // A trailing newline would quote as an empty "> " line.
    while (!text.isEmpty() && text.back().isSpace()) {
        text.chop(1);
    }
    return text;
}

QString when(const QDateTime &date)
{
    const QLocale locale;
    return i18nc("@info date and time a message was sent, as in “Sunday, 29 November 2026 at 08:00”",
                 "%1 at %2",
                 locale.toString(date.date(), QLocale::LongFormat),
                 locale.toString(date.time(), QLocale::ShortFormat));
}

QString quoted(const QString &text)
{
    QStringList lines = text.split(u'\n');
    for (QString &line : lines) {
        // A quote inside a quote nests without a space, as mail clients expect.
        line.prepend(line.startsWith(u'>') ? u">"_s : u"> "_s);
    }
    return lines.join(u'\n');
}

/// Adds the contacts of @p from to @p into, skipping the user and anyone
/// already there.
void addRecipients(QList<Contact> &into, const QList<Contact> &from, const QStringList &ownAddresses, const QList<Contact> &skip)
{
    for (const auto &contact : from) {
        const auto same = [&contact](const Contact &other) {
            return other.address.compare(contact.address, Qt::CaseInsensitive) == 0;
        };
        if (isOwn(contact, ownAddresses) || std::ranges::any_of(into, same) || std::ranges::any_of(skip, same)) {
            continue;
        }
        into.append(contact);
    }
}

}

const Message *respondedMessage(const Thread &thread)
{
    for (const auto &message : std::views::reverse(thread.messages)) {
        if (!message.hasLabel(Labels::Draft)) {
            return &message;
        }
    }
    return nullptr;
}

OutgoingMessage respond(const Thread &thread, const Message &original, const Body &body, Response response, const QStringList &ownAddresses)
{
    OutgoingMessage message;
    message.threadId = thread.id;
    // Gmail keeps forwards in the conversation too, so they cite it as well.
    message.inReplyTo = original.internetMessageId;
    message.references = original.references;
    if (!original.internetMessageId.isEmpty()) {
        message.references.append(original.internetMessageId);
    }
    const QString date = when(original.date);

    if (response == Response::Forward) {
        message.subject = prefixed(thread.subject, u"Fwd: "_s, {u"Fwd:"_s, u"Fw:"_s});
        const QString header = i18nc("@info forwarded message header; keep the line breaks",
                                     "---------- Forwarded message ---------\nFrom: %1\nDate: %2\nSubject: %3\nTo: %4",
                                     formatAddresses({original.from}),
                                     date,
                                     thread.subject,
                                     formatAddresses(original.to));
        message.text = u"\n\n"_s + header + u"\n\n"_s + plainText(body);
        return message;
    }

    message.subject = prefixed(thread.subject, u"Re: "_s, {u"Re:"_s});
    // Answering one's own message continues the conversation with the
    // people it went to, as Gmail does.
    const bool fromMe = isOwn(original.from, ownAddresses);
    if (fromMe) {
        message.to = original.to;
    } else {
        message.to = original.replyTo.isEmpty() ? QList<Contact>{original.from} : original.replyTo;
    }
    if (response == Response::ReplyAll) {
        if (!fromMe) {
            addRecipients(message.cc, original.to, ownAddresses, message.to);
        }
        addRecipients(message.cc, original.cc, ownAddresses, message.to);
    }
    const QString attribution = i18nc("@info reply attribution, %1 is a date, %2 the sender", "On %1, %2 wrote:", date, formatAddresses({original.from}));
    message.text = u"\n\n"_s + attribution + u'\n' + quoted(plainText(body));
    return message;
}

}
