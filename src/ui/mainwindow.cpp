// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include "gmail/account.h"
#include "gmail/parse.h"
#include "mail/labels.h"
#include "readerview.h"
#include "sidebar.h"
#include "threaddelegate.h"
#include "threadlistmodel.h"
#include "welcomepage.h"

#include <KActionCollection>
#include <KConfigGroup>
#include <KHamburgerMenu>
#include <KLocalizedString>
#include <KMessageWidget>
#include <KSharedConfig>
#include <KStandardAction>
#include <KToggleAction>
#include <KXMLGUIFactory>

#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMenuBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <ranges>
#include <vector>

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

/// The first page of Inbox threads with their metadata, newest first. The
/// client is copied so the coroutine never holds a reference across co_await.
QCoro::Task<Gmail::Result<QList<Mail::Thread>>> newestInboxThreads(Gmail::Client client)
{
    constexpr int pageSize = 25;
    // threads.get costs 10 of the 250 quota units Gmail allows per user per
    // second, so a whole page at once would be throttled.
    constexpr int concurrent = 10;

    const Gmail::Result<Gmail::ThreadPage> page = co_await client.threads(L::Inbox, {}, pageSize);
    if (!page) {
        co_return std::unexpected(page.error());
    }
    QList<Mail::Thread> threads;
    for (const auto chunk : page->threadIds | std::views::chunk(concurrent)) {
        // QCoro tasks start eagerly, so the whole chunk is in flight before the first co_await.
        std::vector<QCoro::Task<Gmail::Result<QJsonObject>>> pending;
        for (const QString &id : chunk) {
            pending.push_back(client.thread(id));
        }
        for (auto &task : pending) {
            const Gmail::Result<QJsonObject> thread = co_await std::move(task);
            if (!thread) {
                co_return std::unexpected(thread.error());
            }
            threads.append(Gmail::parseThread(*thread));
        }
    }
    co_return threads;
}
}

MainWindow::MainWindow(Gmail::Account *account, QWidget *parent)
    : KXmlGuiWindow(parent)
    , m_account(account)
    , m_threads(new ThreadListModel(this))
    , m_filter(new ThreadFilterModel(m_threads, this))
    , m_pages(new QStackedWidget(this))
    , m_welcome(new WelcomePage(m_pages))
    , m_mailbox(new QWidget(m_pages))
    , m_banner(new KMessageWidget(m_mailbox))
    , m_sidebar(new Sidebar(m_threads, this))
    , m_list(new QListView(this))
    , m_reader(new ReaderView(this))
    , m_splitter(new QSplitter(this))
    , m_search(new QLineEdit(this))
{
    m_list->setModel(m_filter);
    m_list->setItemDelegate(new ThreadDelegate(m_list));
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // Rows are all the same height, which keeps scrolling fast with 50k threads.
    m_list->setUniformItemSizes(true);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setContextMenuPolicy(Qt::CustomContextMenu);

    m_splitter->addWidget(m_sidebar);
    m_splitter->addWidget(m_list);
    m_splitter->addWidget(m_reader);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setStretchFactor(2, 1);

    m_banner->setWordWrap(true);
    m_banner->setPosition(KMessageWidget::Header);
    m_banner->hide();
    auto *mailboxLayout = new QVBoxLayout(m_mailbox);
    mailboxLayout->setContentsMargins(0, 0, 0, 0);
    mailboxLayout->setSpacing(0);
    mailboxLayout->addWidget(m_banner);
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
        m_filter->setQuery(query);
        setCaption(title);
        m_list->setCurrentIndex(m_filter->index(0, 0));
        showCurrentThread();
    });
    connect(m_list->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        updateActions();
        showCurrentThread();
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
    connect(m_search, &QLineEdit::textChanged, m_filter, &ThreadFilterModel::setSearchText);
    connect(m_search, &QLineEdit::returnPressed, m_list, qOverload<>(&QWidget::setFocus));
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
    m_threads->setThreads(std::move(threads));
    m_reader->setLabelNames(readerLabelNames(labels));
    m_reader->clear();
    m_sidebar->setAccount(account, labels);
    m_pages->setCurrentWidget(m_mailbox);
    m_sidebar->select(Sidebar::Mailbox::Inbox);
    m_list->setFocus();
    updateActions();
}

void MainWindow::showWelcome(const QString &error)
{
    m_banner->hide();
    m_pages->setCurrentWidget(m_welcome);
    setCaption(i18nc("@title:window", "Welcome"));
    if (error.isEmpty()) {
        m_welcome->reset();
    } else {
        m_welcome->setError(error);
    }
    updateActions();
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
    Gmail::Client &client = m_account->client();
    const Gmail::Result<QList<QJsonObject>> labels = co_await client.labels();
    showMailbox(profile.emailAddress, labels ? Gmail::parseUserLabels(*labels) : QList<Mail::Label>{}, {});
    if (!labels) {
        showWarning(i18nc("@info", "Could not load your labels: %1", labels.error().message));
        co_return;
    }

    const Gmail::Result<QList<Mail::Thread>> inbox = co_await newestInboxThreads(client);
    // The user may have signed out while the threads were downloading.
    if (m_account->email() != profile.emailAddress) {
        co_return;
    }
    if (!inbox) {
        showWarning(i18nc("@info", "Could not download your Inbox: %1", inbox.error().message));
        co_return;
    }
    m_threads->setThreads(*inbox);
    // Until sync lands (#9), say plainly why only part of the mailbox is here.
    m_banner->setMessageType(KMessageWidget::Information);
    m_banner->setText(i18ncp("@info",
                             "Showing your newest Inbox conversation. Downloading the rest of your %2 conversations is not implemented yet.",
                             "Showing your %1 newest Inbox conversations. Downloading the rest of your %2 conversations is not implemented yet.",
                             inbox->size(),
                             profile.threadsTotal));
    m_banner->animatedShow();
}

void MainWindow::showWarning(const QString &text)
{
    m_banner->setMessageType(KMessageWidget::Warning);
    m_banner->setText(text);
    m_banner->animatedShow();
}

QCoro::Task<> MainWindow::signOut()
{
    co_await m_account->signOut();
    showMailbox({}, {}, {});
    showWelcome();
}

QListView *MainWindow::threadList() const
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
    planned(add(u"compose"_s, i18nc("@action", "New Message"), u"mail-message-new"_s, {Qt::Key_C, Qt::CTRL | Qt::Key_N}));
    planned(add(u"reply"_s, i18nc("@action", "Reply"), u"mail-reply-sender"_s, {Qt::Key_R}));
    planned(add(u"reply_all"_s, i18nc("@action", "Reply All"), u"mail-reply-all"_s, {Qt::Key_A}));
    planned(add(u"forward"_s, i18nc("@action", "Forward"), u"mail-forward"_s, {Qt::Key_F}));
    planned(add(u"label_as"_s, i18nc("@action", "Label As…"), u"tag"_s, {Qt::Key_L}));
    planned(add(u"move_to"_s, i18nc("@action", "Move To…"), u"go-jump"_s, {Qt::Key_V}));
    planned(add(u"snooze"_s, i18nc("@action", "Snooze…"), u"chronometer"_s, {Qt::Key_B}));
    planned(KStandardAction::undo(this, [] { }, ac));
    KActionCollection::setDefaultShortcuts(ac->action(KStandardAction::name(KStandardAction::Undo)), {Qt::CTRL | Qt::Key_Z, Qt::Key_Z});
    planned(KStandardAction::redisplay(this, [] { }, ac));
    ac->action(u"compose"_s)->setPriority(QAction::NormalPriority);

    const auto onSelection = [&](const QString &name,
                                 const QString &text,
                                 const QString &icon,
                                 const QList<QKeySequence> &shortcuts,
                                 const QStringList &addLabels,
                                 const QStringList &removeLabels) {
        QAction *action = add(name, text, icon, shortcuts);
        connect(action, &QAction::triggered, this, [this, addLabels, removeLabels] {
            modifySelection(addLabels, removeLabels);
        });
        m_selectionActions.append(action);
        return action;
    };
    onSelection(u"archive"_s, i18nc("@action", "Archive"), u"archive-insert"_s, {Qt::Key_E, Qt::Key_Y}, {}, {L::Inbox});
    onSelection(u"trash"_s, i18nc("@action", "Move to Trash"), u"edit-delete"_s, {Qt::Key_NumberSign, Qt::Key_Delete}, {L::Trash}, {L::Inbox});
    onSelection(u"spam"_s, i18nc("@action", "Report Spam"), u"mail-mark-junk"_s, {Qt::Key_Exclam}, {L::Spam}, {L::Inbox});
    onSelection(u"mark_read"_s, i18nc("@action", "Mark as Read"), u"mail-mark-read"_s, {Qt::SHIFT | Qt::Key_I}, {}, {L::Unread});
    onSelection(u"mark_unread"_s, i18nc("@action", "Mark as Unread"), u"mail-mark-unread"_s, {Qt::SHIFT | Qt::Key_U}, {L::Unread}, {});

    m_star = new KToggleAction(QIcon::fromTheme(u"starred"_s), i18nc("@action", "Star"), this);
    ac->addAction(u"star"_s, m_star);
    KActionCollection::setDefaultShortcut(m_star, Qt::Key_S);
    connect(m_star, &QAction::triggered, this, [this](bool checked) {
        modifySelection(checked ? QStringList{L::Starred} : QStringList{}, checked ? QStringList{} : QStringList{L::Starred});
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
    m_signOut->setEnabled(m_account && m_account->hasSavedSession() && m_pages->currentWidget() == m_mailbox);
    const QStringList ids = selectedThreadIds();
    for (QAction *action : std::as_const(m_selectionActions)) {
        action->setEnabled(!ids.isEmpty());
    }
    m_star->setChecked(!ids.isEmpty() && std::ranges::all_of(ids, [this](const QString &id) {
        return m_threads->find(id)->hasLabel(L::Starred);
    }));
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
        m_threads->modifyLabels({thread.id}, {}, {L::Unread});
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

void MainWindow::modifySelection(const QStringList &add, const QStringList &remove)
{
    const QModelIndexList rows = m_list->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
        return;
    }
    const int firstRow = std::ranges::min(rows, {}, &QModelIndex::row).row();
    m_threads->modifyLabels(selectedThreadIds(), add, remove);

    // When the threads left this mailbox, continue with the next (older) one,
    // which now sits at the same row, like Gmail does after archiving.
    if (m_list->selectionModel()->selectedRows().isEmpty() && m_filter->rowCount() > 0) {
        m_list->setCurrentIndex(m_filter->index(std::min(firstRow, m_filter->rowCount() - 1), 0));
    }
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
