// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "quote.h"

#include <QRegularExpression>
#include <QStringList>

using namespace Qt::StringLiterals;

namespace KStream::Mail
{
namespace
{

bool isBlank(const QString &line)
{
    return line.trimmed().isEmpty();
}

bool isQuoted(const QString &line)
{
    return line.trimmed().startsWith(u'>');
}

}

QuoteSplit splitQuote(const QString &text)
{
    const QStringList lines = text.split(u'\n');
    qsizetype start = -1;
    qsizetype line = lines.size() - 1;
    for (; line >= 0; --line) {
        if (isBlank(lines.at(line))) {
            continue;
        }
        if (!isQuoted(lines.at(line))) {
            break;
        }
        start = line;
    }
    if (start < 0) {
        return {.text = text, .quote = {}};
    }
    // The attribution, which mail clients often wrap so that "wrote:" ends
    // up alone on the next line.
    if (line >= 0 && lines.at(line).trimmed().endsWith(u':')) {
        start = line;
        if (!lines.at(line).trimmed().contains(u' ') && line > 0 && !isBlank(lines.at(line - 1))) {
            start = line - 1;
        }
    }
    QString own = lines.mid(0, start).join(u'\n');
    while (!own.isEmpty() && own.back().isSpace()) {
        own.chop(1);
    }
    if (own.isEmpty()) {
        return {.text = text, .quote = {}};
    }
    return {.text = own, .quote = lines.mid(start).join(u'\n')};
}

qsizetype quoteStart(const QString &html)
{
    // Gmail: <div class="gmail_quote">; Apple Mail and Thunderbird:
    // <blockquote type="cite">; Outlook: the reply header divRplyFwdMsg,
    // after an optional appendonsend marker.
    static const QRegularExpression marker(
        uR"(<div\b[^>]*\bclass\s*=\s*["'][^"']*\bgmail_quote\b|<blockquote\b[^>]*\btype\s*=\s*["']?cite|<div\b[^>]*\bid\s*=\s*["']?(?:appendonsend|divRplyFwdMsg)\b)"_s,
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = marker.match(html);
    if (!match.hasMatch()) {
        return -1;
    }
    const qsizetype start = match.capturedStart();
    // Gmail marks a forward up like a reply; collapsing it would hide the
    // message that was forwarded.
    static const QRegularExpression forwarded(u"-{5,}\\s*Forwarded message|Begin forwarded message"_s, QRegularExpression::CaseInsensitiveOption);
    if (forwarded.match(html.mid(start, 1000)).hasMatch()) {
        return -1;
    }
    // Whether anything shows above it: no text, no quote to fold away.
    static const QRegularExpression hidden(uR"(<(head|style|script|title)\b[^>]*>.*?</\1\s*>|<!--.*?-->)"_s,
                                           QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tags(u"<[^>]*>|&nbsp;"_s);
    if (QString(html.left(start)).remove(hidden).remove(tags).trimmed().isEmpty()) {
        return -1;
    }
    return start;
}

}
