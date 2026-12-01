// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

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
