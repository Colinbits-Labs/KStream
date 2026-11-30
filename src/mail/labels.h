// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>

/// Gmail system label ids, exactly as the REST API spells them.
namespace KStream::Mail::Labels
{
using namespace Qt::StringLiterals;

inline const QString Inbox = u"INBOX"_s;
inline const QString Starred = u"STARRED"_s;
inline const QString Unread = u"UNREAD"_s;
inline const QString Important = u"IMPORTANT"_s;
inline const QString Sent = u"SENT"_s;
inline const QString Draft = u"DRAFT"_s;
inline const QString Spam = u"SPAM"_s;
inline const QString Trash = u"TRASH"_s;
inline const QString CategoryPersonal = u"CATEGORY_PERSONAL"_s;
inline const QString CategorySocial = u"CATEGORY_SOCIAL"_s;
inline const QString CategoryPromotions = u"CATEGORY_PROMOTIONS"_s;
inline const QString CategoryUpdates = u"CATEGORY_UPDATES"_s;
inline const QString CategoryForums = u"CATEGORY_FORUMS"_s;
}
