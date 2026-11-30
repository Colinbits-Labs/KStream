// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/client.h"
#include "mail/thread.h"

#include <KXmlGuiWindow>

#include <QCoroTask>
#include <QDateTime>
#include <QScopeGuard>

#include <functional>
#include <optional>

class KBusyIndicatorWidget;
class KMessageWidget;
class QLabel;
class KToggleAction;
class QStackedWidget;
class QLineEdit;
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
class ThreadListView;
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

    [[nodiscard]] ThreadListView *threadList() const;
    [[nodiscard]] ReaderView *reader() const;
    [[nodiscard]] ThreadListModel *threads() const;

protected:
    bool queryClose() override;

private:
    /// Work in progress against Gmail, shown in the sidebar footer.
    struct Activity {
        quint64 id;
        QString description;
        /// The mailbox being loaded, if that is what this activity does.
        std::optional<QStringList> mailbox;
    };
    using ActivityGuard = QScopeGuard<std::function<void()>>;

    /// Shows @p description in the activity footer until the returned guard is
    /// destroyed, which a coroutine's early co_return also does.
    [[nodiscard]] ActivityGuard startActivity(const QString &description, std::optional<QStringList> mailbox = {});
    void updateActivity();
    /// Says why the thread list is empty: loading, empty mailbox or no search hits.
    void updatePlaceholder();

    void setupActions();
    void updateActions();
    void showCurrentThread();
    [[nodiscard]] QStringList selectedThreadIds() const;
    void modifySelection(const QStringList &add, const QStringList &remove);
    void moveCurrent(int delta);
    /// @p retry adds the Refresh action to the banner, which reloads what failed.
    void showWarning(const QString &text, bool retry = false);
    QCoro::Task<> signIn();
    QCoro::Task<> restoreSession();
    QCoro::Task<> openAccount(Gmail::Profile profile);
    enum class Load {
        /// The newest page, skipping threads that are already loaded.
        Newest,
        /// The newest page in full, and paging starts over.
        Reload,
        /// The page after the last one loaded.
        More,
    };
    /// Fetches a page of the mailbox with @p labelIds into the model.
    QCoro::Task<> loadMailbox(QStringList labelIds, QString title, Load load);
    /// Lets the list ask for the next page when the current mailbox has one
    /// that is not already loading.
    void updatePaging();
    [[nodiscard]] bool isLoadingCurrentMailbox() const;
    QCoro::Task<> loadCounts();
    /// Reloads the current mailbox and every count from Gmail.
    void refresh();
    /// Signed in and showing a mailbox, rather than the demo or welcome page.
    [[nodiscard]] bool isOnline() const;
    QCoro::Task<> signOut();

    Gmail::Account *m_account;
    ThreadListModel *m_threads;
    ThreadFilterModel *m_filter;
    QStackedWidget *m_pages;
    WelcomePage *m_welcome;
    QWidget *m_mailbox;
    KMessageWidget *m_banner;
    Sidebar *m_sidebar;
    QWidget *m_activityFooter;
    KBusyIndicatorWidget *m_activitySpinner;
    QLabel *m_activityLabel;
    ThreadListView *m_list;
    ReaderView *m_reader;
    QSplitter *m_splitter;
    QLineEdit *m_search;
    QList<QAction *> m_selectionActions;
    KToggleAction *m_star = nullptr;
    QAction *m_signOut = nullptr;
    QAction *m_refresh = nullptr;
    QList<Activity> m_activities;
    quint64 m_nextActivityId = 0;
    /// When the last activity finished; invalid until something has loaded.
    QDateTime m_lastUpdated;
    QString m_mailboxTitle;
    /// Where each mailbox's next page starts, by its label ids; empty once
    /// Gmail has no more, missing until its first page has loaded.
    QHash<QStringList, QString> m_pageTokens;
};

}
