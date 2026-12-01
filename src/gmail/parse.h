// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/thread.h"

#include <QJsonObject>
#include <QList>

/// Turns Gmail REST resources into Mail types. Callers keep the raw JSON so a
/// cache can store it verbatim and parse it again on read.
namespace KStream::Gmail
{

/// A Message resource fetched with format=metadata.
[[nodiscard]] Mail::Message parseMessage(const QJsonObject &message);

/// The readable parts of a Message resource fetched with format=full: the
/// first plain-text and HTML parts, and the attachments, which Gmail leaves
/// out of the resource.
[[nodiscard]] Mail::Body parseBody(const QJsonObject &message);

/// A Thread resource fetched with format=metadata; messages stay in Gmail's
/// oldest-first order.
[[nodiscard]] Mail::Thread parseThread(const QJsonObject &thread);

/// The user-created labels among labels.list results, sorted by name. System
/// labels are fixed and live in mail/labels.h.
[[nodiscard]] QList<Mail::Label> parseUserLabels(const QList<QJsonObject> &labels);

}
