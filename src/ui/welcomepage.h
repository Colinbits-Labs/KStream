// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QWidget>

class KBusyIndicatorWidget;
class KMessageWidget;
class QLabel;
class QPushButton;

namespace KStream::Ui
{

/// Shown when no account is signed in: one "Sign In with Google" button,
/// a busy state while the browser flow runs, and any error from the last try.
class WelcomePage : public QWidget
{
    Q_OBJECT

public:
    explicit WelcomePage(QWidget *parent = nullptr);

    /// Disables the button and shows @p status with a spinner.
    void setBusy(const QString &status);
    void setError(const QString &message);
    void reset();

Q_SIGNALS:
    void signInRequested();
    void cancelRequested();

private:
    QPushButton *m_signIn;
    QPushButton *m_cancel;
    KBusyIndicatorWidget *m_busy;
    QLabel *m_status;
    KMessageWidget *m_error;
};

}
