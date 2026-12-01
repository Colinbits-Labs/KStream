// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gmailfixtures.h"
#include "mime/body.h"

#include <QTest>

using namespace Qt::StringLiterals;
using namespace KStream;

class MimeTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void alternativeGivesBothPartsAndSkipsAttachments()
    {
        const Mail::Body body = Mime::parseBody(fixture(u"alternative.eml"_s));
        QCOMPARE(body.text.trimmed(), u"Let's go over the history.list proposal — Thursday?"_s);
        QCOMPARE(body.html, u"<p>Let's go over the <b>history.list</b> proposal — Thursday?</p>"_s);
    }

    void decodesTheCharset()
    {
        const Mail::Body body = Mime::parseBody(fixture(u"latin1.eml"_s));
        QCOMPARE(body.text.trimmed(), u"Wir treffen uns im Café am Mühlenweg."_s);
        QVERIFY(body.html.isEmpty());
    }

    void untypedMailIsPlainText()
    {
        const Mail::Body body = Mime::parseBody(fixture(u"untyped.eml"_s));
        QCOMPARE(body.text.trimmed(), u"Plain text without a Content-Type."_s);
    }
};

QTEST_GUILESS_MAIN(MimeTest)
#include "mimetest.moc"
