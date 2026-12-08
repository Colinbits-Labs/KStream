// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "composerwindow.h"

#include <KActionCollection>
#include <KConfigGroup>
#include <KLocalizedString>
#include <KMessageBox>
#include <KMessageWidget>
#include <KPIMTextEdit/RichTextComposer>
#include <KPIMTextEdit/RichTextComposerControler>
#include <KSharedConfig>
#include <KStandardAction>
#include <KStandardGuiItem>
#include <KToggleAction>

#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{
namespace
{

KConfigGroup settings()
{
    return {KSharedConfig::openConfig(), u"Composer"_s};
}

}

ComposerWindow::ComposerWindow(Sender send, QWidget *parent)
    : KXmlGuiWindow(parent)
    , m_send(std::move(send))
    , m_message(new KMessageWidget(this))
    , m_fields(new QFormLayout)
    , m_to(new QLineEdit(this))
    , m_cc(new QLineEdit(this))
    , m_bcc(new QLineEdit(this))
    , m_subject(new QLineEdit(this))
    , m_attachments(new QLabel(this))
    , m_body(new KPIMTextEdit::RichTextComposer(this))
{
    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    m_message->setCloseButtonVisible(true);
    m_message->setWordWrap(true);
    m_message->hide();
    layout->addWidget(m_message);
    layout->addLayout(m_fields);
    layout->addWidget(m_body, 1);
    setCentralWidget(central);

    m_fields->addRow(i18nc("@label:textbox", "To:"), m_to);
    m_fields->addRow(i18nc("@label:textbox", "Cc:"), m_cc);
    m_fields->addRow(i18nc("@label:textbox", "Bcc:"), m_bcc);
    m_fields->addRow(i18nc("@label:textbox", "Subject:"), m_subject);
    m_fields->addRow(i18nc("@label", "Attachments:"), m_attachments);
    m_fields->setRowVisible(m_attachments, false);
    // One line that may be cut off, rather than one that widens the window;
    // the tooltip has the whole list.
    m_attachments->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_attachments->setMinimumWidth(1);
    const QString addresses = i18nc("@info:placeholder", "Addresses, separated by commas");
    for (QLineEdit *field : {m_to, m_cc, m_bcc}) {
        field->setPlaceholderText(addresses);
    }

    m_body->setSpellCheckingSupport(true);
    m_body->setCheckSpellingEnabled(true);

    setCaption(i18nc("@title:window", "New Message"));
    connect(m_subject, &QLineEdit::textChanged, this, [this](const QString &subject) {
        setCaption(subject.trimmed().isEmpty() ? i18nc("@title:window", "New Message") : subject);
    });

    // Fixed rather than taken from KAboutData so tests find the same .rc resource.
    setComponentName(u"kstream"_s, i18nc("@title application name", "KStream"));
    setupActions();
    setupGUI(QSize(800, 640), StandardWindowOptions(Default).setFlag(StatusBar, false), u"composerui.rc"_s);
    m_to->setFocus();
}

void ComposerWindow::setupActions()
{
    KActionCollection *ac = actionCollection();

    m_sendAction = ac->addAction(u"send"_s);
    m_sendAction->setText(i18nc("@action", "Send"));
    m_sendAction->setIcon(QIcon::fromTheme(u"mail-send"_s));
    m_sendAction->setPriority(QAction::NormalPriority);
    KActionCollection::setDefaultShortcut(m_sendAction, Qt::CTRL | Qt::Key_Return);
    connect(m_sendAction, &QAction::triggered, this, [this] {
        QCoro::connect(send(), this, [] { });
    });
    KStandardAction::close(this, &QWidget::close, ac);

    m_showCopies = new KToggleAction(i18nc("@action", "Show Cc and Bcc"), this);
    ac->addAction(u"show_cc_bcc"_s, m_showCopies);
    KActionCollection::setDefaultShortcut(m_showCopies, Qt::CTRL | Qt::SHIFT | Qt::Key_C);
    connect(m_showCopies, &QAction::toggled, this, &ComposerWindow::setCopiesVisible);
    setCopiesVisible(false);

    // KPimTextEdit brings bold, lists, links and the rest; they are enabled
    // only while the body is in rich-text mode.
    m_body->createActions(ac);
    m_richText = new KToggleAction(QIcon::fromTheme(u"preferences-desktop-font"_s), i18nc("@action", "Rich Text Formatting"), this);
    ac->addAction(u"format_rich_text"_s, m_richText);
    connect(m_richText, &QAction::toggled, this, [this](bool rich) {
        if (rich) {
            m_body->activateRichText();
        } else {
            m_body->switchToPlainText();
        }
        KConfigGroup group = settings();
        group.writeEntry("RichText", rich);
    });
    // Formatting actions switch the body to rich text on their own.
    connect(m_body, &KPIMTextEdit::RichTextComposer::textModeChanged, this, [this](KPIMTextEdit::RichTextComposer::Mode mode) {
        m_richText->setChecked(mode == KPIMTextEdit::RichTextComposer::Rich);
    });
    m_richText->setChecked(settings().readEntry("RichText", true));
}

QLineEdit *ComposerWindow::to() const
{
    return m_to;
}

QLineEdit *ComposerWindow::cc() const
{
    return m_cc;
}

QLineEdit *ComposerWindow::bcc() const
{
    return m_bcc;
}

QLineEdit *ComposerWindow::subject() const
{
    return m_subject;
}

KPIMTextEdit::RichTextComposer *ComposerWindow::body() const
{
    return m_body;
}

KMessageWidget *ComposerWindow::message() const
{
    return m_message;
}

QLabel *ComposerWindow::attachments() const
{
    return m_attachments;
}

void ComposerWindow::setMessage(const Mail::OutgoingMessage &message)
{
    m_basis = message;
    m_to->setText(Mail::formatAddresses(message.to));
    m_cc->setText(Mail::formatAddresses(message.cc));
    m_bcc->setText(Mail::formatAddresses(message.bcc));
    if (!message.cc.isEmpty() || !message.bcc.isEmpty()) {
        m_showCopies->setChecked(true);
    }
    m_subject->setText(message.subject);
    m_body->setPlainText(message.text);
    // Above the quote, where Gmail puts the cursor too.
    m_body->moveCursor(QTextCursor::Start);
    m_body->document()->setModified(false);

    QStringList names;
    for (const auto &attachment : message.attachments) {
        names.append(attachment.name);
    }
    m_attachments->setText(names.join(u", "_s));
    m_attachments->setToolTip(names.join(u'\n'));
    m_fields->setRowVisible(m_attachments, !names.isEmpty());

    if (m_to->text().isEmpty()) {
        m_to->setFocus();
    } else {
        m_body->setFocus();
    }
}

void ComposerWindow::setCopiesVisible(bool visible)
{
    m_fields->setRowVisible(m_cc, visible);
    m_fields->setRowVisible(m_bcc, visible);
}

std::expected<Mail::OutgoingMessage, QString> ComposerWindow::outgoing() const
{
    Mail::OutgoingMessage message = m_basis;
    for (const auto &[field, contacts] : {std::pair{m_to, &message.to}, std::pair{m_cc, &message.cc}, std::pair{m_bcc, &message.bcc}}) {
        auto parsed = Mail::parseAddresses(field->text());
        if (!parsed) {
            return std::unexpected(i18nc("@info %1 is what the user typed, %2 why it is not an address",
                                         "“%1” is not an email address: %2",
                                         parsed.error().address,
                                         parsed.error().reason));
        }
        *contacts = std::move(*parsed);
    }
    if (message.to.isEmpty() && message.cc.isEmpty() && message.bcc.isEmpty()) {
        return std::unexpected(i18nc("@info", "Add at least one recipient."));
    }
    message.subject = m_subject->text().trimmed();
    // Rich mode without any formatting used is still plain text, and sent as
    // such: an HTML part would only add bytes.
    const bool rich = m_body->textMode() == KPIMTextEdit::RichTextComposer::Rich && m_body->composerControler()->isFormattingUsed();
    if (rich) {
        message.text = m_body->composerControler()->toCleanPlainText();
        message.html = m_body->composerControler()->toCleanHtml();
    } else {
        message.text = m_body->toPlainText();
    }
    return message;
}

bool ComposerWindow::isModified() const
{
    return std::ranges::any_of(std::initializer_list<QLineEdit *>{m_to, m_cc, m_bcc, m_subject},
                               [](const QLineEdit *field) {
                                   return field->isModified();
                               })
        || m_body->document()->isModified();
}

void ComposerWindow::setSending(bool sending)
{
    m_sending = sending;
    centralWidget()->setEnabled(!sending);
    m_sendAction->setEnabled(!sending);
    if (sending) {
        m_message->setMessageType(KMessageWidget::Information);
        m_message->setText(i18nc("@info:status", "Sending…"));
        m_message->animatedShow();
    } else {
        m_message->hide();
    }
}

void ComposerWindow::showWarning(const QString &text)
{
    m_message->setMessageType(KMessageWidget::Warning);
    m_message->setText(text);
    m_message->animatedShow();
}

void ComposerWindow::showError(const QString &text)
{
    m_message->setMessageType(KMessageWidget::Error);
    m_message->setText(text);
    m_message->animatedShow();
}

QCoro::Task<> ComposerWindow::send()
{
    if (m_sending) {
        co_return;
    }
    const std::expected<Mail::OutgoingMessage, QString> message = outgoing();
    if (!message) {
        showError(message.error());
        co_return;
    }
    setSending(true);
    // The window can be destroyed with the main window while Gmail answers.
    const QPointer self(this);
    const Gmail::Result<void> result = co_await m_send(*message);
    if (!self) {
        co_return;
    }
    setSending(false);
    if (!result) {
        showError(i18nc("@info %1 is Gmail's error", "The message could not be sent: %1", result.error().message));
        co_return;
    }
    m_sent = true;
    close();
}

bool ComposerWindow::queryClose()
{
    // Gmail may already be sending it; closing now would leave no way to
    // show whether that worked.
    if (m_sending) {
        return false;
    }
    if (m_sent || !isModified()) {
        return true;
    }
    return KMessageBox::warningContinueCancel(this,
                                              i18nc("@info", "This message has not been sent. Discard it?"),
                                              i18nc("@title:window", "Discard Message"),
                                              KStandardGuiItem::discard())
        == KMessageBox::Continue;
}

}
