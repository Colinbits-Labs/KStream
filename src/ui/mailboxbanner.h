// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <KMessageWidget>

#include <optional>

namespace KStream::Ui
{

/// The warning above the mailbox. Each warning names the request that
/// failed, and only that request succeeding hides it again, so warnings
/// from repeated or unrelated requests do not make it slide in and out.
class MailboxBanner : public KMessageWidget
{
    Q_OBJECT

public:
    enum class Source {
        Labels,
        Mailbox,
        Counts,
        Updates,
        /// Archiving, starring and other label changes sent to Gmail.
        Actions,
    };

    explicit MailboxBanner(QWidget *parent = nullptr);

    /// Shows @p text for @p source, replacing any other warning in place.
    /// @p retry, when given, is offered as a button.
    void showWarning(Source source, const QString &text, QAction *retry = nullptr);
    /// Hides the banner if it shows a warning from @p source.
    void clearWarning(Source source);
    /// Hides the banner at once, whatever it shows.
    void reset();

private:
    std::optional<Source> m_source;
    QAction *m_retry = nullptr;
};

}
