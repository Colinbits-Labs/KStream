// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "demomailbox.h"

#include "mail/labels.h"

#include <KLocalizedString>

#include <QMimeDatabase>
#include <QRandomGenerator>

#include <array>

using namespace Qt::StringLiterals;

namespace KStream::Demo
{
namespace
{

namespace L = Mail::Labels;

const Mail::Contact me{u"Me"_s, u"me@example.com"_s};

struct Template {
    Mail::Contact from;
    QString subject;
    QString body;
    QString category;
    QString userLabel;
    /// The file attached to the thread's first message, if any.
    QString attachment;
};

/// Lists @p name as an attachment; the demo has no contents to download.
QList<Mail::Attachment> attachments(const QString &name, const QString &threadId)
{
    if (name.isEmpty()) {
        return {};
    }
    return {{
        .id = threadId + u"-attachment"_s,
        .name = name,
        .mimeType = QMimeDatabase().mimeTypeForFile(name, QMimeDatabase::MatchExtension).name(),
        .size = 180'000 + static_cast<qint64>(qHash(threadId) % 2'000'000),
    }};
}

/// The HTML part of a sender's first message, for senders that style their mail.
QString styledBody(const QString &address)
{
    if (address != "no-reply@tunewave.example"_L1) {
        return {};
    }
    return u"<div style='background:#f3f0ff;padding:24px;font-family:sans-serif'>"
           u"<div style='max-width:520px;margin:auto;background:#ffffff;border-radius:12px;overflow:hidden'>"
           u"<div style='background:linear-gradient(135deg,#6d4aff,#c04aff);color:#ffffff;padding:28px'>"
           u"<div style='font-size:13px;letter-spacing:2px'>TUNEWAVE</div>"
           u"<div style='font-size:26px;font-weight:bold;margin-top:6px'>Your weekly mixtape</div>"
           u"<div style='opacity:.85;margin-top:4px'>Thirty songs picked for you, updated every Monday.</div></div>"
           u"<table style='width:100%;border-collapse:collapse;color:#2a2440;font-size:14px'>"
           u"<tr><td style='padding:12px 28px;border-bottom:1px solid #eee'>1. Paper Lanterns</td><td style='color:#8a83a3'>The Quiet Hours</td></tr>"
           u"<tr><td style='padding:12px 28px;border-bottom:1px solid #eee'>2. Low Tide Radio</td><td style='color:#8a83a3'>Marigold Sea</td></tr>"
           u"<tr><td style='padding:12px 28px;border-bottom:1px solid #eee'>3. Glasshouse</td><td style='color:#8a83a3'>Nora Vey</td></tr>"
           u"<tr><td style='padding:12px 28px'>4. Northbound</td><td style='color:#8a83a3'>Sundial Club</td></tr></table>"
           u"<div style='padding:20px 28px 28px'><a href='https://tunewave.example/mixtape' "
           u"style='background:#6d4aff;color:#ffffff;padding:10px 20px;border-radius:20px;text-decoration:none'>Listen now</a></div>"
           u"</div></div>"_s;
}

// Function-local so the QStrings are built on first use, not at static init.
const QList<Template> &templates()
{
    static const QList<Template> list{
        {{u"Priya Raman"_s, u"priya@example.com"_s},
         u"Design review for the sync engine"_s,
         u"Hi,\n\nI went through the history.list proposal. The main open question is how we recover when the start history id has expired: a full resync is "
         u"expensive on large mailboxes, so can we page through messages.list newest first and let the UI fill in as we go?\n\nCould we go over it "
         u"Thursday?\n\nPriya"_s,
         L::CategoryPersonal,
         u"Label_work"_s,
         u"sync-engine-design.pdf"_s},
        {{u"Marcus Feld"_s, u"marcus@example.com"_s},
         u"Lunch on Friday?"_s,
         u"There's a new ramen place two blocks from the office. Friday at noon work for you?\n\nM"_s,
         L::CategoryPersonal,
         {},
         {}},
        {{u"CodeForge"_s, u"notifications@codeforge.example"_s},
         u"[kstream] CI passed on main"_s,
         u"All checks have passed for the latest commit on main.\n\nbuild (arch): success\nlint: success\ntests (asan): success"_s,
         L::CategoryUpdates,
         {},
         {}},
        {{u"Alder Air"_s, u"no-reply@alderair.example"_s},
         u"Your trip to Lisbon: boarding passes"_s,
         u"Your boarding passes are attached. Check-in closes 45 minutes before departure.\n\nFlight AA 2041, seat 14C."_s,
         L::CategoryUpdates,
         u"Label_travel"_s,
         u"Boarding passes.pdf"_s},
        {{u"Northwind Hardware"_s, u"orders@northwind.example"_s},
         u"Receipt for order #48213"_s,
         u"Thanks for your order.\n\n1x USB-C dock         $129.00\n1x 2m cable           $14.00\n\nTotal: $143.00"_s,
         L::CategoryUpdates,
         u"Label_receipts"_s,
         u"Order 20417.pdf"_s},
        {{u"Sam Okafor"_s, u"sam@example.com"_s},
         u"Photos from the weekend"_s,
         u"Finally pulled them off the camera. The lake ones came out great, I'll send the full set tonight."_s,
         L::CategoryPersonal,
         u"Label_family"_s,
         u"Weekend photos.zip"_s},
        {{u"KDE Community"_s, u"announce@kde.example"_s},
         u"Plasma 6.6 released"_s,
         u"Today KDE announces Plasma 6.6, with improvements to the Wayland session, the overview and accessibility."_s,
         L::CategoryForums,
         {},
         {}},
        {{u"Lena Hoffmann"_s, u"lena@example.com"_s},
         u"Re: Quarterly planning doc"_s,
         u"I left comments on the roadmap section. Mostly about sequencing: I'd move offline mode ahead of the composer."_s,
         L::CategoryPersonal,
         u"Label_work"_s,
         {}},
        {{u"Tunewave"_s, u"no-reply@tunewave.example"_s},
         u"Your weekly mixtape is ready"_s,
         u"Thirty songs picked for you, updated every Monday."_s,
         L::CategoryPromotions,
         {},
         {}},
        {{u"Bank of the Hills"_s, u"alerts@hillsbank.example"_s},
         u"Your statement is available"_s,
         u"Your November statement is now available in online banking."_s,
         L::CategoryUpdates,
         u"Label_receipts"_s,
         {}},
        {{u"Dana Whitfield"_s, u"dana@example.com"_s},
         u"Can you review my PR?"_s,
         u"It's the label sidebar refactor. Small, but it touches the model, so another pair of eyes would help."_s,
         L::CategoryPersonal,
         u"Label_work"_s,
         {}},
        {{u"Gatherly"_s, u"info@gatherly.example"_s},
         u"New event: Go & Rust night"_s,
         u"A new event was posted in Systems Programmers. 42 people are going."_s,
         L::CategorySocial,
         {},
         {}},
        {{u"Outdoor Co."_s, u"deals@outdoor.example"_s},
         u"Winter sale: 30% off jackets"_s,
         u"This weekend only. Free shipping on orders over $50."_s,
         L::CategoryPromotions,
         {},
         {}},
        {{u"Mom"_s, u"mom@example.com"_s},
         u"Thanksgiving plans"_s,
         u"Are you bringing the pie again this year? Let me know when you're arriving."_s,
         L::CategoryPersonal,
         u"Label_family"_s,
         {}},
        {{u"Tracklist"_s, u"notifications@tracklist.example"_s},
         u"KS-112 assigned to you: Thread list jumps on sync"_s,
         u"Dana assigned KS-112 to you.\n\nThe selection moves when a sync inserts threads above the current one."_s,
         L::CategoryUpdates,
         u"Label_tickets"_s,
         {}},
        {{u"Prize Desk"_s, u"winner@prize.example"_s},
         u"You have been selected!!!"_s,
         u"Claim your reward today by confirming your details."_s,
         L::CategoryPromotions,
         {},
         {}},
    };
    return list;
}

const std::array replies{
    u"Sounds good to me."_s,
    u"Thanks, that makes sense. I'll take a look this afternoon."_s,
    u"Works for me. Let's do it."_s,
    u"Can we push this to next week? This one is busy."_s,
};

QString snippetOf(const QString &body)
{
    QString text = body.simplified();
    constexpr int maxSnippet = 140;
    if (text.size() > maxSnippet) {
        text = text.left(maxSnippet) + u'…';
    }
    return text;
}

}

Mailbox generate(int threadCount, const QDateTime &now)
{
    // Fixed seed: screenshots and tests need the same mailbox on every run.
    QRandomGenerator rng(20261129);
    const auto &tmpl = templates();

    Mailbox box;
    box.account = me.address;
    box.labels = {
        {.id = u"Label_family"_s, .name = u"Family"_s, .color = QColor(u"#a479e2"_s)},
        {.id = u"Label_receipts"_s, .name = u"Receipts"_s, .color = {}},
        // "Trips" is not a label itself, so it shows only as a folder.
        {.id = u"Label_travel"_s, .name = u"Trips/Lisbon"_s, .color = QColor(u"#ffad47"_s)},
        {.id = u"Label_work"_s, .name = u"Work"_s, .color = QColor(u"#4a86e8"_s)},
        {.id = u"Label_tickets"_s, .name = u"Work/Tickets"_s, .color = QColor(u"#16a766"_s)},
    };

    QDateTime when = now;
    for (int i = 0; i < threadCount; ++i) {
        const Template &t = tmpl.at(rng.bounded(tmpl.size()));
        // Tight spacing first so the top of the list spans today and yesterday.
        when = when.addSecs(-static_cast<qint64>(i < 12 ? rng.bounded(900, 5400) : rng.bounded(3600, 86400)));

        Mail::Thread thread;
        thread.id = u"thread-%1"_s.arg(i);
        thread.subject = t.subject;

        const bool conversational = t.category == L::CategoryPersonal;
        const int messageCount = conversational ? rng.bounded(1, 5) : 1;
        const bool unread = rng.bounded(100) < (i < 30 ? 45 : 6);
        // Labels the whole conversation shares; Gmail stores them on each message.
        QSet<QString> shared{t.category};
        if (!t.userLabel.isEmpty()) {
            shared.insert(t.userLabel);
        }
        if (rng.bounded(100) < 9) {
            shared.insert(L::Starred);
        }
        if (t.subject.endsWith(u"!!!"_s)) {
            shared.insert(L::Spam);
        } else if (rng.bounded(100) < 3) {
            shared.insert(L::Trash);
        } else if (i < 40 || rng.bounded(100) < 35) {
            shared.insert(L::Inbox);
        }
        QDateTime at = when.addSecs(-static_cast<qint64>(messageCount) * 1800);
        for (int m = 0; m < messageCount; ++m) {
            const bool fromMe = m % 2 == 1;
            const QString body = m == 0 ? t.body : replies.at(rng.bounded(static_cast<int>(replies.size())));
            at = at.addSecs(1800);
            QSet<QString> labels = shared;
            if (fromMe) {
                labels.insert(L::Sent);
            }
            if (unread && m == messageCount - 1) {
                labels.insert(L::Unread);
            }
            const QString id = u"%1-m%2"_s.arg(thread.id).arg(m);
            QStringList references;
            for (const auto &earlier : std::as_const(thread.messages)) {
                references.append(earlier.internetMessageId);
            }
            thread.messages.append({
                .id = id,
                .from = fromMe ? me : t.from,
                .to = {fromMe ? t.from : me},
                .cc = {},
                .replyTo = {},
                .internetMessageId = u"<%1@demo.example>"_s.arg(id),
                .references = references,
                .date = at,
                .snippet = snippetOf(body),
                .body = Mail::Body{.text = body,
                                   .html = m == 0 ? styledBody(t.from.address) : QString(),
                                   .attachments = m == 0 ? attachments(t.attachment, thread.id) : QList<Mail::Attachment>()},
                .labelIds = std::move(labels),
                .hasAttachment = !t.attachment.isEmpty() && m == 0,
            });
        }
        box.threads.append(std::move(thread));
    }
    return box;
}

Mail::Thread withSent(Mail::Thread thread, const Mail::OutgoingMessage &message, const QDateTime &now)
{
    const QString id = u"demo-sent-%1"_s.arg(now.toMSecsSinceEpoch());
    if (thread.id.isEmpty()) {
        thread.id = id;
        thread.subject = message.subject;
    }
    thread.messages.append({
        .id = id,
        .from = {.name = i18nc("@item sender of the user's own message", "me"), .address = {}},
        .to = message.to,
        .cc = message.cc,
        .replyTo = {},
        .internetMessageId = u"<%1@demo.example>"_s.arg(id),
        .references = message.references,
        .date = now,
        .snippet = message.text.simplified().left(200),
        .body = Mail::Body{.text = message.text, .html = message.html, .attachments = {}},
        .labelIds = {Mail::Labels::Sent},
        .hasAttachment = false,
    });
    return thread;
}
}
