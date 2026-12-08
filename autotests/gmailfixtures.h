// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <KMime/Message>
#include <KMime/Util>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

#include <memory>

/// A hand-written file from autotests/data/, with fictional people and
/// .example addresses.
inline QByteArray fixture(const QString &name)
{
    QFile file(QFINDTESTDATA(QStringLiteral("data/") + name));
    if (!file.open(QIODevice::ReadOnly)) {
        qFatal("missing fixture %s", qPrintable(name));
    }
    return file.readAll();
}

/// A Gmail API response fixture, in the API's exact shape.
inline QJsonObject gmailFixture(const QString &name)
{
    return QJsonDocument::fromJson(fixture(name)).object();
}

/// @p bytes, a message as sent over the wire, parsed back.
inline std::unique_ptr<const KMime::Message> parseMime(const QByteArray &bytes)
{
    auto message = std::make_unique<KMime::Message>();
    // KMime parses LF line ends; the wire format uses CRLF.
    message->setContent(KMime::CRLFtoLF(bytes));
    message->parse();
    return message;
}
