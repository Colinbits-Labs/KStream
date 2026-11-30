// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "newmailnotifier.h"

#include "mail/labels.h"
#include "threadlistmodel.h"

#include <KLocalizedString>
#include <KNotification>

#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{
namespace
{

namespace L = Mail::Labels;

/// A summary lists this many messages, then says how many more there are.
constexpr qsizetype SummaryLines = 5;

/// The sender and subject of @p message, or empty strings if its thread has
/// not been loaded.
std::pair<QString, QString> describe(const Gmail::HistoryMessage &message, const ThreadListModel &threads)
{
    const Mail::Thread *thread = threads.find(message.threadId);
    if (thread == nullptr) {
        return {};
    }
    const auto loaded = std::ranges::find(thread->messages, message.id, &Mail::Message::id);
    const QString sender = loaded == thread->messages.cend() ? QString() : loaded->from.displayName();
    return {sender, thread->subject};
}

}

QList<Gmail::HistoryMessage> notifiable(const QList<Gmail::HistoryMessage> &arrived)
{
    static const std::array otherCategories{L::CategorySocial, L::CategoryPromotions, L::CategoryUpdates, L::CategoryForums};
    QList<Gmail::HistoryMessage> result;
    for (const Gmail::HistoryMessage &message : arrived) {
        const QStringList &labels = message.labelIds;
        const bool primary = std::ranges::none_of(otherCategories, [&](const QString &category) {
            return labels.contains(category);
        });
        if (labels.contains(L::Inbox) && labels.contains(L::Unread) && !labels.contains(L::Sent) && primary) {
            result.append(message);
        }
    }
    return result;
}

NewMailSummary summarize(const QList<Gmail::HistoryMessage> &messages, const ThreadListModel &threads)
{
    const bool oneThread = std::ranges::all_of(messages, [&](const Gmail::HistoryMessage &message) {
        return message.threadId == messages.constFirst().threadId;
    });
    const QString threadId = oneThread ? messages.constFirst().threadId : QString();

    if (messages.size() == 1) {
        const auto [sender, subject] = describe(messages.constFirst(), threads);
        return {
            .title = sender.isEmpty() ? i18nc("@title notification", "New message") : sender,
            .text = subject,
            .threadId = threadId,
        };
    }

    QStringList lines;
    const QList<Gmail::HistoryMessage> listed = messages.first(std::min(messages.size(), SummaryLines));
    for (const Gmail::HistoryMessage &message : listed) {
        const auto [sender, subject] = describe(message, threads);
        if (!sender.isEmpty() || !subject.isEmpty()) {
            lines.append(i18nc("@info notification line: sender, subject", "%1: %2", sender, subject));
        }
    }
    if (messages.size() > SummaryLines) {
        lines.append(i18ncp("@info notification", "and %1 more", "and %1 more", messages.size() - SummaryLines));
    }
    return {
        .title = i18ncp("@title notification", "%1 new message", "%1 new messages", messages.size()),
        .text = lines.join(u'\n'),
        .threadId = threadId,
    };
}

NewMailNotifier::NewMailNotifier(const ThreadListModel *threads, QObject *parent)
    : QObject(parent)
    , m_threads(threads)
{
}

void NewMailNotifier::notify(const QList<Gmail::HistoryMessage> &arrived)
{
    const QList<Gmail::HistoryMessage> messages = notifiable(arrived);
    if (messages.isEmpty()) {
        return;
    }
    const NewMailSummary summary = summarize(messages, *m_threads);
    // KNotification deletes itself once closed; the parent only covers
    // notifications still open when KStream quits.
    auto *notification = new KNotification(u"newMail"_s, KNotification::CloseOnTimeout, this);
    notification->setTitle(summary.title);
    // Notification text may be rich text, and subjects come from strangers.
    notification->setText(summary.text.toHtmlEscaped());
    notification->setIconName(u"mail-unread"_s);
    KNotificationAction *open = notification->addDefaultAction(i18nc("@action:button notification", "Open"));
    connect(open, &KNotificationAction::activated, this, [this, notification, threadId = summary.threadId] {
        Q_EMIT openRequested(threadId, notification->xdgActivationToken());
    });
    notification->sendEvent();
}

}
