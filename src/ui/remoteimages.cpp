// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "remoteimages.h"

#include <KConfigGroup>
#include <KSharedConfig>

using namespace Qt::StringLiterals;

namespace KStream::Ui::RemoteImages
{
namespace
{

KConfigGroup group()
{
    return KSharedConfig::openConfig()->group(u"RemoteImages"_s);
}

}

bool loadAutomatically()
{
    return group().readEntry("LoadAutomatically", false);
}

void setLoadAutomatically(bool load)
{
    KConfigGroup config = group();
    config.writeEntry("LoadAutomatically", load);
    config.sync();
}

bool allowedFrom(const QString &address)
{
    // Addresses are case-insensitive in practice, so they are kept lowercase.
    return loadAutomatically() || group().readEntry("TrustedSenders", QStringList()).contains(address.toLower());
}

void trustSender(const QString &address)
{
    KConfigGroup config = group();
    QStringList senders = config.readEntry("TrustedSenders", QStringList());
    if (senders.contains(address.toLower())) {
        return;
    }
    senders.append(address.toLower());
    config.writeEntry("TrustedSenders", senders);
    config.sync();
}

}
