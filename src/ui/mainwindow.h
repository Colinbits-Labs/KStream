// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/client.h"
#include "mail/thread.h"

#include <KXmlGuiWindow>

#include <QCoroTask>

class KMessageWidget;
class KToggleAction;
class QStackedWidget;
class QLineEdit;
class QListView;
class QSplitter;

namespace KStream::Gmail
{
class Account;
}

namespace KStream::Ui
{

class ReaderView;
class Sidebar;
class ThreadFilterModel;
class ThreadListModel;
class WelcomePage;

/// The three-pane window: sidebar, thread list, reader, or the welcome page
/// while nobody is signed in. Menus, toolbar and context menu come from
/// kstreamui.rc; every action lives in actionCollection().
class MainWindow : public KXmlGuiWindow
{
    Q_OBJECT

public:
    /// @p account may be null for the demo mailbox and tests.
    explicit MainWindow(Gmail::Account *account, QWidget *parent = nullptr);

    /// Restores the saved account, or shows the welcome page if there is none.
    void start();
    void showMailbox(const QString &account, const QList<Mail::Label> &labels, QList<Mail::Thread> threads);
    void showWelcome(const QString &error = {});

    [[nodiscard]] QListView *threadList() const;
    [[nodiscard]] ReaderView *reader() const;
    [[nodiscard]] ThreadListModel *threads() const;

protected:
    bool queryClose() override;

private:
    void setupActions();
    void updateActions();
    void showCurrentThread();
    [[nodiscard]] QStringList selectedThreadIds() const;
    void modifySelection(const QStringList &add, const QStringList &remove);
    void moveCurrent(int delta);
    void showWarning(const QString &text);
    QCoro::Task<> signIn();
    QCoro::Task<> restoreSession();
    QCoro::Task<> openAccount(Gmail::Profile profile);
    QCoro::Task<> signOut();

    Gmail::Account *m_account;
    ThreadListModel *m_threads;
    ThreadFilterModel *m_filter;
    QStackedWidget *m_pages;
    WelcomePage *m_welcome;
    QWidget *m_mailbox;
    KMessageWidget *m_banner;
    Sidebar *m_sidebar;
    QListView *m_list;
    ReaderView *m_reader;
    QSplitter *m_splitter;
    QLineEdit *m_search;
    QList<QAction *> m_selectionActions;
    KToggleAction *m_star = nullptr;
    QAction *m_signOut = nullptr;
};

}
