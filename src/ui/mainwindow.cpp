// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include "composerwindow.h"
#include "demo/demomailbox.h"
#include "gmail/account.h"
#include "gmail/parse.h"
#include "mail/labels.h"
#include "mail/reply.h"
#include "mailboxbanner.h"
#include "newmailnotifier.h"
#include "readerview.h"
#include "remoteimages.h"
#include "sidebar.h"
#include "sync/historysync.h"
#include "sync/mailboxloader.h"
#include "threaddelegate.h"
#include "threadlistmodel.h"
#include "threadlistview.h"
#include "welcomepage.h"

#include <KActionCollection>
#include <KConfigGroup>
#include <KHamburgerMenu>
#include <KLocalizedString>
#include <KMessageWidget>
#include <KSharedConfig>
#include <KStandardAction>
#include <KToggleAction>
#include <KWindowSystem>
#include <KXMLGUIFactory>

#include <KBusyIndicatorWidget>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{
namespace
{

namespace L = Mail::Labels;

QHash<QString, QString> readerLabelNames(const QList<Mail::Label> &labels)
{
    QHash<QString, QString> names{{L::Inbox, i18nc("@item mailbox", "Inbox")}, {L::Important, i18nc("@item label", "Important")}};
    for (const auto &label : labels) {
        names.insert(label.id, label.name);
    }
    return names;
}

/// Threads per mailbox page; one threads.list call.
constexpr int MailboxPageSize = 25;

/// How often live updates poll history.list (2 quota units when nothing
/// changed). Hidden windows still poll, so new-mail notifications work.
constexpr auto PollVisible = std::chrono::seconds(30);
constexpr auto PollHidden = std::chrono::minutes(2);
/// Polls that may fail in a row before the banner says so.
constexpr int PollFailuresShown = 3;
}

MainWindow::MainWindow(Gmail::Account *account, QWidget *parent)
    : KXmlGuiWindow(parent)
    , m_account(account)
    , m_threads(new ThreadListModel(this))
    , m_filter(new ThreadFilterModel(m_threads, this))
    , m_pages(new QStackedWidget(this))
    , m_welcome(new WelcomePage(m_pages))
    , m_mailbox(new QWidget(m_pages))
    , m_banner(new MailboxBanner(m_mailbox))
    , m_sidebar(new Sidebar(m_threads, this))
    , m_activityFooter(new QWidget(this))
    , m_activitySpinner(new KBusyIndicatorWidget(m_activityFooter))
    , m_activityLabel(new QLabel(m_activityFooter))
    , m_list(new ThreadListView(this))
    , m_reader(new ReaderView(this))
    , m_splitter(new QSplitter(this))
    , m_search(new QLineEdit(this))
    , m_undoBar(new KMessageWidget(this))
    , m_undoTimer(new QTimer(this))
    , m_pollTimer(new QTimer(this))
    , m_notifier(new NewMailNotifier(m_threads, this))
{
    // Mail that lands while the user is looking at KStream needs no popup.
    connect(this, &MainWindow::mailArrived, this, [this](const QList<Gmail::HistoryMessage> &messages) {
        if (!isActiveWindow()) {
            m_notifier->notify(messages);
        }
    });
    connect(m_notifier, &NewMailNotifier::openRequested, this, &MainWindow::openFromNotification);
    // Long enough to notice a mistake, short enough not to linger; Undo
    // keeps working from the keyboard after the bar has gone.
    m_undoBar->setMessageType(KMessageWidget::Information);
    m_undoBar->setCloseButtonVisible(true);
    m_undoBar->hide();
    m_undoTimer->setSingleShot(true);
    m_undoTimer->setInterval(std::chrono::seconds(8));
    connect(m_undoTimer, &QTimer::timeout, m_undoBar, &KMessageWidget::animatedHide);
    // Single shot and restarted after each poll, so polls never overlap.
    m_pollTimer->setSingleShot(true);
    connect(m_pollTimer, &QTimer::timeout, this, [this] {
        QCoro::connect(poll(), this, [] { });
    });
    m_list->setModel(m_filter);
    m_list->setItemDelegate(new ThreadDelegate(m_list));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // Rows are all the same height, which keeps scrolling fast with 50k threads.
    m_list->setUniformItemSizes(true);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);

    // The footer says what KStream is downloading, so a slow or failing
    // request is visible rather than an unexplained blank list.
    const int gap = fontMetrics().height() / 2;
    auto *footerLayout = new QHBoxLayout(m_activityFooter);
    footerLayout->setContentsMargins(gap * 2, gap, gap * 2, gap);
    footerLayout->setSpacing(gap);
    footerLayout->addWidget(m_activitySpinner);
    footerLayout->addWidget(m_activityLabel, 1);
    m_activityLabel->setForegroundRole(QPalette::PlaceholderText);
    m_activityFooter->setBackgroundRole(QPalette::Window);
    m_activityFooter->setAutoFillBackground(true);
    m_activityFooter->setObjectName(u"activityFooter"_s);
    m_activityFooter->hide();
    auto *sidebarColumn = new QWidget(this);
    auto *sidebarLayout = new QVBoxLayout(sidebarColumn);
    sidebarLayout->setContentsMargins(0, 0, 0, 0);
    sidebarLayout->setSpacing(0);
    sidebarLayout->addWidget(m_sidebar, 1);
    sidebarLayout->addWidget(m_activityFooter);

    m_splitter->addWidget(sidebarColumn);
    m_splitter->addWidget(m_list);
    m_splitter->addWidget(m_reader);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setStretchFactor(2, 1);

    auto *mailboxLayout = new QVBoxLayout(m_mailbox);
    mailboxLayout->setContentsMargins(0, 0, 0, 0);
    mailboxLayout->setSpacing(0);
    mailboxLayout->addWidget(m_banner);
    mailboxLayout->addWidget(m_undoBar);
    mailboxLayout->addWidget(m_splitter);
    m_pages->addWidget(m_welcome);
    m_pages->addWidget(m_mailbox);
    setCentralWidget(m_pages);

    m_search->setPlaceholderText(i18nc("@info:placeholder", "Search"));
    m_search->setClearButtonEnabled(true);
    m_search->addAction(QIcon::fromTheme(u"search"_s), QLineEdit::LeadingPosition);
    m_search->setMinimumWidth(fontMetrics().averageCharWidth() * 28);

    // Fixed rather than taken from KAboutData so tests find the same .rc resource.
    setComponentName(u"kstream"_s, i18nc("@title application name", "KStream"));
    setupActions();
    setupGUI(QSize(1280, 800), StandardWindowOptions(Default).setFlag(StatusBar, false), u"kstreamui.rc"_s);

    const KConfigGroup group(KSharedConfig::openConfig(), u"MainWindow"_s);
    const int em = fontMetrics().height();
    if (!m_splitter->restoreState(group.readEntry("SplitterState", QByteArray()))) {
        m_splitter->setSizes({em * 13, em * 26, em * 40});
    }

    connect(m_sidebar, &Sidebar::mailboxSelected, this, [this](const Mail::MailboxQuery &query, const QString &title) {
        // Picking a mailbox leaves the search, as in Gmail.
        if (!m_searchQuery.isEmpty()) {
            m_searchQuery.clear();
            m_filter->setSearchResults(std::nullopt);
            m_search->clear();
        }
        m_filter->setQuery(query);
        m_mailboxTitle = title;
        setCaption(title);
        m_list->setCurrentIndex(m_filter->index(0, 0));
        showCurrentThread();
        updatePlaceholder();
        updatePaging();
        if (isOnline()) {
            QCoro::connect(loadMailbox({.labelIds = query.requiredLabels, .search = {}}, title, Load::Newest), this, [] { });
        }
    });
    connect(m_list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (m_modifyingSelection) {
            return;
        }
        updateActions();
        showCurrentThread();
    });
    connect(m_reader, &ReaderView::bodyNeeded, this, [this](const QString &messageId) {
        QCoro::connect(loadBody(messageId), this, [] { });
    });
    connect(m_reader, &ReaderView::attachmentNeeded, this, [this](const QString &messageId, const QString &attachmentId, Gmail::Transfer *transfer) {
        if (!m_account) {
            m_reader->showAttachmentError(messageId, attachmentId, i18n("The demo mailbox has no attachment contents."));
            return;
        }
        QCoro::connect(loadAttachment(messageId, attachmentId, transfer), this, [] { });
    });
    connect(m_threads, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex &topLeft, const QModelIndex &bottomRight) {
        updateActions();
        for (int row = topLeft.row(); row <= bottomRight.row(); ++row) {
            const auto &thread = m_threads->thread(row);
            if (thread.id == m_reader->threadId()) {
                m_reader->updateLabels(thread);
            }
        }
    });
    connect(m_list, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        if (auto *menu = qobject_cast<QMenu *>(factory()->container(u"thread_context_menu"_s, this))) {
            menu->exec(m_list->viewport()->mapToGlobal(pos));
        }
    });
    // The demo filters what it has as you type. Gmail searches on Enter, as
    // its web app does: every search costs quota, so not per keystroke.
    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_clearSearch->setEnabled(!text.isEmpty());
        if (!m_account) {
            m_filter->setSearchText(text);
            updatePlaceholder();
            return;
        }
        if (text.trimmed().isEmpty()) {
            clearSearch();
        }
    });
    connect(m_search, &QLineEdit::returnPressed, this, [this] {
        const QString query = m_search->text().trimmed();
        if (isOnline() && !query.isEmpty()) {
            search(query);
        }
        m_list->setFocus();
    });
    connect(m_filter, &ThreadFilterModel::moreRequested, this, [this] {
        QCoro::connect(loadMailbox(currentListing(), m_mailboxTitle, Load::More), this, [] { });
    });
    connect(m_welcome, &WelcomePage::signInRequested, this, [this] {
        QCoro::connect(signIn(), this, [] { });
    });
    connect(m_welcome, &WelcomePage::cancelRequested, this, [this] {
        if (m_account) {
            m_account->cancelSignIn();
        }
    });
}

void MainWindow::start()
{
    if (!m_account || !m_account->hasSavedSession()) {
        showWelcome();
        return;
    }
    QCoro::connect(restoreSession(), this, [] { });
}

void MainWindow::showMailbox(const QString &account, const QList<Mail::Label> &labels, QList<Mail::Thread> threads)
{
    m_pageTokens.clear();
    m_threads->setThreads(std::move(threads));
    m_reader->setLabelNames(readerLabelNames(labels));
    m_reader->clear();
    m_address = account;
    m_undoSteps.clear();
    m_undo->setEnabled(false);
    m_undoBar->hide();
    m_sidebar->setAccount(account, labels);
    m_pages->setCurrentWidget(m_mailbox);
    m_sidebar->select(Sidebar::Mailbox::Inbox);
    m_list->setFocus();
    updateActions();
    updateActivity();
}

void MainWindow::showWelcome(const QString &error)
{
    m_historyId.clear();
    m_pollTimer->stop();
    m_pollFailures = 0;
    m_banner->reset();
    m_pages->setCurrentWidget(m_welcome);
    setCaption(i18nc("@title:window", "Welcome"));
    if (error.isEmpty()) {
        m_welcome->reset();
    } else {
        m_welcome->setError(error);
    }
    updateActions();
    updateActivity();
}

QCoro::Task<> MainWindow::signIn()
{
    m_welcome->setBusy(i18nc("@info:status", "Continue in your web browser…"));
    const Gmail::Result<Gmail::Profile> profile = co_await m_account->signIn();
    if (!profile) {
        // An empty message is the user's own Cancel; anything else is worth showing.
        showWelcome(profile.error().message);
        co_return;
    }
    co_await openAccount(*profile);
}

QCoro::Task<> MainWindow::restoreSession()
{
    showWelcome();
    m_welcome->setBusy(i18nc("@info:status", "Signing in as %1…", m_account->email()));
    const Gmail::Result<Gmail::Profile> profile = co_await m_account->restore();
    if (!profile) {
        showWelcome(profile.error().message);
        co_return;
    }
    co_await openAccount(*profile);
}

QCoro::Task<> MainWindow::openAccount(Gmail::Profile profile)
{
    // Taken before anything loads, so changes made while loading are
    // replayed by the first poll rather than missed; replaying is harmless.
    m_historyId = profile.historyId;
    schedulePoll();
    const Gmail::Result<QList<QJsonObject>> labels = co_await m_account->client().labels();
    // Selects the Inbox, which loads it.
    showMailbox(profile.emailAddress, labels ? Gmail::parseUserLabels(*labels) : QList<Mail::Label>{}, {});
    if (!labels) {
        m_banner->showWarning(MailboxBanner::Source::Labels, i18nc("@info", "Could not load your labels: %1", labels.error().message));
        co_return;
    }
    m_banner->clearWarning(MailboxBanner::Source::Labels);
    co_await loadCounts();
}

QCoro::Task<> MainWindow::loadMailbox(Listing listing, QString title, Load load)
{
    const ActivityGuard busy =
        startActivity(load == Load::More ? i18nc("@info:status", "Loading more of %1…", title) : i18nc("@info:status", "Loading %1…", title), listing);
    const QString email = m_account->email();
    const QString pageToken = load == Load::More ? m_pageTokens.value(listing) : QString();
    const QSet<QString> loaded = load == Load::Reload ? QSet<QString>{} : m_threads->threadIds();
    const Gmail::Result<Sync::ThreadPage> page =
        co_await Sync::threadPage(m_account->client(), listing.labelIds, listing.search, pageToken, MailboxPageSize, loaded);
    // The user may have signed out while the threads were downloading.
    if (m_account->email() != email) {
        co_return;
    }
    if (!page) {
        // Without this the view, still near the end, would ask again at once
        // and retry in a tight loop. Refresh or reopening the mailbox resumes.
        if (load == Load::More) {
            m_pageTokens.remove(listing);
        }
        const Gmail::Error &error = page.error();
        m_banner->showWarning(MailboxBanner::Source::Mailbox,
                              error.kind == Gmail::Error::Kind::Network ? i18nc("@info", "Cannot reach Gmail to download %1: %2", title, error.message)
                                                                        : i18nc("@info", "Could not download %1: %2", title, error.message),
                              m_refresh);
        co_return;
    }
    m_banner->clearWarning(MailboxBanner::Source::Mailbox);
    // Results of a search the user has since replaced are only loaded threads.
    if (!listing.search.isEmpty() && listing == currentListing()) {
        if (load == Load::More) {
            m_filter->addSearchResults(page->threadIds);
        } else {
            m_filter->setSearchResults(QSet<QString>(page->threadIds.cbegin(), page->threadIds.cend()));
        }
    }
    m_threads->mergeThreads(page->threads);
    // Coming back to a mailbox lists its newest page again, but scrolling
    // carries on from the deepest page loaded so far.
    if (load != Load::Newest || !m_pageTokens.contains(listing)) {
        m_pageTokens.insert(listing, page->nextPageToken);
    }
}

MainWindow::Listing MainWindow::currentListing() const
{
    // A search covers all mail, whichever mailbox it started from.
    if (!m_searchQuery.isEmpty()) {
        return {.labelIds = {}, .search = m_searchQuery};
    }
    return {.labelIds = m_filter->query().requiredLabels, .search = {}};
}

void MainWindow::search(const QString &query)
{
    if (m_searchQuery.isEmpty()) {
        m_searchedMailbox = m_sidebar->currentIndex();
        m_searchedThread = m_reader->threadId();
    }
    m_searchQuery = query;
    // Results are not a mailbox, and a mailbox that stayed selected could not
    // be clicked to return to it.
    m_sidebar->setCurrentIndex({});
    m_mailboxTitle = i18nc("@title:window", "Search Results");
    setCaption(m_mailboxTitle);
    // Results are the ids of the pages loaded, so they start from the first.
    m_pageTokens.remove(currentListing());
    m_filter->setSearchResults(QSet<QString>{});
    QCoro::connect(loadMailbox(currentListing(), m_mailboxTitle, Load::Newest), this, [] { });
}

void MainWindow::clearSearch()
{
    if (m_searchQuery.isEmpty()) {
        return;
    }
    const QString thread = m_searchedThread;
    // Through the sidebar, which leaves the search and reloads the mailbox.
    m_sidebar->setCurrentIndex(m_searchedMailbox);
    const QModelIndex row = m_filter->mapFromSource(m_threads->indexOf(thread));
    if (row.isValid()) {
        m_list->setCurrentIndex(row);
        m_list->scrollTo(row);
    }
}

QCoro::Task<> MainWindow::loadBody(QString messageId)
{
    const QString email = m_account->email();
    const Gmail::Result<QJsonObject> message = co_await m_account->client().message(messageId);
    if (m_account->email() != email) {
        co_return;
    }
    if (!message) {
        m_reader->showBodyError(messageId, message.error().message);
        co_return;
    }
    m_reader->showBody(messageId, Gmail::parseBody(*message));
}

QCoro::Task<> MainWindow::loadAttachment(QString messageId, QString attachmentId, QPointer<Gmail::Transfer> transfer)
{
    const QString email = m_account->email();
    const Gmail::Result<QByteArray> data = co_await m_account->client().attachment(messageId, attachmentId, transfer);
    if (m_account->email() != email) {
        co_return;
    }
    if (!data) {
        // The user stopped it and already sees that.
        if (data.error().kind != Gmail::Error::Kind::Cancelled) {
            m_reader->showAttachmentError(messageId, attachmentId, data.error().message);
        }
        co_return;
    }
    m_reader->showAttachment(messageId, attachmentId, *data);
}

QCoro::Task<> MainWindow::loadCounts(bool quiet)
{
    std::optional<ActivityGuard> busy;
    if (!quiet) {
        busy.emplace(startActivity(i18nc("@info:status", "Updating counts…")));
    }
    const QString email = m_account->email();
    const Gmail::Result<QHash<QString, Mail::LabelCounts>> counts = co_await Sync::labelCounts(m_account->client(), m_sidebar->countedLabelIds());
    if (m_account->email() != email) {
        co_return;
    }
    if (!counts) {
        const Gmail::Error &error = counts.error();
        m_banner->showWarning(MailboxBanner::Source::Counts,
                              error.kind == Gmail::Error::Kind::Network ? i18nc("@info", "Cannot reach Gmail to update the counts: %1", error.message)
                                                                        : i18nc("@info", "Could not update the counts: %1", error.message),
                              m_refresh);
        co_return;
    }
    m_banner->clearWarning(MailboxBanner::Source::Counts);
    m_sidebar->setLabelCounts(*counts);
}

void MainWindow::refresh()
{
    // The banner stays until the retried download succeeds, so a retry that
    // fails again does not slide it out and back in.
    m_pageTokens.clear();
    QCoro::connect(loadMailbox(currentListing(), m_mailboxTitle, Load::Reload), this, [] { });
    QCoro::connect(loadCounts(), this, [] { });
}

void MainWindow::schedulePoll()
{
    if (m_historyId.isEmpty()) {
        return;
    }
    m_pollTimer->start(isVisible() && !isMinimized() ? PollVisible : PollHidden);
}

QCoro::Task<> MainWindow::poll()
{
    const auto reschedule = qScopeGuard([self = QPointer(this)] {
        if (self) {
            self->schedulePoll();
        }
    });
    // A page downloaded before a change but merged after this poll would
    // undo it, so wait for loads to finish; the next poll catches up.
    const bool loading = std::ranges::any_of(m_activities, [](const Activity &activity) {
        return activity.listing.has_value();
    });
    // Likewise, history read before Gmail applied a label edit would undo
    // the edit in the window. Skipping the poll replays that history later,
    // after the edit's own record.
    if (!isOnline() || loading || m_threads->hasPendingEdits()) {
        co_return;
    }
    const QString email = m_account->email();
    const QString start = m_historyId;
    const quint64 editsSent = m_editsSent;
    // History cannot tell whether new mail matches a search, so only
    // mailboxes bring in threads that are not loaded.
    QList<QStringList> mailboxes;
    for (auto it = m_pageTokens.cbegin(); it != m_pageTokens.cend(); ++it) {
        if (it.key().search.isEmpty()) {
            mailboxes.append(it.key().labelIds);
        }
    }
    Gmail::Result<Sync::HistoryUpdate> update = co_await Sync::changesSince(m_account->client(), start, m_threads->messageIds(), mailboxes);
    if (m_account->email() != email || m_historyId != start || m_editsSent != editsSent) {
        co_return;
    }
    if (!update) {
        const Gmail::Error &error = update.error();
        if (error.kind == Gmail::Error::Kind::NotFound) {
            co_await reloadAfterExpiredHistory();
            co_return;
        }
        if (++m_pollFailures >= PollFailuresShown || error.kind == Gmail::Error::Kind::Auth) {
            m_banner->showWarning(MailboxBanner::Source::Updates, i18nc("@info", "Could not check for new mail: %1", error.message), m_refresh);
        }
        co_return;
    }
    m_pollFailures = 0;
    m_banner->clearWarning(MailboxBanner::Source::Updates);
    m_historyId = update->historyId;
    m_lastUpdated = QDateTime::currentDateTime();
    updateActivity();
    if (update->historyId == start) {
        co_return;
    }

    if (update->reloadNeeded) {
        reloadEverything();
    } else {
        m_threads->removeMessages(update->plan.deletedMessages);
        m_threads->removeThreads(update->goneThreads);
        m_threads->applyLabelChanges(update->plan.labelChanges);
        m_threads->mergeThreads(update->threads);
        // Unread counts change with mail in mailboxes that are not loaded too.
        QCoro::connect(loadCounts(true), this, [] { });
    }
    if (!update->plan.arrived.isEmpty()) {
        Q_EMIT mailArrived(update->plan.arrived);
    }
}

QCoro::Task<> MainWindow::reloadAfterExpiredHistory()
{
    const QString email = m_account->email();
    const Gmail::Result<Gmail::Profile> profile = co_await m_account->client().profile();
    if (m_account->email() != email) {
        co_return;
    }
    if (!profile) {
        m_banner->showWarning(MailboxBanner::Source::Updates, i18nc("@info", "Could not check for new mail: %1", profile.error().message), m_refresh);
        co_return;
    }
    m_historyId = profile->historyId;
    reloadEverything();
}

void MainWindow::reloadEverything()
{
    // Loading skips threads it already has, so stale copies must go first.
    m_threads->setThreads({});
    showCurrentThread();
    refresh();
}

void MainWindow::bringToFront()
{
    if (isMinimized()) {
        showNormal();
    }
    show();
    raise();
    KWindowSystem::activateWindow(windowHandle());
}

void MainWindow::openFromNotification(const QString &threadId, const QString &activationToken)
{
    // Wayland only lets a window raise itself with the token from the click.
    if (!activationToken.isEmpty()) {
        KWindowSystem::setCurrentXdgActivationToken(activationToken);
    }
    bringToFront();

    m_sidebar->select(Sidebar::Mailbox::Inbox);
    const QModelIndex thread = m_filter->mapFromSource(m_threads->indexOf(threadId));
    if (thread.isValid()) {
        m_list->setCurrentIndex(thread);
        m_list->scrollTo(thread);
    }
}

bool MainWindow::isOnline() const
{
    return m_account && m_account->hasSavedSession() && m_pages->currentWidget() == m_mailbox;
}

MainWindow::ActivityGuard MainWindow::startActivity(const QString &description, std::optional<Listing> listing)
{
    const quint64 id = m_nextActivityId++;
    m_activities.append({.id = id, .description = description, .listing = std::move(listing)});
    updateActivity();
    // The guard can outlive the window when a coroutine finishes after it closed.
    return ActivityGuard([self = QPointer(this), id] {
        if (!self) {
            return;
        }
        self->m_activities.removeIf([id](const Activity &activity) {
            return activity.id == id;
        });
        if (self->m_activities.isEmpty()) {
            self->m_lastUpdated = QDateTime::currentDateTime();
        }
        self->updateActivity();
    });
}

void MainWindow::updateActivity()
{
    m_activityFooter->setVisible(isOnline());
    const bool busy = !m_activities.isEmpty();
    m_activitySpinner->setVisible(busy);
    if (busy) {
        m_activityLabel->setText(m_activities.constLast().description);
    } else if (m_lastUpdated.isValid()) {
        m_activityLabel->setText(i18nc("@info:status time of the last download", "Updated %1", QLocale().toString(m_lastUpdated.time(), QLocale::ShortFormat)));
    } else {
        m_activityLabel->clear();
    }
    updatePlaceholder();
    updatePaging();
}

bool MainWindow::isLoadingCurrentMailbox() const
{
    const Listing current = currentListing();
    return std::ranges::any_of(m_activities, [&](const Activity &activity) {
        return activity.listing == current;
    });
}

void MainWindow::updatePaging()
{
    const bool more = isOnline() && !isLoadingCurrentMailbox() && !m_pageTokens.value(currentListing()).isEmpty();
    if (more == m_filter->canFetchMore({})) {
        return;
    }
    m_filter->setCanFetchMore(more);
    // The view checks on scroll and layout; when the user is already near the
    // end, neither may happen again, so check now.
    if (more) {
        m_list->fetchMoreIfNearEnd();
    }
}

void MainWindow::updatePlaceholder()
{
    // Typing only filters the demo; with Gmail, what was last searched for.
    const QString search = m_account ? m_searchQuery : m_search->text().trimmed();
    if (isLoadingCurrentMailbox()) {
        m_list->setPlaceholderText(i18nc("@info:placeholder", "Loading conversations…"));
    } else if (!search.isEmpty()) {
        m_list->setPlaceholderText(i18nc("@info:placeholder", "No conversations match “%1”", search));
    } else {
        m_list->setPlaceholderText(i18nc("@info:placeholder", "No conversations in %1", m_mailboxTitle));
    }
}

QCoro::Task<> MainWindow::signOut()
{
    co_await m_account->signOut();
    showMailbox({}, {}, {});
    showWelcome();
}

ThreadListView *MainWindow::threadList() const
{
    return m_list;
}

ReaderView *MainWindow::reader() const
{
    return m_reader;
}

ThreadListModel *MainWindow::threads() const
{
    return m_threads;
}

bool MainWindow::queryClose()
{
    KConfigGroup group(KSharedConfig::openConfig(), u"MainWindow"_s);
    group.writeEntry("SplitterState", m_splitter->saveState());
    return KXmlGuiWindow::queryClose();
}

void MainWindow::setupActions()
{
    KActionCollection *ac = actionCollection();
    const auto add = [ac](const QString &name, const QString &text, const QString &icon, const QList<QKeySequence> &shortcuts) {
        QAction *action = ac->addAction(name);
        action->setText(text);
        action->setIcon(QIcon::fromTheme(icon));
        KActionCollection::setDefaultShortcuts(action, shortcuts);
        return action;
    };
    // Planned for later milestones; present now so menus, toolbar and the
    // shortcut editor already have their final shape.
    const auto planned = [](QAction *action) {
        action->setEnabled(false);
    };

    // Defaults follow Gmail's keyboard shortcuts.
    m_compose = add(u"compose"_s, i18nc("@action", "New Message"), u"mail-message-new"_s, {Qt::Key_C, Qt::CTRL | Qt::Key_N});
    connect(m_compose, &QAction::triggered, this, &MainWindow::compose);
    const auto respondWith = [&](const QString &name, const QString &text, const QString &icon, Qt::Key key, Mail::Response response) {
        QAction *action = add(name, text, icon, {key});
        connect(action, &QAction::triggered, this, [this, response] {
            QCoro::connect(respond(response), this, [] { });
        });
        m_responseActions.append(action);
    };
    respondWith(u"reply"_s, i18nc("@action", "Reply"), u"mail-reply-sender"_s, Qt::Key_R, Mail::Response::Reply);
    respondWith(u"reply_all"_s, i18nc("@action", "Reply All"), u"mail-reply-all"_s, Qt::Key_A, Mail::Response::ReplyAll);
    respondWith(u"forward"_s, i18nc("@action", "Forward"), u"mail-forward"_s, Qt::Key_F, Mail::Response::Forward);
    planned(add(u"label_as"_s, i18nc("@action", "Label As…"), u"tag"_s, {Qt::Key_L}));
    planned(add(u"move_to"_s, i18nc("@action", "Move To…"), u"go-jump"_s, {Qt::Key_V}));
    planned(add(u"snooze"_s, i18nc("@action", "Snooze…"), u"chronometer"_s, {Qt::Key_B}));
    m_undo = KStandardAction::undo(this, &MainWindow::undo, ac);
    KActionCollection::setDefaultShortcuts(m_undo, {Qt::CTRL | Qt::Key_Z, Qt::Key_Z});
    m_undo->setEnabled(false);
    m_undoBar->addAction(m_undo);
    m_refresh = KStandardAction::redisplay(this, &MainWindow::refresh, ac);
    m_compose->setPriority(QAction::NormalPriority);

    const auto onSelection = [&](const QString &name,
                                 const QString &text,
                                 const QString &icon,
                                 const QList<QKeySequence> &shortcuts,
                                 const QStringList &addLabels,
                                 const QStringList &removeLabels,
                                 const KLocalizedString &done) {
        QAction *action = add(name, text, icon, shortcuts);
        connect(action, &QAction::triggered, this, [this, addLabels, removeLabels, done] {
            modifySelection(addLabels, removeLabels, done);
        });
        m_selectionActions.append(action);
        return action;
    };
    const QStringList trashAdd{L::Trash};
    const QStringList leaveInbox{L::Inbox};
    const KLocalizedString archived = ki18ncp("@info:status", "Archived a conversation", "Archived %1 conversations");
    const KLocalizedString trashed = ki18ncp("@info:status", "Moved a conversation to Trash", "Moved %1 conversations to Trash");
    QAction *archive = onSelection(u"archive"_s, i18nc("@action", "Archive"), u"archive-insert"_s, {Qt::Key_E, Qt::Key_Y}, {}, leaveInbox, archived);
    QAction *trash =
        onSelection(u"trash"_s, i18nc("@action", "Move to Trash"), u"edit-delete"_s, {Qt::Key_NumberSign, Qt::Key_Delete}, trashAdd, leaveInbox, trashed);
    // As in Mimestream and Apple Mail.
    m_list->setSwipeAction(ThreadListView::SwipeDirection::Right, {.action = archive, .background = KColorScheme::PositiveBackground});
    m_list->setSwipeAction(ThreadListView::SwipeDirection::Left, {.action = trash, .background = KColorScheme::NegativeBackground});
    connect(m_list,
            &ThreadListView::swiped,
            this,
            [this, archive, trash, trashAdd, leaveInbox, archived, trashed](const QModelIndex &index, ThreadListView::SwipeDirection direction) {
                const bool toArchive = direction == ThreadListView::SwipeDirection::Right;
                // The open thread goes as it would from the keyboard, and the next
                // one opens in its place.
                if (m_list->selectionModel()->selectedRows() == QModelIndexList{index}) {
                    (toArchive ? archive : trash)->trigger();
                    return;
                }
                // Any other row goes without being opened, so it is not marked read
                // and what the user is reading stays put.
                remember((toArchive ? archived : trashed).subs(1).toString(),
                         modifyThreads({m_filter->threadId(index)}, toArchive ? QStringList{} : trashAdd, leaveInbox));
            });
    onSelection(u"spam"_s,
                i18nc("@action", "Report Spam"),
                u"mail-mark-junk"_s,
                {Qt::Key_Exclam},
                {L::Spam},
                {L::Inbox},
                ki18ncp("@info:status", "Reported a conversation as spam", "Reported %1 conversations as spam"));
    onSelection(u"mark_read"_s,
                i18nc("@action", "Mark as Read"),
                u"mail-mark-read"_s,
                {Qt::SHIFT | Qt::Key_I},
                {},
                {L::Unread},
                ki18ncp("@info:status", "Marked a conversation as read", "Marked %1 conversations as read"));
    onSelection(u"mark_unread"_s,
                i18nc("@action", "Mark as Unread"),
                u"mail-mark-unread"_s,
                {Qt::SHIFT | Qt::Key_U},
                {L::Unread},
                {},
                ki18ncp("@info:status", "Marked a conversation as unread", "Marked %1 conversations as unread"));

    m_star = new KToggleAction(QIcon::fromTheme(u"starred"_s), i18nc("@action", "Star"), this);
    ac->addAction(u"star"_s, m_star);
    KActionCollection::setDefaultShortcut(m_star, Qt::Key_S);
    connect(m_star, &QAction::triggered, this, [this](bool checked) {
        modifySelection(checked ? QStringList{L::Starred} : QStringList{},
                        checked ? QStringList{} : QStringList{L::Starred},
                        checked ? ki18ncp("@info:status", "Starred a conversation", "Starred %1 conversations")
                                : ki18ncp("@info:status", "Removed the star from a conversation", "Removed the star from %1 conversations"));
    });
    m_selectionActions.append(m_star);

    // The toolbar shows text only for New Message, like Mimestream.
    for (QAction *action : std::as_const(m_selectionActions)) {
        action->setPriority(QAction::LowPriority);
    }
    for (const auto &name : {u"label_as"_s, u"move_to"_s, u"snooze"_s}) {
        ac->action(name)->setPriority(QAction::LowPriority);
    }

    const auto go = [&](const QString &name, const QString &text, const QString &icon, Qt::Key key, Sidebar::Mailbox mailbox) {
        QAction *action = add(name, text, icon, {QKeySequence(Qt::Key_G, key)});
        connect(action, &QAction::triggered, this, [this, mailbox] {
            m_sidebar->select(mailbox);
        });
    };
    go(u"go_inbox"_s, i18nc("@action go to mailbox", "Inbox"), u"mail-folder-inbox"_s, Qt::Key_I, Sidebar::Mailbox::Inbox);
    go(u"go_starred"_s, i18nc("@action go to mailbox", "Starred"), u"starred"_s, Qt::Key_S, Sidebar::Mailbox::Starred);
    go(u"go_sent"_s, i18nc("@action go to mailbox", "Sent"), u"mail-folder-sent"_s, Qt::Key_T, Sidebar::Mailbox::Sent);
    go(u"go_drafts"_s, i18nc("@action go to mailbox", "Drafts"), u"document-edit"_s, Qt::Key_D, Sidebar::Mailbox::Drafts);
    go(u"go_all_mail"_s, i18nc("@action go to mailbox", "All Mail"), u"folder-mail"_s, Qt::Key_A, Sidebar::Mailbox::AllMail);

    connect(add(u"next_thread"_s, i18nc("@action", "Next Conversation"), u"go-down"_s, {Qt::Key_J}), &QAction::triggered, this, [this] {
        moveCurrent(1);
    });
    connect(add(u"previous_thread"_s, i18nc("@action", "Previous Conversation"), u"go-up"_s, {Qt::Key_K}), &QAction::triggered, this, [this] {
        moveCurrent(-1);
    });

    auto *search = new QWidgetAction(this);
    search->setText(i18nc("@action", "Search"));
    search->setDefaultWidget(m_search);
    ac->addAction(u"search_field"_s, search);
    const auto focusSearch = [this] {
        m_search->setFocus();
        m_search->selectAll();
    };
    KStandardAction::find(this, focusSearch, ac);
    connect(add(u"focus_search"_s, i18nc("@action", "Search Mail"), u"search"_s, {Qt::Key_Slash}), &QAction::triggered, this, focusSearch);
    // Enabled only while there is something to clear, so Escape is free otherwise.
    m_clearSearch = add(u"clear_search"_s, i18nc("@action", "Clear Search"), u"edit-clear"_s, {Qt::Key_Escape});
    m_clearSearch->setEnabled(false);
    connect(m_clearSearch, &QAction::triggered, m_search, &QLineEdit::clear);

    KStandardAction::selectAll(m_list, &QAbstractItemView::selectAll, ac);
    KStandardAction::quit(this, &QWidget::close, ac);
    m_signOut = add(u"sign_out"_s, i18nc("@action", "Sign Out"), u"system-log-out"_s, {});
    connect(m_signOut, &QAction::triggered, this, [this] {
        QCoro::connect(signOut(), this, [] { });
    });

    auto *showSidebar = new KToggleAction(QIcon::fromTheme(u"view-sidetree"_s), i18nc("@action", "Show Sidebar"), this);
    showSidebar->setChecked(true);
    ac->addAction(u"show_sidebar"_s, showSidebar);
    KActionCollection::setDefaultShortcut(showSidebar, Qt::Key_F9);
    connect(showSidebar, &QAction::toggled, m_sidebar, &QWidget::setVisible);

    auto *loadImages = new KToggleAction(QIcon::fromTheme(u"view-preview"_s), i18nc("@action", "Load Remote Images Automatically"), this);
    loadImages->setChecked(RemoteImages::loadAutomatically());
    ac->addAction(u"load_remote_images"_s, loadImages);
    connect(loadImages, &QAction::toggled, this, [this](bool load) {
        RemoteImages::setLoadAutomatically(load);
        m_reader->loadRemoteImages();
    });

    auto *showMenubar = KStandardAction::showMenubar(
        this,
        [this](bool show) {
            menuBar()->setVisible(show);
        },
        ac);
    auto *hamburger = KStandardAction::hamburgerMenu(nullptr, nullptr, ac);
    hamburger->setMenuBar(menuBar());
    hamburger->setShowMenuBarAction(showMenubar);

    updateActions();
}

void MainWindow::updateActions()
{
    m_compose->setEnabled(m_pages->currentWidget() == m_mailbox);
    m_signOut->setEnabled(isOnline());
    m_refresh->setEnabled(isOnline());
    const QStringList ids = selectedThreadIds();
    for (QAction *action : std::as_const(m_selectionActions)) {
        action->setEnabled(!ids.isEmpty());
    }
    for (QAction *action : std::as_const(m_responseActions)) {
        action->setEnabled(ids.size() == 1);
    }
    m_star->setChecked(!ids.isEmpty() && std::ranges::all_of(ids, [this](const QString &id) {
        return m_threads->find(id)->hasLabel(L::Starred);
    }));
}

ComposerWindow *MainWindow::openComposer()
{
    // A plain lambda forwarding to the member coroutine: a capturing
    // coroutine lambda would dangle once std::function copies it.
    auto *composer = new ComposerWindow(
        [this](Mail::OutgoingMessage message) {
            return sendMessage(std::move(message));
        },
        this);
    composer->show();
    return composer;
}

void MainWindow::compose()
{
    openComposer();
}

QCoro::Task<> MainWindow::respond(Mail::Response response)
{
    const QStringList ids = selectedThreadIds();
    if (ids.size() != 1) {
        co_return;
    }
    // A copy: the model may change while the body downloads.
    const Mail::Thread thread = *m_threads->find(ids.constFirst());
    const Mail::Message *found = Mail::respondedMessage(thread);
    if (!found) {
        co_return;
    }
    const Mail::Message original = *found;

    QStringList problems;
    Mail::Body body = original.body.value_or(Mail::Body{});
    QList<Mail::OutgoingAttachment> attachments;
    if (m_account) {
        const ActivityGuard activity = startActivity(i18nc("@info:status", "Loading the message…"));
        if (!original.body) {
            const Gmail::Result<QJsonObject> message = co_await m_account->client().message(original.id);
            if (message) {
                body = Gmail::parseBody(*message);
            } else {
                problems.append(i18nc("@info", "The original text could not be loaded: %1", message.error().message));
            }
        }
        if (response == Mail::Response::Forward) {
            for (const auto &attachment : std::as_const(body.attachments)) {
                const Gmail::Result<QByteArray> data = co_await m_account->client().attachment(original.id, attachment.id, {});
                if (!data) {
                    problems.append(i18nc("@info", "“%1” could not be attached: %2", attachment.name, data.error().message));
                    continue;
                }
                attachments.append({.name = attachment.name, .mimeType = attachment.mimeType, .data = *data});
            }
        }
    } else if (response == Mail::Response::Forward && !body.attachments.isEmpty()) {
        problems.append(i18nc("@info", "The demo mailbox has no attachment contents to forward."));
    }

    Mail::OutgoingMessage message = Mail::respond(thread, original, body, response, {m_address});
    message.attachments = std::move(attachments);
    ComposerWindow *composer = openComposer();
    composer->setMessage(message);
    if (!problems.isEmpty()) {
        composer->showWarning(problems.join(u'\n'));
    }
}

QCoro::Task<Gmail::Result<void>> MainWindow::sendMessage(Mail::OutgoingMessage message)
{
    if (!m_account) {
        const Mail::Thread *thread = m_threads->find(message.threadId);
        m_threads->mergeThreads({Demo::withSent(thread ? *thread : Mail::Thread{}, message, QDateTime::currentDateTime())});
        co_return {};
    }
    const ActivityGuard activity = startActivity(i18nc("@info:status", "Sending message…"));
    const Gmail::Result<Gmail::SentMessage> sent = co_await m_account->client().sendMessage(Mail::toMime(message), message.threadId);
    if (!sent) {
        co_return std::unexpected(sent.error());
    }
    // Live updates would bring it in too, but only with the next poll.
    const Gmail::Result<QList<Mail::Thread>> threads = co_await Sync::threads(m_account->client(), {sent->threadId});
    if (threads) {
        m_threads->mergeThreads(*threads);
    }
    co_return {};
}

void MainWindow::showCurrentThread()
{
    const QModelIndexList rows = m_list->selectionModel()->selectedRows();
    if (rows.size() != 1) {
        m_reader->clear();
        return;
    }
    const Mail::Thread &thread = *m_threads->find(m_filter->threadId(rows.constFirst()));
    if (thread.id == m_reader->threadId()) {
        return;
    }
    m_reader->setThread(thread);
    // Opening a conversation reads it, as in Gmail and Mimestream.
    if (thread.hasLabel(L::Unread)) {
        modifyThreads({thread.id}, {}, {L::Unread});
    }
}

QStringList MainWindow::selectedThreadIds() const
{
    QStringList ids;
    const QModelIndexList rows = m_list->selectionModel()->selectedRows();
    for (const QModelIndex &index : rows) {
        ids.append(m_filter->threadId(index));
    }
    return ids;
}

void MainWindow::modifySelection(const QStringList &add, const QStringList &remove, const KLocalizedString &done)
{
    const QModelIndexList rows = m_list->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
        return;
    }
    const int firstRow = std::ranges::min(rows, {}, &QModelIndex::row).row();
    {
        // Threads leave the mailbox one at a time. Reacting to each step
        // would open the last selected thread on its way out and mark it
        // read in Gmail.
        const QScopedValueRollback modifying(m_modifyingSelection, true);
        const QStringList ids = selectedThreadIds();
        remember(done.subs(ids.size()).toString(), modifyThreads(ids, add, remove));
    }
    updateActions();
    showCurrentThread();

    // When the threads left this mailbox, continue with the next (older) one,
    // which now sits at the same row, like Gmail does after archiving.
    if (m_list->selectionModel()->selectedRows().isEmpty() && m_filter->rowCount() > 0) {
        m_list->setCurrentIndex(m_filter->index(std::min(firstRow, m_filter->rowCount() - 1), 0));
    }
}

ThreadListModel::LabelEdit MainWindow::modifyThreads(const QStringList &threadIds, const QStringList &add, const QStringList &remove)
{
    const ThreadListModel::LabelEdit edit = m_threads->modifyLabels(threadIds, add, remove);
    // The demo mailbox has no Gmail to refuse the change.
    if (!isOnline()) {
        m_threads->confirmEdit(edit.id);
        return edit;
    }
    ++m_editsSent;
    QCoro::connect(sendLabelEdit(edit, add, remove), this, [] { });
    return edit;
}

QCoro::Task<> MainWindow::sendLabelEdit(ThreadListModel::LabelEdit edit, QStringList add, QStringList remove)
{
    const QString email = m_account->email();
    // One thread costs a fifth of the quota with threads.modify, which also
    // reaches messages that arrived since the thread was loaded. Several take
    // one batchModify, rather than a request per thread.
    const Gmail::Result<void> sent = edit.threadIds.size() == 1 ? co_await m_account->client().modifyThread(edit.threadIds.constFirst(), add, remove)
                                                                : co_await m_account->client().modifyMessages(edit.messageIds, add, remove);
    if (m_account->email() != email) {
        co_return;
    }
    settleEdit(edit.id, sent);
}

QCoro::Task<> MainWindow::sendMessageLabels(ThreadListModel::LabelEdit edit, QList<Mail::LabelChange> changes)
{
    const QString email = m_account->email();
    // Messages that change alike share a batchModify.
    QMap<std::pair<QStringList, QStringList>, QStringList> groups;
    for (Mail::LabelChange &change : changes) {
        std::ranges::sort(change.add);
        std::ranges::sort(change.remove);
        groups[{change.add, change.remove}].append(change.messageId);
    }
    Gmail::Result<void> sent;
    for (auto it = groups.cbegin(); it != groups.cend() && sent; ++it) {
        sent = co_await m_account->client().modifyMessages(it.value(), it.key().first, it.key().second);
    }
    if (m_account->email() != email) {
        co_return;
    }
    settleEdit(edit.id, sent);
}

void MainWindow::settleEdit(quint64 id, const Gmail::Result<void> &sent)
{
    if (!sent) {
        m_threads->revertEdit(id);
        m_banner->showWarning(MailboxBanner::Source::Actions, i18nc("@info", "Could not save the change to Gmail, so it was undone: %1", sent.error().message));
        return;
    }
    m_threads->confirmEdit(id);
    m_banner->clearWarning(MailboxBanner::Source::Actions);
}

void MainWindow::remember(const QString &done, const ThreadListModel::LabelEdit &edit)
{
    if (edit.undo.isEmpty()) {
        return;
    }
    m_undoSteps.append(edit.undo);
    m_undo->setEnabled(true);
    m_undoBar->setText(done);
    m_undoBar->animatedShow();
    m_undoTimer->start();
}

void MainWindow::undo()
{
    if (m_undoSteps.isEmpty()) {
        return;
    }
    const QList<Mail::LabelChange> changes = m_undoSteps.takeLast();
    m_undo->setEnabled(!m_undoSteps.isEmpty());
    m_undoTimer->stop();
    m_undoBar->animatedHide();
    const ThreadListModel::LabelEdit edit = m_threads->modifyMessageLabels(changes);
    if (!isOnline()) {
        m_threads->confirmEdit(edit.id);
        return;
    }
    ++m_editsSent;
    QCoro::connect(sendMessageLabels(edit, changes), this, [] { });
}

void MainWindow::moveCurrent(int delta)
{
    if (m_filter->rowCount() == 0) {
        return;
    }
    const int row = std::clamp(m_list->currentIndex().row() + delta, 0, m_filter->rowCount() - 1);
    m_list->setCurrentIndex(m_filter->index(row, 0));
}

}
