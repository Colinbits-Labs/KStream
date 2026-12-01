// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "body.h"

#include <KMime/Message>
#include <KMime/Util>

namespace KStream::Mime
{
namespace
{

void collect(KMime::Content *part, Mail::Body &body)
{
    // The const overload, which does not create a missing header.
    const KMime::Headers::ContentType *type = std::as_const(*part).contentType();
    if (type && type->isMultipart()) {
        const QList<KMime::Content *> children = part->contents();
        for (KMime::Content *child : children) {
            collect(child, body);
        }
        return;
    }
    if (KMime::isAttachment(part)) {
        return;
    }
    // A part without a Content-Type is text/plain (RFC 2045, section 5.2).
    if (!type || type->isPlainText()) {
        if (body.text.isEmpty()) {
            body.text = part->decodedText();
        }
    } else if (type->isHTMLText() && body.html.isEmpty()) {
        body.html = part->decodedText();
    }
}

}

Mail::Body parseBody(const QByteArray &rfc822)
{
    KMime::Message message;
    message.setContent(KMime::CRLFtoLF(rfc822));
    message.parse();
    Mail::Body body;
    collect(&message, body);
    return body;
}

}
