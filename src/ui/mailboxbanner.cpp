// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mailboxbanner.h"

namespace KStream::Ui
{

MailboxBanner::MailboxBanner(QWidget *parent)
    : KMessageWidget(parent)
{
    setMessageType(Warning);
    setWordWrap(true);
    setPosition(Header);
    hide();
}

void MailboxBanner::showWarning(Source source, const QString &text, QAction *retry)
{
    const bool showing = m_source.has_value() && !isHideAnimationRunning();
    m_source = source;
    // Each change relays the banner out, so only touch what differs.
    if (text != this->text()) {
        setText(text);
    }
    if (retry != m_retry) {
        if (m_retry != nullptr) {
            removeAction(m_retry);
        }
        if (retry != nullptr) {
            addAction(retry);
        }
        m_retry = retry;
    }
    if (!showing) {
        animatedShow();
    }
}

void MailboxBanner::clearWarning(Source source)
{
    if (m_source != source) {
        return;
    }
    m_source.reset();
    animatedHide();
}

void MailboxBanner::reset()
{
    m_source.reset();
    hide();
}

}
