// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "welcomepage.h"

#include <KBusyIndicatorWidget>
#include <KLocalizedString>
#include <KMessageWidget>

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{

WelcomePage::WelcomePage(QWidget *parent)
    : QWidget(parent)
    , m_signIn(new QPushButton(QIcon::fromTheme(u"go-next"_s), i18nc("@action:button", "Sign In with Google…"), this))
    , m_cancel(new QPushButton(QIcon::fromTheme(u"dialog-cancel"_s), i18nc("@action:button", "Cancel"), this))
    , m_busy(new KBusyIndicatorWidget(this))
    , m_status(new QLabel(this))
    , m_error(new KMessageWidget(this))
{
    setBackgroundRole(QPalette::Base);
    setAutoFillBackground(true);

    const int em = fontMetrics().height();
    auto *column = new QVBoxLayout;
    column->setSpacing(em);

    auto *icon = new QLabel(this);
    const int iconSize = style()->pixelMetric(QStyle::PM_LargeIconSize) * 3;
    icon->setPixmap(QIcon::fromTheme(u"internet-mail"_s).pixmap(iconSize));
    icon->setAlignment(Qt::AlignCenter);
    column->addWidget(icon);

    auto *title = new QLabel(i18nc("@title", "Welcome to KStream"), this);
    QFont titleFont = title->font();
    titleFont.setPointSizeF(titleFont.pointSizeF() * 1.6);
    titleFont.setWeight(QFont::DemiBold);
    title->setFont(titleFont);
    title->setAlignment(Qt::AlignCenter);
    column->addWidget(title);

    auto *blurb =
        new QLabel(i18nc("@info", "Sign in with your Google account. KStream talks to Gmail directly and keeps your sign-in in the system keyring."), this);
    blurb->setWordWrap(true);
    blurb->setAlignment(Qt::AlignCenter);
    blurb->setForegroundRole(QPalette::PlaceholderText);
    column->addWidget(blurb);

    auto *buttonRow = new QHBoxLayout;
    buttonRow->addStretch();
    m_signIn->setDefault(true);
    buttonRow->addWidget(m_signIn);
    buttonRow->addStretch();
    column->addLayout(buttonRow);

    auto *statusRow = new QHBoxLayout;
    statusRow->addStretch();
    statusRow->addWidget(m_busy);
    statusRow->addWidget(m_status);
    // Google shows some failures (blocked app, closed tab) only in the browser
    // and never redirects back, so the wait must be escapable.
    statusRow->addWidget(m_cancel);
    statusRow->addStretch();
    column->addLayout(statusRow);

    m_error->setMessageType(KMessageWidget::Error);
    m_error->setWordWrap(true);
    m_error->setCloseButtonVisible(false);
    column->addWidget(m_error);

    // Centre a readable-width column in whatever space the window has.
    auto *outer = new QHBoxLayout(this);
    outer->addStretch(1);
    auto *centre = new QVBoxLayout;
    centre->addStretch(1);
    centre->addLayout(column);
    centre->addStretch(2);
    outer->addLayout(centre);
    outer->addStretch(1);
    setMinimumWidth(em * 20);
    for (QWidget *w : {static_cast<QWidget *>(blurb), static_cast<QWidget *>(m_error)}) {
        w->setMaximumWidth(em * 28);
    }

    connect(m_signIn, &QPushButton::clicked, this, &WelcomePage::signInRequested);
    connect(m_cancel, &QPushButton::clicked, this, &WelcomePage::cancelRequested);
    reset();
}

void WelcomePage::setBusy(const QString &status)
{
    m_signIn->setEnabled(false);
    m_busy->show();
    m_status->setText(status);
    m_status->show();
    m_cancel->show();
    m_error->animatedHide();
}

void WelcomePage::setError(const QString &message)
{
    reset();
    m_error->setText(message);
    m_error->animatedShow();
}

void WelcomePage::reset()
{
    m_signIn->setEnabled(true);
    m_busy->hide();
    m_status->hide();
    m_cancel->hide();
    m_error->hide();
}

}
