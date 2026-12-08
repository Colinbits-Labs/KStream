// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "gmail/client.h"
#include "mail/outgoing.h"
#include "mail/reply.h"
#include "mail/thread.h"
#include "threadlistmodel.h"

#include <KXmlGuiWindow>

#include <QCoroTask>
#include <QDateTime>
#include <QPersistentModelIndex>
#include <QScopeGuard>

#include <functional>
#include <optional>

class KBusyIndicatorWidget;
class KLocalizedString;
class KMessageWidget;
class QLabel;
class QTimer;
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

class ComposerWindow;
class MailboxBanner;
class NewMailNotifier;
class ReaderView;
class Sidebar;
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
    /// Shows the mailbox of the account that just signed in as @p profile:
    /// labels, the Inbox and counts, then live updates.
    QCoro::Task<> openAccount(Gmail::Profile profile);
    /// Shows, raises and focuses the window. On Wayland the compositor only
    /// allows this with the activation token of whatever asked for it, set
    /// first with KWindowSystem::setCurrentXdgActivationToken().
    void bringToFront();

    [[nodiscard]] ThreadListView *threadList() const;
    [[nodiscard]] ReaderView *reader() const;
    [[nodiscard]] ThreadListModel *threads() const;

Q_SIGNALS:
    /// New messages found by live updates, with their labels on arrival.
    /// Not emitted for mail that is simply loaded, or once Gmail's history
    /// has expired and everything is reloaded.
    void mailArrived(const QList<KStream::Gmail::HistoryMessage> &messages);

protected:
    bool queryClose() override;

private:
    /// What the thread list loads from Gmail: a mailbox, or a search.
    struct Listing {
        QStringList labelIds;
        /// A query in Gmail's search syntax; empty for a mailbox.
        QString search;

        bool operator==(const Listing &) const = default;
        friend size_t qHash(const Listing &listing, size_t seed = 0)
        {
            return qHashMulti(seed, listing.labelIds, listing.search);
        }
    };

    /// Work in progress against Gmail, shown in the sidebar footer.
    struct Activity {
        quint64 id;
        QString description;
        /// The mailbox or search being loaded, if that is what this activity does.
        std::optional<Listing> listing;
    };
    using ActivityGuard = QScopeGuard<std::function<void()>>;

    /// Shows @p description in the activity footer until the returned guard is
    /// destroyed, which a coroutine's early co_return also does.
    [[nodiscard]] ActivityGuard startActivity(const QString &description, std::optional<Listing> listing = {});
    void updateActivity();
    /// Says why the thread list is empty: loading, empty mailbox or no search hits.
    void updatePlaceholder();

    void setupActions();
    void updateActions();
    void showCurrentThread();
    [[nodiscard]] QStringList selectedThreadIds() const;
    /// Changes labels on the selection as a user action, which Undo can
    /// reverse; @p done says what happened, given the thread count.
    void modifySelection(const QStringList &add, const QStringList &remove, const KLocalizedString &done);
    /// Changes labels on @p threadIds in the window at once and, when signed
    /// in, in Gmail, undoing the change if Gmail refuses it.
    ThreadListModel::LabelEdit modifyThreads(const QStringList &threadIds, const QStringList &add, const QStringList &remove);
    /// Sends @p edit to Gmail and settles it in the model.
    QCoro::Task<> sendLabelEdit(ThreadListModel::LabelEdit edit, QStringList add, QStringList remove);
    /// Sends @p edit, made of per-message @p changes, to Gmail and settles it.
    QCoro::Task<> sendMessageLabels(ThreadListModel::LabelEdit edit, QList<Mail::LabelChange> changes);
    /// Confirms edit @p id, or reverts it and says so if Gmail refused it.
    void settleEdit(quint64 id, const Gmail::Result<void> &sent);
    /// Offers to undo @p edit, a user action described by @p done.
    void remember(const QString &done, const ThreadListModel::LabelEdit &edit);
    /// Reverses the last action remembered, in the window and in Gmail.
    void undo();
    void moveCurrent(int delta);
    ComposerWindow *openComposer();
    /// Opens a composer for a new message.
    void compose();
    /// Opens a composer answering or forwarding the selected thread's newest
    /// message, once its text (and, to forward, its attachments) is loaded.
    QCoro::Task<> respond(Mail::Response response);
    /// Sends @p message from the composer and shows it in Sent at once. In
    /// the demo mailbox it only lands in Sent.
    QCoro::Task<Gmail::Result<void>> sendMessage(Mail::OutgoingMessage message);
    QCoro::Task<> signIn();
    QCoro::Task<> restoreSession();
    enum class Load {
        /// The newest page, skipping threads that are already loaded.
        Newest,
        /// The newest page in full, and paging starts over.
        Reload,
        /// The page after the last one loaded.
        More,
    };
    /// Fetches a page of @p listing into the model.
    QCoro::Task<> loadMailbox(Listing listing, QString title, Load load);
    /// The mailbox or search the thread list shows.
    [[nodiscard]] Listing currentListing() const;
    /// Lets the list ask for the next page when the current listing has one
    /// that is not already loading.
    void updatePaging();
    [[nodiscard]] bool isLoadingCurrentMailbox() const;
    /// Shows the threads in all mail that Gmail finds for @p query, in place
    /// of the mailbox.
    void search(const QString &query);
    /// Returns from a search to the mailbox and conversation shown before it.
    void clearSearch();
    /// Downloads a message's body into the reader.
    QCoro::Task<> loadBody(QString messageId);
    QCoro::Task<> loadAttachment(QString messageId, QString attachmentId, QPointer<Gmail::Transfer> transfer);
    /// @p quiet keeps it out of the activity footer, for background updates.
    QCoro::Task<> loadCounts(bool quiet = false);
    /// Starts the timer for the next live update, if signed in.
    void schedulePoll();
    /// Applies what changed in Gmail since m_historyId.
    QCoro::Task<> poll();
    /// Gmail forgot m_historyId, so start over from what it has now.
    QCoro::Task<> reloadAfterExpiredHistory();
    /// Drops every loaded thread and reloads the current mailbox and counts.
    void reloadEverything();
    /// Raises the window on the Inbox, with @p threadId selected if given.
    void openFromNotification(const QString &threadId, const QString &activationToken);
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
    MailboxBanner *m_banner;
    Sidebar *m_sidebar;
    QWidget *m_activityFooter;
    KBusyIndicatorWidget *m_activitySpinner;
    QLabel *m_activityLabel;
    ThreadListView *m_list;
    ReaderView *m_reader;
    QSplitter *m_splitter;
    QLineEdit *m_search;
    QList<QAction *> m_selectionActions;
    /// Reply, Reply All and Forward, which need exactly one thread selected.
    QList<QAction *> m_responseActions;
    KToggleAction *m_star = nullptr;
    QAction *m_compose = nullptr;
    QAction *m_signOut = nullptr;
    QAction *m_refresh = nullptr;
    QAction *m_clearSearch = nullptr;
    QList<Activity> m_activities;
    quint64 m_nextActivityId = 0;
    /// When the last activity finished; invalid until something has loaded.
    QDateTime m_lastUpdated;
    QString m_mailboxTitle;
    /// The signed-in (or demo) address, which Reply All leaves out.
    QString m_address;
    /// Where each mailbox's or search's next page starts; empty once Gmail
    /// has no more, missing until its first page has loaded.
    QHash<Listing, QString> m_pageTokens;
    /// The Gmail search shown instead of a mailbox; empty when there is none.
    QString m_searchQuery;
    /// The sidebar mailbox and the conversation open when the search started.
    QPersistentModelIndex m_searchedMailbox;
    QString m_searchedThread;
    /// Where the next live update starts; empty when signed out.
    QString m_historyId;
    /// "Archived a conversation · Undo", shown briefly after each action.
    KMessageWidget *m_undoBar;
    QTimer *m_undoTimer;
    QAction *m_undo = nullptr;
    /// Each remembered action's undo, oldest first.
    QList<QList<Mail::LabelChange>> m_undoSteps;
    QTimer *m_pollTimer;
    NewMailNotifier *m_notifier;
    /// Polls that failed in a row; one failure alone is not worth a warning.
    int m_pollFailures = 0;
    /// Label edits sent to Gmail so far, so a poll can tell one began while it ran.
    quint64 m_editsSent = 0;
    /// Set while modifySelection() changes labels, which can shrink the selection.
    bool m_modifyingSelection = false;
};

}
