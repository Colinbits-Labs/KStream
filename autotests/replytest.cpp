// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mail/reply.h"
#include "mail/labels.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;
namespace L = Mail::Labels;

class ReplyTest : public QObject
{
    Q_OBJECT

private:
    const Mail::Contact m_me{.name = u"Ada Lovelace"_s, .address = u"ada@example.com"_s};
    const Mail::Contact m_bob{.name = u"Bob Example"_s, .address = u"bob@example.org"_s};
    const Mail::Contact m_carol{.name = {}, .address = u"carol@example.org"_s};
    const Mail::Contact m_dan{.name = {}, .address = u"dan@example.org"_s};
    const Mail::Body m_body{.text = u"Lunch at noon?\n> earlier\n"_s, .html = {}, .attachments = {}};

    [[nodiscard]] Mail::Message message(const Mail::Contact &from, const QList<Mail::Contact> &to, const QList<Mail::Contact> &cc) const
    {
        return {
            .id = u"m2"_s,
            .from = from,
            .to = to,
            .cc = cc,
            .replyTo = {},
            .internetMessageId = u"<m2@example.org>"_s,
            .references = {u"<m1@example.org>"_s},
            .date = QDateTime(QDate(2026, 12, 7), QTime(12, 0)),
            .snippet = {},
            .body = {},
            .labelIds = {L::Inbox},
            .hasAttachment = false,
        };
    }

    [[nodiscard]] static Mail::Thread thread(const QList<Mail::Message> &messages)
    {
        return {.id = u"t1"_s, .subject = u"Lunch"_s, .messages = messages};
    }

    [[nodiscard]] static QStringList addresses(const QList<Mail::Contact> &contacts)
    {
        QStringList list;
        for (const auto &contact : contacts) {
            list.append(contact.address);
        }
        return list;
    }

private Q_SLOTS:
    void replyGoesToTheSenderAndThreads()
    {
        const Mail::Message original = message(m_bob, {m_me, m_carol}, {m_dan});
        const auto reply = Mail::respond(thread({original}), original, m_body, Mail::Response::Reply, {m_me.address});
        QCOMPARE(addresses(reply.to), QStringList{m_bob.address});
        QVERIFY(reply.cc.isEmpty());
        QCOMPARE(reply.subject, u"Re: Lunch"_s);
        QCOMPARE(reply.threadId, u"t1"_s);
        QCOMPARE(reply.inReplyTo, u"<m2@example.org>"_s);
        QCOMPARE(reply.references, (QStringList{u"<m1@example.org>"_s, u"<m2@example.org>"_s}));
        QVERIFY(reply.text.startsWith(u"\n\n"_s));
        QVERIFY(reply.text.endsWith(u"Bob Example <bob@example.org> wrote:\n> Lunch at noon?\n>> earlier"_s));
    }

    void replyHonoursReplyTo()
    {
        Mail::Message original = message(m_bob, {m_me}, {});
        original.replyTo = {m_carol};
        const auto reply = Mail::respond(thread({original}), original, m_body, Mail::Response::Reply, {m_me.address});
        QCOMPARE(addresses(reply.to), QStringList{m_carol.address});
    }

    void replyAllLeavesOutTheUser()
    {
        const Mail::Message original = message(m_bob, {m_me, m_carol}, {m_dan, {.name = {}, .address = u"ADA@example.com"_s}});
        const auto reply = Mail::respond(thread({original}), original, m_body, Mail::Response::ReplyAll, {m_me.address});
        QCOMPARE(addresses(reply.to), QStringList{m_bob.address});
        QCOMPARE(addresses(reply.cc), (QStringList{m_carol.address, m_dan.address}));
    }

    void replyToOwnMessageGoesToItsRecipients()
    {
        const Mail::Message original = message(m_me, {m_bob}, {m_carol});
        const auto reply = Mail::respond(thread({original}), original, m_body, Mail::Response::ReplyAll, {m_me.address});
        QCOMPARE(addresses(reply.to), QStringList{m_bob.address});
        QCOMPARE(addresses(reply.cc), QStringList{m_carol.address});
    }

    void subjectIsPrefixedOnce()
    {
        Mail::Thread answered = thread({message(m_bob, {m_me}, {})});
        answered.subject = u"RE: Lunch"_s;
        QCOMPARE(Mail::respond(answered, answered.messages.constFirst(), m_body, Mail::Response::Reply, {}).subject, u"RE: Lunch"_s);
        QCOMPARE(Mail::respond(answered, answered.messages.constFirst(), m_body, Mail::Response::Forward, {}).subject, u"Fwd: RE: Lunch"_s);
    }

    void forwardHasNoRecipientsAndCarriesTheText()
    {
        const Mail::Message original = message(m_bob, {m_me}, {});
        const Mail::Body html{.text = {}, .html = u"<p>Lunch <b>at noon</b>?</p>"_s, .attachments = {}};
        const auto forward = Mail::respond(thread({original}), original, html, Mail::Response::Forward, {m_me.address});
        QVERIFY(forward.to.isEmpty());
        QCOMPARE(forward.subject, u"Fwd: Lunch"_s);
        QVERIFY(forward.text.contains(u"From: Bob Example <bob@example.org>"_s));
        QVERIFY(forward.text.contains(u"Lunch at noon?"_s));
        QCOMPARE(forward.threadId, u"t1"_s);
    }

    void respondedMessageSkipsDrafts()
    {
        Mail::Message draft = message(m_me, {m_bob}, {});
        draft.id = u"draft"_s;
        draft.labelIds = {L::Draft};
        const Mail::Thread withDraft = thread({message(m_bob, {m_me}, {}), draft});
        QCOMPARE(Mail::respondedMessage(withDraft)->id, u"m2"_s);
        QCOMPARE(Mail::respondedMessage(thread({draft})), nullptr);
    }
};

QTEST_GUILESS_MAIN(ReplyTest)
#include "replytest.moc"
