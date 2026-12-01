// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "readerview.h"

#include "mail/labels.h"
#include "mailview.h"
#include "remoteimages.h"

#include <KLocalizedString>
#include <KMessageWidget>

#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QScrollArea>
#include <QStackedLayout>
#include <QStyle>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{
namespace
{

QLabel *mutedLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setForegroundRole(QPalette::PlaceholderText);
    return label;
}

QString recipients(const Mail::Message &message)
{
    QStringList names;
    for (const auto &contact : message.to) {
        names.append(contact.displayName());
    }
    return i18nc("@info message recipients", "to %1", names.join(u", "_s));
}

/// One message in the conversation; clicking the header toggles the body.
/// Its object name is the message id, so a downloaded body can find it.
class MessageCard : public QFrame
{
    Q_OBJECT

public:
    MessageCard(const Mail::Message &message, QWidget *parent)
        : QFrame(parent)
        , m_sender(message.from.address)
    {
        setObjectName(message.id);
        setFrameShape(QFrame::StyledPanel);
        setBackgroundRole(QPalette::Base);
        setAutoFillBackground(true);

        const int gap = fontMetrics().height() / 2;
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(gap * 2, gap * 3 / 2, gap * 2, gap * 3 / 2);
        layout->setSpacing(gap / 2);

        auto *header = new QHBoxLayout;
        auto *from = new QLabel(message.from.displayName(), this);
        QFont bold = from->font();
        bold.setWeight(QFont::DemiBold);
        from->setFont(bold);
        header->addWidget(from);
        if (!message.from.name.isEmpty()) {
            header->addWidget(mutedLabel(message.from.address, this));
        }
        header->addStretch();
        header->addWidget(mutedLabel(QLocale().toString(message.date, QLocale::ShortFormat), this));
        layout->addLayout(header);

        m_snippet = mutedLabel(message.snippet, this);
        m_snippet->setTextFormat(Qt::PlainText);
        layout->addWidget(m_snippet);

        m_details = new QWidget(this);
        auto *details = new QVBoxLayout(m_details);
        details->setContentsMargins(0, 0, 0, 0);
        details->setSpacing(gap);
        details->addWidget(mutedLabel(recipients(message), m_details));
        m_error = new KMessageWidget(m_details);
        m_error->setMessageType(KMessageWidget::Error);
        m_error->setCloseButtonVisible(false);
        m_error->setWordWrap(true);
        auto *retry = new QAction(QIcon::fromTheme(u"view-refresh"_s), i18nc("@action:button", "Retry"), m_error);
        connect(retry, &QAction::triggered, this, &MessageCard::requestBody);
        m_error->addAction(retry);
        m_error->hide();
        details->addWidget(m_error);
        m_imagesBlocked = new KMessageWidget(i18nc("@info", "Images from the web are hidden in this message to protect your privacy."), m_details);
        m_imagesBlocked->setMessageType(KMessageWidget::Information);
        m_imagesBlocked->setCloseButtonVisible(false);
        m_imagesBlocked->setWordWrap(true);
        auto *loadImages = new QAction(QIcon::fromTheme(u"view-preview"_s), i18nc("@action:button", "Load Images"), m_imagesBlocked);
        connect(loadImages, &QAction::triggered, this, &MessageCard::loadRemoteImages);
        m_imagesBlocked->addAction(loadImages);
        auto *trust = new QAction(i18nc("@action:button %1 is an email address", "Always Load from %1", m_sender), m_imagesBlocked);
        connect(trust, &QAction::triggered, this, [this] {
            RemoteImages::trustSender(m_sender);
            Q_EMIT senderTrusted(m_sender);
        });
        m_imagesBlocked->addAction(trust);
        m_imagesBlocked->hide();
        details->addWidget(m_imagesBlocked);
        m_body = new QLabel(m_details);
        m_body->setTextFormat(Qt::PlainText);
        m_body->setWordWrap(true);
        m_body->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        details->addWidget(m_body);
        layout->addWidget(m_details);

        if (message.body) {
            showBody(*message.body);
        }
    }

    void setExpanded(bool expanded)
    {
        m_expanded = expanded;
        m_details->setVisible(expanded);
        m_snippet->setVisible(!expanded);
        setCursor(expanded ? Qt::ArrowCursor : Qt::PointingHandCursor);
        if (expanded && m_state == Body::Missing) {
            requestBody();
        }
    }

    void showBody(const Mail::Body &body)
    {
        m_state = Body::Shown;
        m_error->hide();
        if (body.html.isEmpty()) {
            m_body->setText(body.text);
            m_body->setForegroundRole(QPalette::Text);
            m_body->show();
            return;
        }
        // Created on demand: each view brings up a Chromium renderer. The
        // loading line stays until the view has its height, so nothing jumps.
        if (!m_html) {
            m_html = new MailView(m_details);
            connect(m_html, &MailView::rendered, m_body, &QWidget::hide);
            m_details->layout()->addWidget(m_html);
        }
        m_htmlBody = body.html;
        m_imagesAllowed = m_imagesAllowed || RemoteImages::allowedFrom(m_sender);
        m_imagesBlocked->setVisible(!m_imagesAllowed && hasRemoteImages(body.html));
        m_html->setMessage(objectName(), body.html, m_imagesAllowed);
    }

    [[nodiscard]] QString senderAddress() const
    {
        return m_sender;
    }

    /// Shows the web images this message asks for, if it has any.
    void loadRemoteImages()
    {
        if (m_imagesAllowed) {
            return;
        }
        m_imagesAllowed = true;
        if (!m_html || !hasRemoteImages(m_htmlBody)) {
            return;
        }
        m_imagesBlocked->animatedHide();
        m_html->setMessage(objectName(), m_htmlBody, true);
    }

    void showError(const QString &error)
    {
        m_state = Body::Failed;
        m_body->hide();
        m_error->setText(i18nc("@info", "Could not download this message: %1", error));
        m_error->animatedShow();
    }

Q_SIGNALS:
    void bodyNeeded(const QString &messageId);
    void senderTrusted(const QString &address);

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        // Only the header toggles, so selecting body text does not collapse the card.
        if (!m_expanded || event->position().y() < m_details->geometry().top()) {
            setExpanded(!m_expanded);
        }
        QFrame::mouseReleaseEvent(event);
    }

private:
    enum class Body {
        Missing,
        Loading,
        Shown,
        Failed,
    };

    void requestBody()
    {
        m_state = Body::Loading;
        m_error->hide();
        m_body->setText(i18nc("@info:status", "Loading message…"));
        m_body->setForegroundRole(QPalette::PlaceholderText);
        m_body->show();
        Q_EMIT bodyNeeded(objectName());
    }

    QLabel *m_snippet;
    QWidget *m_details;
    KMessageWidget *m_error;
    QString m_sender;
    KMessageWidget *m_imagesBlocked;
    QLabel *m_body;
    MailView *m_html = nullptr;
    QString m_htmlBody;
    bool m_imagesAllowed = false;
    bool m_expanded = false;
    Body m_state = Body::Missing;
};

}

ReaderView::ReaderView(QWidget *parent)
    : QWidget(parent)
    , m_stack(new QStackedLayout(this))
    , m_placeholder(new QWidget(this))
    , m_conversation(new QWidget)
    , m_subject(new QLabel(m_conversation))
    , m_labels(mutedLabel({}, m_conversation))
    , m_messages(new QVBoxLayout)
{
    setBackgroundRole(QPalette::Base);
    setAutoFillBackground(true);

    // QtWebEngine draws through the GPU, and Qt rebuilds a window's native
    // surface the first time such a view joins it: on Wayland the window
    // closes and reopens. Loading a hidden view now, before the window is
    // shown, has it created with that surface from the start, and starts
    // Chromium before the first message needs it.
    auto *warmUp = new MailView(this);
    warmUp->hide();
    warmUp->setMessage({}, {});

    auto *placeholderLayout = new QVBoxLayout(m_placeholder);
    placeholderLayout->addStretch();
    auto *icon = new QLabel(m_placeholder);
    const int iconSize = style()->pixelMetric(QStyle::PM_LargeIconSize) * 2;
    icon->setPixmap(QIcon::fromTheme(u"mail-message"_s).pixmap(iconSize, QIcon::Disabled));
    icon->setAlignment(Qt::AlignCenter);
    placeholderLayout->addWidget(icon);
    auto *placeholderText = mutedLabel(i18nc("@info:placeholder", "No conversation selected"), m_placeholder);
    QFont large = placeholderText->font();
    large.setPointSizeF(large.pointSizeF() * 1.3);
    placeholderText->setFont(large);
    placeholderText->setAlignment(Qt::AlignCenter);
    placeholderLayout->addWidget(placeholderText);
    placeholderLayout->addStretch();
    m_stack->addWidget(m_placeholder);

    auto *scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setWidget(m_conversation);
    m_conversation->setBackgroundRole(QPalette::Base);

    const int gap = fontMetrics().height();
    auto *layout = new QVBoxLayout(m_conversation);
    layout->setContentsMargins(gap * 3 / 2, gap * 3 / 2, gap * 3 / 2, gap * 3 / 2);
    layout->setSpacing(gap / 2);
    QFont title = m_subject->font();
    title.setPointSizeF(title.pointSizeF() * 1.5);
    title.setWeight(QFont::DemiBold);
    m_subject->setFont(title);
    m_subject->setWordWrap(true);
    m_subject->setTextFormat(Qt::PlainText);
    m_subject->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(m_subject);
    layout->addWidget(m_labels);
    layout->addSpacing(gap / 2);
    m_messages->setSpacing(gap / 2);
    layout->addLayout(m_messages);
    layout->addStretch();
    m_stack->addWidget(scroll);
}

void ReaderView::setLabelNames(QHash<QString, QString> labelNames)
{
    m_labelNames = std::move(labelNames);
}

void ReaderView::setThread(const Mail::Thread &thread)
{
    m_threadId = thread.id;
    m_subject->setText(thread.subject.isEmpty() ? i18nc("@info thread without a subject", "(no subject)") : thread.subject);
    updateLabels(thread);

    qDeleteAll(m_conversation->findChildren<MessageCard *>(Qt::FindDirectChildrenOnly));
    for (qsizetype i = 0; i < thread.messages.size(); ++i) {
        const auto &message = thread.messages.at(i);
        auto *card = new MessageCard(message, m_conversation);
        connect(card, &MessageCard::bodyNeeded, this, &ReaderView::bodyNeeded);
        connect(card, &MessageCard::senderTrusted, this, &ReaderView::loadRemoteImages);
        m_messages->addWidget(card);
        card->setExpanded(message.hasLabel(Mail::Labels::Unread) || i == thread.messages.size() - 1);
    }
    m_stack->setCurrentIndex(1);
}

void ReaderView::loadRemoteImages()
{
    const auto cards = m_conversation->findChildren<MessageCard *>(Qt::FindDirectChildrenOnly);
    for (MessageCard *card : cards) {
        if (RemoteImages::allowedFrom(card->senderAddress())) {
            card->loadRemoteImages();
        }
    }
}

void ReaderView::updateLabels(const Mail::Thread &thread)
{
    QStringList labels;
    for (const auto &[id, name] : m_labelNames.asKeyValueRange()) {
        if (thread.hasLabel(id)) {
            labels.append(name);
        }
    }
    labels.sort(Qt::CaseInsensitive);
    m_labels->setText(labels.join(u"  ·  "_s));
    m_labels->setVisible(!labels.isEmpty());
}

void ReaderView::clear()
{
    m_threadId.clear();
    m_stack->setCurrentIndex(0);
}

void ReaderView::showBody(const QString &messageId, const Mail::Body &body)
{
    if (auto *card = m_conversation->findChild<MessageCard *>(messageId, Qt::FindDirectChildrenOnly)) {
        card->showBody(body);
    }
}

void ReaderView::showBodyError(const QString &messageId, const QString &error)
{
    if (auto *card = m_conversation->findChild<MessageCard *>(messageId, Qt::FindDirectChildrenOnly)) {
        card->showError(error);
    }
}

QString ReaderView::threadId() const
{
    return m_threadId;
}

QString ReaderView::subject() const
{
    return m_threadId.isEmpty() ? QString() : m_subject->text();
}

}

#include "readerview.moc"
