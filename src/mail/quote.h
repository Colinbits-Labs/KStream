// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

namespace KStream::Mail
{

/// A plain-text message cut where the quoted history at its end begins.
struct QuoteSplit {
    QString text;
    /// The attribution line ("On …, Ada wrote:") and the quoted lines after
    /// it; empty when the message does not end in a quote.
    QString quote;
};

/// Splits off the quote a reply ends with, as Gmail collapses it. Quotes
/// with the user's own text after them (inline replies) stay, and so does a
/// message that is nothing but a quote.
[[nodiscard]] QuoteSplit splitQuote(const QString &text);

/// Where the quoted history in @p html begins: the opening tag that Gmail,
/// Apple Mail, Thunderbird or Outlook put around a reply's quote. -1 when
/// there is none, when the message is nothing but the quote, or when it is a
/// forward, whose quoted message is the point of it.
[[nodiscard]] qsizetype quoteStart(const QString &html);

}
