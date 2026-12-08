// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/error.h"
#include "mail/outgoing.h"

#include <KXmlGuiWindow>

#include <QCoroTask>

#include <expected>
#include <functional>

class KMessageWidget;
class KToggleAction;
class QFormLayout;
class QLineEdit;

namespace KPIMTextEdit
{
class RichTextComposer;
}

namespace KStream::Ui
{

/// A window for writing a new message. It owns nothing but the text: sending
/// is delegated, so the window works the same against Gmail and the demo.
class ComposerWindow : public KXmlGuiWindow
{
    Q_OBJECT

public:
    /// Sends a finished message; the window closes once it succeeds.
    using Sender = std::function<QCoro::Task<Gmail::Result<void>>(Mail::OutgoingMessage)>;

    explicit ComposerWindow(Sender send, QWidget *parent = nullptr);

    [[nodiscard]] QLineEdit *to() const;
    [[nodiscard]] QLineEdit *cc() const;
    [[nodiscard]] QLineEdit *bcc() const;
    [[nodiscard]] QLineEdit *subject() const;
    [[nodiscard]] KPIMTextEdit::RichTextComposer *body() const;
    [[nodiscard]] KMessageWidget *message() const;

protected:
    bool queryClose() override;

private:
    /// The message as written, or why it cannot be sent.
    [[nodiscard]] std::expected<Mail::OutgoingMessage, QString> outgoing() const;
    [[nodiscard]] bool isEmpty() const;
    void setupActions();
    void setCopiesVisible(bool visible);
    void setSending(bool sending);
    void showError(const QString &text);
    QCoro::Task<> send();

    Sender m_send;
    KMessageWidget *m_message;
    QFormLayout *m_fields;
    QLineEdit *m_to;
    QLineEdit *m_cc;
    QLineEdit *m_bcc;
    QLineEdit *m_subject;
    KPIMTextEdit::RichTextComposer *m_body;
    KToggleAction *m_richText = nullptr;
    KToggleAction *m_showCopies = nullptr;
    QAction *m_sendAction = nullptr;
    bool m_sending = false;
    /// Set once Gmail took the message, so closing asks nothing.
    bool m_sent = false;
};

}
