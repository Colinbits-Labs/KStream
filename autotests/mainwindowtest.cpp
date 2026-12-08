// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "ui/mainwindow.h"

#include "demo/demomailbox.h"
#include "fakegmail.h"
#include "gmail/account.h"
#include "gmail/client.h"
#include "mail/labels.h"
#include "ui/composerwindow.h"
#include "ui/mailboxbanner.h"
#include "ui/mailview.h"
#include "ui/readerview.h"
#include "ui/remoteimages.h"
#include "ui/sidebar.h"
#include "ui/threadlistmodel.h"
#include "ui/threadlistview.h"

#include <KActionCollection>
#include <KLocalizedString>
#include <KMessageWidget>
#include <KPIMTextEdit/RichTextComposer>
#include <KPIMTextEdit/RichTextComposerControler>
#include <KSharedConfig>
#include <KStandardAction>
#include <KXMLGUIFactory>

#include <QApplication>
#include <QIcon>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QWheelEvent>

#include <algorithm>
#include <memory>
#include <vector>

using namespace Qt::StringLiterals;
using namespace KStream;
namespace L = Mail::Labels;

class MainWindowTest : public QObject
{
    Q_OBJECT

private:
    FakeGmail m_gmail;
    // Declared before the window, which uses it until it is destroyed.
    std::unique_ptr<Gmail::Account> m_account;
    std::unique_ptr<Ui::MainWindow> m_window;

    [[nodiscard]] QAction *action(const QString &name) const
    {
        QAction *a = m_window->actionCollection()->action(name);
        if (!a) {
            qFatal("missing action %s", qPrintable(name));
        }
        return a;
    }

    /// Replaces the demo window with one signed in to the fake Gmail, which
    /// starts loading its labels and Inbox.
    void openSignedIn()
    {
        m_account = std::make_unique<Gmail::Account>(u"ada@example.com"_s, m_gmail.client());
        m_window = std::make_unique<Ui::MainWindow>(m_account.get());
        m_window->show();
        const Gmail::Profile profile{.emailAddress = u"ada@example.com"_s, .messagesTotal = 1234, .threadsTotal = 567, .historyId = u"98765"_s};
        QCoro::connect(m_window->openAccount(profile), m_window.get(), [] { });
    }

    /// openSignedIn(), then waits for the Inbox and for every label change
    /// so far to reach the fake, and forgets them.
    void openSignedInAndSettle()
    {
        openSignedIn();
        QTRY_COMPARE(m_window->threadList()->model()->rowCount(), 3);
        settle();
        m_gmail.posts.clear();
    }

    /// Waits until Gmail has answered every label change.
    void settle() const
    {
        QTRY_VERIFY(!m_window->threads()->hasPendingEdits());
    }

    void select(int row) const
    {
        m_window->threadList()->setCurrentIndex(m_window->threadList()->model()->index(row, 0));
    }

    /// The bodies of the label changes posted to @p path.
    [[nodiscard]] QList<QJsonObject> postsTo(const QString &path) const
    {
        QList<QJsonObject> bodies;
        for (const auto &post : m_gmail.posts) {
            if (post.path == path) {
                bodies.append(post.body);
            }
        }
        return bodies;
    }

    [[nodiscard]] static QJsonObject labelChange(const QStringList &add, const QStringList &remove)
    {
        return {{u"addLabelIds"_s, QJsonArray::fromStringList(add)}, {u"removeLabelIds"_s, QJsonArray::fromStringList(remove)}};
    }

    /// Triggers New Message and returns the composer it opened.
    [[nodiscard]] Ui::ComposerWindow *compose() const
    {
        action(u"compose"_s)->trigger();
        auto *composer = m_window->findChild<Ui::ComposerWindow *>();
        if (!composer) {
            qFatal("New Message opened no composer");
        }
        return composer;
    }

    /// Waits for the composer that Reply, Reply All or Forward opens once the
    /// original has loaded.
    [[nodiscard]] Ui::ComposerWindow *awaitComposer() const
    {
        Ui::ComposerWindow *composer = nullptr;
        const bool opened = QTest::qWaitFor([&] {
            composer = m_window->findChild<Ui::ComposerWindow *>();
            return composer != nullptr;
        });
        if (!opened) {
            qFatal("no composer opened");
        }
        return composer;
    }

    [[nodiscard]] QAction *undoAction() const
    {
        return action(KStandardAction::name(KStandardAction::Undo));
    }

    [[nodiscard]] KMessageWidget *undoBar() const
    {
        const auto bars = m_window->findChildren<KMessageWidget *>();
        const auto bar = std::ranges::find_if(bars, [this](const KMessageWidget *widget) {
            return widget->actions().contains(undoAction());
        });
        return bar == bars.end() ? nullptr : *bar;
    }

    /// The messages posted to messages.send, parsed.
    [[nodiscard]] std::vector<std::unique_ptr<const KMime::Message>> sentMessages() const
    {
        std::vector<std::unique_ptr<const KMime::Message>> sent;
        const QList<QJsonObject> bodies = postsTo(u"messages/send"_s);
        for (const auto &body : bodies) {
            sent.push_back(parseMime(QByteArray::fromBase64(body[u"raw"_s].toString().toLatin1(), QByteArray::Base64UrlEncoding)));
        }
        return sent;
    }

    [[nodiscard]] qsizetype secondPageRequests() const
    {
        return std::ranges::count_if(m_gmail.queries, [](const QUrlQuery &query) {
            return query.queryItemValue(u"pageToken"_s) == u"page-2"_s;
        });
    }

    /// Waits for every download to finish, so none resumes into a window
    /// the test has destroyed.
    void waitUntilIdle() const
    {
        const auto *footer = m_window->findChild<QWidget *>(u"activityFooter"_s);
        QTRY_VERIFY(footer->findChild<QLabel *>()->text().startsWith(u"Updated"_s));
    }

    /// Sends a touchpad scroll event over @p row, as two fingers moving by
    /// @p fingers would. With @p natural scrolling, Plasma's touchpad default,
    /// the deltas point the way the fingers move; without, the other way.
    void scrollOver(int row, Qt::ScrollPhase phase, QPoint fingers = {}, bool natural = true) const
    {
        auto *list = m_window->threadList();
        const QPointF pos = list->visualRect(list->model()->index(row, 0)).center();
        const QPoint pixels = natural ? fingers : -fingers;
        QWheelEvent event(pos, list->viewport()->mapToGlobal(pos), pixels, pixels, Qt::NoButton, Qt::NoModifier, phase, natural);
        QApplication::sendEvent(list->viewport(), &event);
    }

    /// A whole two-finger gesture over @p row that travels @p distance in
    /// steps, followed by the kinetic tail some platforms send after it.
    void swipe(int row, QPoint distance, bool natural = true) const
    {
        constexpr int steps = 10;
        scrollOver(row, Qt::ScrollBegin, {}, natural);
        for (int i = 0; i < steps; ++i) {
            scrollOver(row, Qt::ScrollUpdate, distance / steps, natural);
        }
        scrollOver(row, Qt::ScrollEnd, {}, natural);
        scrollOver(row, Qt::ScrollMomentum, distance / steps, natural);
        scrollOver(row, Qt::ScrollEnd, {}, natural);
    }

    [[nodiscard]] int listWidth() const
    {
        return m_window->threadList()->viewport()->width();
    }

    [[nodiscard]] Ui::MailboxBanner *banner() const
    {
        return m_window->findChild<Ui::MailboxBanner *>();
    }

    [[nodiscard]] QString idAt(int row) const
    {
        return m_window->threadList()->model()->index(row, 0).data(Ui::ThreadListModel::ThreadIdRole).toString();
    }

private Q_SLOTS:
    void initTestCase()
    {
        // Keeps KXmlGui and KConfig away from the user's real config files.
        QStandardPaths::setTestModeEnabled(true);
        KLocalizedString::setApplicationDomain("kstream");
    }

    void init()
    {
        m_window = std::make_unique<Ui::MainWindow>(nullptr);
        auto mailbox = Demo::generate(120, QDateTime::currentDateTime());
        m_window->showMailbox(mailbox.account, mailbox.labels, std::move(mailbox.threads));
        m_window->show();
    }

    void cleanup()
    {
        m_window.reset();
        m_account.reset();
        m_gmail.clear();
        KSharedConfig::openConfig()->deleteGroup(u"RemoteImages"_s);
    }

    void showsWelcomeWithoutAccount()
    {
        Ui::MainWindow window(nullptr);
        window.start();
        QVERIFY(window.windowTitle().contains(u"Welcome"_s));
        QVERIFY(!window.actionCollection()->action(u"sign_out"_s)->isEnabled());
    }

    void signedInWindowLoadsInboxAndCounts()
    {
        openSignedIn();
        QTRY_COMPARE(m_window->threadList()->model()->rowCount(), 3);
        QVERIFY(m_window->windowTitle().contains(u"Inbox"_s));
        QVERIFY(action(KStandardAction::name(KStandardAction::Redisplay))->isEnabled());
        auto *sidebar = m_window->findChild<Ui::Sidebar *>();
        QVERIFY(sidebar);
        const QModelIndex inbox = sidebar->model()->index(0, 0, sidebar->model()->index(0, 0));
        // FakeGmail reports a label's id length as its unread count.
        QTRY_COMPARE(inbox.data(Ui::Sidebar::CountRole).toInt(), 5);
    }

    void openingAnUnreadThreadMarksItReadInGmail()
    {
        openSignedInAndSettle();
        const QString id = idAt(1);
        QVERIFY(m_window->threads()->find(id)->hasLabel(L::Unread));
        select(1);
        QVERIFY(!m_window->threads()->find(id)->hasLabel(L::Unread));
        QTRY_COMPARE(postsTo(u"threads/%1/modify"_s.arg(id)), QList<QJsonObject>{labelChange({}, {L::Unread})});
        settle();
        QVERIFY(!m_window->threads()->find(id)->hasLabel(L::Unread));
    }

    void archiveIsSentAsThreadsModify()
    {
        openSignedInAndSettle();
        select(0);
        settle();
        const QString id = idAt(0);
        m_gmail.posts.clear();
        action(u"archive"_s)->trigger();
        QVERIFY(!m_window->threads()->find(id)->hasLabel(L::Inbox));
        QCOMPARE(m_window->threadList()->model()->rowCount(), 2);
        settle();
        QCOMPARE(postsTo(u"threads/%1/modify"_s.arg(id)), QList<QJsonObject>{labelChange({}, {L::Inbox})});
        QVERIFY(postsTo(u"messages/batchModify"_s).isEmpty());
        QVERIFY(!m_window->threads()->find(id)->hasLabel(L::Inbox));
    }

    void swipeRightArchivesWithoutOpening()
    {
        openSignedInAndSettle();
        select(0);
        settle();
        m_gmail.posts.clear();
        const QString open = idAt(0);
        const QString id = idAt(1);
        swipe(1, {listWidth() / 2, 0});
        QCOMPARE(m_window->threadList()->model()->rowCount(), 2);
        settle();
        // Only the archive: the swiped thread was never opened and marked read.
        QCOMPARE(m_gmail.posts.size(), 1);
        QCOMPARE(postsTo(u"threads/%1/modify"_s.arg(id)), QList<QJsonObject>{labelChange({}, {L::Inbox})});
        QVERIFY(m_window->threads()->find(id)->hasLabel(L::Unread));
        QCOMPARE(m_window->reader()->threadId(), open);
        // The kinetic tail landed on the next thread without acting on it.
        QCOMPARE(m_window->threadList()->model()->rowCount(), 2);
    }

    void swipeLeftTrashes()
    {
        openSignedInAndSettle();
        const QString id = idAt(1);
        swipe(1, {-listWidth() / 2, 0});
        QCOMPARE(m_window->threadList()->model()->rowCount(), 2);
        settle();
        QVERIFY(postsTo(u"threads/%1/modify"_s.arg(id)).contains(labelChange({L::Trash}, {L::Inbox})));
    }

    void swipeFollowsFingersWithoutNaturalScrolling()
    {
        openSignedInAndSettle();
        const QString id = idAt(1);
        swipe(1, {listWidth() / 2, 0}, false);
        settle();
        QCOMPARE(postsTo(u"threads/%1/modify"_s.arg(id)), QList<QJsonObject>{labelChange({}, {L::Inbox})});
    }

    void swipingTheOpenThreadOpensTheNext()
    {
        openSignedInAndSettle();
        select(1);
        settle();
        const QString next = idAt(2);
        swipe(1, {listWidth() / 2, 0});
        QCOMPARE(m_window->threadList()->model()->rowCount(), 2);
        QCOMPARE(m_window->reader()->threadId(), next);
        settle();
    }

    void shortSwipeSlidesBack()
    {
        openSignedInAndSettle();
        const QModelIndex row = m_window->threadList()->model()->index(1, 0);
        scrollOver(1, Qt::ScrollBegin);
        scrollOver(1, Qt::ScrollUpdate, {listWidth() / 5, 0});
        QCOMPARE(m_window->threadList()->swipeOffset(row), listWidth() / 5);
        scrollOver(1, Qt::ScrollEnd);
        QTRY_COMPARE(m_window->threadList()->swipeOffset(row), 0);
        QCOMPARE(m_window->threadList()->model()->rowCount(), 3);
        QVERIFY(m_gmail.posts.isEmpty());
    }

    void mostlyVerticalScrollIsNoSwipe()
    {
        openSignedInAndSettle();
        const QModelIndex row = m_window->threadList()->model()->index(1, 0);
        scrollOver(1, Qt::ScrollBegin);
        scrollOver(1, Qt::ScrollUpdate, {listWidth() / 4, -listWidth() / 4});
        scrollOver(1, Qt::ScrollUpdate, {listWidth() / 2, 0});
        QCOMPARE(m_window->threadList()->swipeOffset(row), 0);
        scrollOver(1, Qt::ScrollEnd);
        QCOMPARE(m_window->threadList()->model()->rowCount(), 3);
        QVERIFY(m_gmail.posts.isEmpty());
    }

    void multiSelectionIsOneBatchModify()
    {
        openSignedInAndSettle();
        const QHash<QString, QSet<QString>> messages = m_window->threads()->messageIds();
        QSet<QString> expected;
        for (const auto &ids : messages) {
            expected.unite(ids);
        }
        QCOMPARE(expected.size(), 6);

        action(KStandardAction::name(KStandardAction::SelectAll))->trigger();
        action(u"trash"_s)->trigger();
        QCOMPARE(m_window->threadList()->model()->rowCount(), 0);
        settle();
        QCOMPARE(m_gmail.posts.size(), 1);
        const QList<QJsonObject> batches = postsTo(u"messages/batchModify"_s);
        QCOMPARE(batches.size(), 1);
        QCOMPARE(batches.at(0)[u"addLabelIds"_s].toArray(), QJsonArray{L::Trash});
        QCOMPARE(batches.at(0)[u"removeLabelIds"_s].toArray(), QJsonArray{L::Inbox});
        const QStringList ids = batches.at(0)[u"ids"_s].toVariant().toStringList();
        QCOMPARE(ids.size(), expected.size());
        QCOMPARE(QSet<QString>(ids.cbegin(), ids.cend()), expected);
    }

    void refusedChangeIsUndoneAndShown()
    {
        openSignedInAndSettle();
        select(0);
        const QString starred = idAt(0);
        action(u"star"_s)->trigger();
        settle();
        QVERIFY(m_window->threads()->find(starred)->hasLabel(L::Starred));

        m_gmail.modifyFailuresLeft = 1;
        action(KStandardAction::name(KStandardAction::SelectAll))->trigger();
        action(u"star"_s)->trigger();
        for (int row = 0; row < 3; ++row) {
            QVERIFY(m_window->threads()->find(idAt(row))->hasLabel(L::Starred));
        }
        QTRY_VERIFY(banner()->isVisible());
        QVERIFY2(banner()->text().startsWith(u"Could not save the change to Gmail, so it was undone: Invalid label"_s), qPrintable(banner()->text()));
        QVERIFY(!m_window->threads()->hasPendingEdits());
        for (int row = 0; row < 3; ++row) {
            QCOMPARE(m_window->threads()->find(idAt(row))->hasLabel(L::Starred), idAt(row) == starred);
        }
        QVERIFY(!action(u"star"_s)->isChecked());

        // Only a change Gmail accepts clears the warning.
        action(u"star"_s)->trigger();
        QTRY_VERIFY(banner()->isHidden());
    }

    void listSaysLoadingWhileMailboxDownloads()
    {
        openSignedIn();
        auto *sidebar = m_window->findChild<Ui::Sidebar *>();
        QVERIFY(sidebar);
        // Connected after the window's own handler, which starts the download
        // and returns once it waits on the network.
        QStringList placeholders;
        const QObject scope;
        connect(sidebar, &Ui::Sidebar::mailboxSelected, &scope, [&] {
            QCOMPARE(m_window->threadList()->model()->rowCount(), 0);
            placeholders.append(m_window->threadList()->placeholderText());
        });
        QTRY_COMPARE(placeholders, QStringList{u"Loading conversations…"_s});
        QTRY_COMPARE(m_window->threadList()->model()->rowCount(), 3);
    }

    void failedPageShowsBannerAndStopsPaging()
    {
        m_gmail.pageFailuresLeft = 1;
        openSignedIn();
        QTRY_VERIFY(banner()->isVisible());
        QVERIFY2(banner()->text().startsWith(u"Could not download Inbox"_s), qPrintable(banner()->text()));
        QCOMPARE(m_window->threadList()->model()->rowCount(), 2);
        QVERIFY(!m_window->threadList()->model()->canFetchMore({}));

        // Without paging stopped, the view would ask again on every layout.
        m_window->resize(m_window->size() + QSize(0, 40));
        QTest::qWait(50);
        QCOMPARE(secondPageRequests(), 1);

        action(KStandardAction::name(KStandardAction::Redisplay))->trigger();
        QTRY_COMPARE(m_window->threadList()->model()->rowCount(), 3);
        QCOMPARE(secondPageRequests(), 2);
        QTRY_VERIFY(banner()->isHidden());
    }

    void reachingTheEndRequestsTheNextPageOnce()
    {
        openSignedIn();
        auto *model = m_window->threadList()->model();
        auto *filter = qobject_cast<Ui::ThreadFilterModel *>(model);
        QVERIFY(filter);
        // Asks again as soon as the first request starts, as a view would
        // while the user keeps scrolling; only once, so a regression fails
        // the comparison below rather than recursing.
        QList<bool> moreWhileLoading;
        const QObject scope;
        connect(filter, &Ui::ThreadFilterModel::moreRequested, &scope, [&] {
            moreWhileLoading.append(model->canFetchMore({}));
            if (moreWhileLoading.size() == 1) {
                model->fetchMore({});
            }
        });
        QTRY_COMPARE(model->rowCount(), 3);
        QCOMPARE(moreWhileLoading, QList<bool>{false});
        QCOMPARE(secondPageRequests(), 1);
        QVERIFY(!model->canFetchMore({}));
    }

    void defaultsToGmailShortcuts()
    {
        QCOMPARE(action(u"archive"_s)->shortcut(), QKeySequence(Qt::Key_E));
        QCOMPARE(action(u"star"_s)->shortcut(), QKeySequence(Qt::Key_S));
        QCOMPARE(action(u"next_thread"_s)->shortcut(), QKeySequence(Qt::Key_J));
        QCOMPARE(action(u"go_inbox"_s)->shortcut(), QKeySequence(Qt::Key_G, Qt::Key_I));
        QCOMPARE(action(u"trash"_s)->shortcut(), QKeySequence(Qt::Key_NumberSign));
    }

    void sidebarShowsGmailCountsOnceLoaded()
    {
        Mail::Thread unread{.id = u"a"_s, .subject = {}, .messages = {}};
        unread.messages.append({.id = u"m"_s,
                                .from = {},
                                .to = {},
                                .cc = {},
                                .replyTo = {},
                                .internetMessageId = {},
                                .references = {},
                                .date = {},
                                .snippet = {},
                                .body = {},
                                .labelIds = {L::Inbox, L::Unread}});
        Ui::ThreadListModel model;
        model.setThreads({unread});
        Ui::Sidebar sidebar(&model);
        sidebar.setAccount(u"me@example.com"_s, {{.id = u"Label_1"_s, .name = u"Bills"_s, .color = {}}});
        const QModelIndex inbox = sidebar.model()->index(0, 0, sidebar.model()->index(0, 0));
        QCOMPARE(inbox.data(Qt::DisplayRole).toString(), u"Inbox"_s);
        QCOMPARE(inbox.data(Ui::Sidebar::CountRole).toInt(), 1);

        const QStringList counted = sidebar.countedLabelIds();
        QCOMPARE(counted.count(L::Inbox), 1);
        QVERIFY(counted.contains(L::CategorySocial));
        QVERIFY(counted.contains(u"Label_1"_s));

        sidebar.setLabelCounts({{L::Inbox, {.threadsTotal = 900, .threadsUnread = 42}}});
        QCOMPARE(inbox.data(Ui::Sidebar::CountRole).toInt(), 42);
    }

    void readerAsksForEachMissingBodyOnce()
    {
        Mail::Thread thread{.id = u"t"_s, .subject = u"Hello"_s, .messages = {}};
        for (const auto &id : {u"m0"_s, u"m1"_s}) {
            thread.messages.append({.id = id,
                                    .from = {},
                                    .to = {},
                                    .cc = {},
                                    .replyTo = {},
                                    .internetMessageId = {},
                                    .references = {},
                                    .date = {},
                                    .snippet = {},
                                    .body = {},
                                    .labelIds = {L::Inbox}});
        }
        Ui::ReaderView reader;
        reader.resize(600, 400);
        reader.show();
        QVERIFY(QTest::qWaitForWindowExposed(&reader));
        QSignalSpy needed(&reader, &Ui::ReaderView::bodyNeeded);
        const auto toggle = [](QWidget *card) {
            QTest::mouseClick(card, Qt::LeftButton, {}, QPoint(card->width() / 2, 4));
        };

        // Only the latest message starts expanded.
        reader.setThread(thread);
        QCOMPARE(needed.count(), 1);
        QCOMPARE(needed.at(0).at(0).toString(), u"m1"_s);

        reader.showBody(u"m1"_s, {.text = u"Hi there"_s, .html = {}, .attachments = {}});
        auto *latest = reader.findChild<QWidget *>(u"m1"_s);
        toggle(latest);
        toggle(latest);
        QCOMPARE(needed.count(), 1);
        const QList<QLabel *> labels = latest->findChildren<QLabel *>();
        QVERIFY(std::ranges::any_of(labels, [](const QLabel *label) {
            return label->text() == u"Hi there"_s && label->isVisible();
        }));

        auto *first = reader.findChild<QWidget *>(u"m0"_s);
        toggle(first);
        QCOMPARE(needed.count(), 2);
        QCOMPARE(needed.at(1).at(0).toString(), u"m0"_s);

        reader.showBodyError(u"m0"_s, u"Network unreachable"_s);
        const auto messages = first->findChildren<KMessageWidget *>();
        const auto found = std::ranges::find_if(messages, [](const KMessageWidget *widget) {
            return widget->text().contains(u"Network unreachable"_s);
        });
        QVERIFY(found != messages.end());
        KMessageWidget *error = *found;
        error->actions().constFirst()->trigger();
        QCOMPARE(needed.count(), 3);
        QVERIFY(error->isHidden());
    }

    void attachmentsDownloadWhenOpenedOrSaved()
    {
        Mail::Thread thread{.id = u"t"_s, .subject = u"Trip"_s, .messages = {}};
        thread.messages.append({.id = u"m0"_s,
                                .from = {},
                                .to = {},
                                .cc = {},
                                .replyTo = {},
                                .internetMessageId = {},
                                .references = {},
                                .date = {},
                                .snippet = {},
                                .body = {},
                                .labelIds = {L::Inbox}});
        const Mail::Attachment itinerary{.id = u"att-1"_s, .name = u"Itinerary.pdf"_s, .mimeType = u"application/pdf"_s, .size = 48213};
        const QByteArray contents("%PDF-1.7 itinerary");
        QTemporaryDir downloads;
        QList<QUrl> opened;
        Ui::ReaderView reader;
        reader.setAttachmentHandlers({
            .saveLocation =
                [&](QWidget *, const QString &name) {
                    return QUrl::fromLocalFile(downloads.filePath(name));
                },
            .open =
                [&](QWidget *, const QUrl &file, const QString &mimeType) {
                    QCOMPARE(mimeType, u"application/pdf"_s);
                    opened.append(file);
                },
        });
        reader.show();
        QSignalSpy needed(&reader, &Ui::ReaderView::attachmentNeeded);
        reader.setThread(thread);
        reader.showBody(u"m0"_s, {.text = u"See attached"_s, .html = {}, .attachments = {itinerary}});

        // Looked up afresh: a new conversation rebuilds the cards.
        const auto findButton = [&](const std::function<bool(const QToolButton *)> &match) -> QToolButton * {
            const auto all = reader.findChildren<QToolButton *>();
            const auto found = std::ranges::find_if(all, match);
            return found == all.end() ? nullptr : *found;
        };
        const auto attachmentButton = [&] {
            return findButton([](const QToolButton *b) {
                return b->text().startsWith(u"Itinerary.pdf ("_s);
            });
        };
        const auto stopButton = [&] {
            return findButton([](const QToolButton *b) {
                return b->toolTip() == u"Stop downloading"_s;
            });
        };
        QToolButton *button = attachmentButton();
        QVERIFY(button);
        QVERIFY(button->isVisible());
        QCOMPARE(needed.count(), 0);

        // Opening downloads it, then hands a read-only local copy over.
        button->click();
        QCOMPARE(needed.count(), 1);
        QCOMPARE(needed.at(0).at(0).toString(), u"m0"_s);
        QCOMPARE(needed.at(0).at(1).toString(), u"att-1"_s);
        QToolButton *stop = stopButton();
        QVERIFY(stop->isVisible());
        reader.showAttachment(u"m0"_s, u"att-1"_s, contents);
        QVERIFY(!stop->isVisible());
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.at(0).fileName(), u"Itinerary.pdf"_s);
        QFile copy(opened.at(0).toLocalFile());
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), contents);
        QVERIFY(!(copy.permissions() & QFileDevice::WriteOwner));

        // Saving reuses the download.
        button->menu()->actions().at(1)->trigger();
        QCOMPARE(needed.count(), 1);
        QFile saved(downloads.filePath(u"Itinerary.pdf"_s));
        QTRY_VERIFY(saved.exists());
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QCOMPARE(saved.readAll(), contents);

        // A new conversation downloads again, and stopping it cancels the transfer.
        reader.setThread(thread);
        reader.showBody(u"m0"_s, {.text = u"See attached"_s, .html = {}, .attachments = {itinerary}});
        QToolButton *newButton = attachmentButton();
        newButton->click();
        QCOMPARE(needed.count(), 2);
        QPointer<Gmail::Transfer> transfer = needed.at(1).at(2).value<Gmail::Transfer *>();
        QToolButton *newStop = stopButton();
        newStop->click();
        QVERIFY(!transfer || transfer->isCancelled());
        QVERIFY(!newStop->isVisible());
        QVERIFY(newButton->isEnabled());
    }

    void remoteImagesWaitForTheUser()
    {
        Mail::Thread thread{.id = u"t"_s, .subject = u"News"_s, .messages = {}};
        for (const auto &id : {u"m0"_s, u"m1"_s}) {
            thread.messages.append({.id = id,
                                    .from = {.name = u"Ann"_s, .address = u"Ann@news.example"_s},
                                    .to = {},
                                    .cc = {},
                                    .replyTo = {},
                                    .internetMessageId = {},
                                    .references = {},
                                    .date = {},
                                    .snippet = {},
                                    .body = {},
                                    .labelIds = {L::Inbox, L::Unread}});
        }
        const Mail::Body body{.text = {}, .html = u"<img src='https://img.example/logo.png'>"_s, .attachments = {}};
        auto reader = std::make_unique<Ui::ReaderView>();
        reader->show();
        reader->setThread(thread);
        reader->showBody(u"m0"_s, body);
        reader->showBody(u"m1"_s, body);
        const auto banner = [&](const QString &id) {
            const auto widgets = reader->findChild<QWidget *>(id)->findChildren<KMessageWidget *>();
            const auto found = std::ranges::find_if(widgets, [](const KMessageWidget *widget) {
                return widget->messageType() == KMessageWidget::Information;
            });
            return found == widgets.end() ? nullptr : *found;
        };
        QVERIFY(banner(u"m0"_s)->isVisible());
        QVERIFY(banner(u"m1"_s)->isVisible());

        // Load Images is for this message only.
        banner(u"m0"_s)->actions().at(0)->trigger();
        QTRY_VERIFY(banner(u"m0"_s)->isHidden());
        QVERIFY(banner(u"m1"_s)->isVisible());
        QVERIFY(!Ui::RemoteImages::allowedFrom(u"ann@news.example"_s));

        // Trusting the sender covers the open conversation and later ones.
        QCOMPARE(banner(u"m1"_s)->actions().at(1)->text(), u"Always Load from Ann@news.example"_s);
        banner(u"m1"_s)->actions().at(1)->trigger();
        QTRY_VERIFY(banner(u"m1"_s)->isHidden());
        QVERIFY(Ui::RemoteImages::allowedFrom(u"ann@news.example"_s));
        reader = std::make_unique<Ui::ReaderView>();
        reader->show();
        reader->setThread(thread);
        reader->showBody(u"m1"_s, body);
        QVERIFY(banner(u"m1"_s)->isHidden());
    }

    void loadingAllRemoteImagesIsRemembered()
    {
        QVERIFY(!Ui::RemoteImages::allowedFrom(u"bob@news.example"_s));
        action(u"load_remote_images"_s)->trigger();
        QVERIFY(Ui::RemoteImages::allowedFrom(u"bob@news.example"_s));
        KSharedConfig::openConfig()->reparseConfiguration();
        QVERIFY(Ui::RemoteImages::loadAutomatically());
        action(u"load_remote_images"_s)->trigger();
        QVERIFY(!Ui::RemoteImages::loadAutomatically());
    }

    void categoriesHoldAllTheirMail()
    {
        Ui::ThreadListModel model;
        Ui::Sidebar sidebar(&model);
        sidebar.setAccount(u"me@example.com"_s, {});
        const QModelIndex categories = sidebar.model()->index(1, 0);
        QCOMPARE(categories.data(Qt::DisplayRole).toString(), u"Categories"_s);
        QStringList queried;
        for (int row = 0; row < sidebar.model()->rowCount(categories); ++row) {
            queried.append(sidebar.model()->index(row, 0, categories).data(Ui::Sidebar::QueryRole).toStringList());
        }
        QCOMPARE(queried, (QStringList{L::CategorySocial, L::CategoryUpdates, L::CategoryForums, L::CategoryPromotions}));
        QCOMPARE(sidebar.model()->rowCount(sidebar.model()->index(0, 0, sidebar.model()->index(0, 0))), 0);
    }

    void labelsNestByNameWithTheirColours()
    {
        Ui::ThreadListModel model;
        Ui::Sidebar sidebar(&model);
        const QColor green(u"#16a766"_s);
        sidebar.setAccount(u"me@example.com"_s,
                           {
                               {.id = u"Label_3"_s, .name = u"Trips/Lisbon"_s, .color = {}},
                               {.id = u"Label_1"_s, .name = u"Work"_s, .color = green},
                               {.id = u"Label_2"_s, .name = u"Work/Tickets"_s, .color = {}},
                           });
        const QAbstractItemModel *tree = sidebar.model();
        const QModelIndex labels = tree->index(2, 0);
        QCOMPARE(labels.data(Qt::DisplayRole).toString(), u"Labels"_s);
        QCOMPARE(tree->rowCount(labels), 2);

        const QModelIndex trips = tree->index(0, 0, labels);
        QCOMPARE(trips.data(Qt::DisplayRole).toString(), u"Trips"_s);
        QVERIFY(!trips.flags().testFlag(Qt::ItemIsSelectable));
        const QModelIndex lisbon = tree->index(0, 0, trips);
        QCOMPARE(lisbon.data(Qt::DisplayRole).toString(), u"Lisbon"_s);
        QCOMPARE(lisbon.data(Ui::Sidebar::QueryRole).toStringList(), QStringList{u"Label_3"_s});

        const QModelIndex work = tree->index(1, 0, labels);
        QCOMPARE(work.data(Ui::Sidebar::QueryRole).toStringList(), QStringList{u"Label_1"_s});
        const QImage icon = work.data(Qt::DecorationRole).value<QIcon>().pixmap(sidebar.iconSize()).toImage();
        QCOMPARE(icon.pixelColor(icon.rect().center()), green);
        const QModelIndex tickets = tree->index(0, 0, work);
        QCOMPARE(tickets.data(Qt::DisplayRole).toString(), u"Tickets"_s);

        QVERIFY(sidebar.countedLabelIds().contains(u"Label_2"_s));
        sidebar.setLabelCounts({{u"Label_2"_s, {.threadsTotal = 9, .threadsUnread = 4}}});
        QCOMPARE(tickets.data(Ui::Sidebar::CountRole).toInt(), 4);

        QSignalSpy selected(&sidebar, &Ui::Sidebar::mailboxSelected);
        sidebar.setCurrentIndex(trips);
        QCOMPARE(selected.count(), 0);
        sidebar.setCurrentIndex(lisbon);
        QCOMPARE(selected.count(), 1);
        QCOMPARE(selected.at(0).at(1).toString(), u"Lisbon"_s);
    }

    void refreshIsInViewMenuButDisabledInDemo()
    {
        QAction *refresh = action(KStandardAction::name(KStandardAction::Redisplay));
        QCOMPARE(refresh->shortcut(), QKeySequence(Qt::Key_F5));
        QVERIFY(!refresh->isEnabled());
        auto *view = qobject_cast<QMenu *>(m_window->factory()->container(u"view"_s, m_window.get()));
        QVERIFY(view);
        QCOMPARE(view->actions().count(refresh), 1);
    }

    void emptyMailboxSaysSo()
    {
        action(u"go_drafts"_s)->trigger();
        QCOMPARE(m_window->threadList()->model()->rowCount(), 0);
        QCOMPARE(m_window->threadList()->placeholderText(), u"No conversations in Drafts"_s);
    }

    void demoSearchFiltersAsYouType()
    {
        auto *search = m_window->findChild<QLineEdit *>();
        QVERIFY(search);
        const auto *model = m_window->threadList()->model();
        const int all = model->rowCount();
        const QString subject = model->index(0, 0).data(Ui::ThreadListModel::SubjectRole).toString();
        search->setText(subject);
        QVERIFY(model->rowCount() > 0 && model->rowCount() < all);
        for (int row = 0; row < model->rowCount(); ++row) {
            QVERIFY(model->index(row, 0).data(Ui::ThreadListModel::SubjectRole).toString().contains(subject));
        }

        search->setText(u"zzzz"_s);
        QCOMPARE(model->rowCount(), 0);
        QCOMPARE(m_window->threadList()->placeholderText(), u"No conversations match “zzzz”"_s);
        action(u"clear_search"_s)->trigger();
        QCOMPARE(model->rowCount(), all);
    }

    void searchAsksGmailOnEnterAndPages()
    {
        openSignedIn();
        const auto *model = m_window->threadList()->model();
        QTRY_COMPARE(model->rowCount(), 3);
        const auto searches = [this] {
            QList<QUrlQuery> found;
            std::ranges::copy_if(m_gmail.queries, std::back_inserter(found), [](const QUrlQuery &query) {
                return query.hasQueryItem(u"q"_s);
            });
            return found;
        };
        const QString query = u"from:ann@mail.example has:attachment label:bills"_s;
        auto *search = m_window->findChild<QLineEdit *>();
        QTest::keyClicks(search, query);
        QVERIFY(searches().isEmpty());

        QTest::keyClick(search, Qt::Key_Return);
        QVERIFY(m_window->windowTitle().contains(u"Search Results"_s));
        // Two threads on the first page and one more paged in as the list has room.
        QTRY_COMPARE(model->rowCount(), 3);
        QStringList shown{idAt(0), idAt(1), idAt(2)};
        std::ranges::sort(shown);
        QCOMPARE(shown, (QStringList{u"found-18c0ffee00009fff"_s, u"found-18c0ffee0000a000"_s, u"found-18c0ffee0000a001"_s}));
        const QList<QUrlQuery> asked = searches();
        QCOMPARE(asked.size(), 2);
        for (const QUrlQuery &sent : asked) {
            QCOMPARE(sent.queryItemValue(u"q"_s, QUrl::FullyDecoded), query);
            QVERIFY(!sent.hasQueryItem(u"labelIds"_s));
        }
        QCOMPARE(asked.at(1).queryItemValue(u"pageToken"_s), u"page-2"_s);
        waitUntilIdle();
    }

    void clearingSearchReturnsToMailbox()
    {
        openSignedIn();
        auto *list = m_window->threadList();
        QTRY_COMPARE(list->model()->rowCount(), 3);
        list->setCurrentIndex(list->model()->index(1, 0));
        const QString open = idAt(1);
        QCOMPARE(m_window->reader()->threadId(), open);
        auto *sidebar = m_window->findChild<Ui::Sidebar *>();
        auto *search = m_window->findChild<QLineEdit *>();
        const auto searchFor = [&](const QString &query) {
            search->setText(query);
            QTest::keyClick(search, Qt::Key_Return);
            QTRY_VERIFY(list->model()->rowCount() == 3 && idAt(0).startsWith(u"found-"_s));
        };

        searchFor(u"has:attachment"_s);
        QVERIFY(!sidebar->currentIndex().isValid());
        QVERIFY(m_window->reader()->threadId().isEmpty());
        QVERIFY(QTest::qWaitForWindowActive(m_window.get()));
        QTest::keyClick(search, Qt::Key_Escape);
        QVERIFY(search->text().isEmpty());
        QVERIFY(m_window->windowTitle().contains(u"Inbox"_s));
        QCOMPARE(sidebar->currentIndex().data(Qt::DisplayRole).toString(), u"Inbox"_s);
        QCOMPARE(m_window->reader()->threadId(), open);
        QCOMPARE(list->currentIndex().data(Ui::ThreadListModel::ThreadIdRole).toString(), open);

        // Picking a mailbox leaves the search too.
        searchFor(u"label:bills"_s);
        action(u"go_starred"_s)->trigger();
        QVERIFY(search->text().isEmpty());
        QVERIFY(m_window->windowTitle().contains(u"Starred"_s));
        waitUntilIdle();
    }

    void listFetchesMoreAScreenBeforeTheEnd()
    {
        Ui::ThreadListModel threads;
        threads.setThreads(Demo::generate(60, QDateTime::currentDateTime()).threads);
        Ui::ThreadFilterModel filter(&threads);
        const int rows = filter.rowCount();
        QVERIFY(rows > 40);
        Ui::ThreadListView view;
        view.setModel(&filter);
        view.setUniformItemSizes(true);
        view.resize(300, view.sizeHintForRow(0) * 10);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QSignalSpy requested(&filter, &Ui::ThreadFilterModel::moreRequested);
        filter.setCanFetchMore(true);

        view.scrollTo(filter.index(rows / 2, 0), QAbstractItemView::PositionAtBottom);
        QCOMPARE(requested.count(), 0);
        view.scrollTo(filter.index(rows - 4, 0), QAbstractItemView::PositionAtBottom);
        QVERIFY(requested.count() > 0);
    }

    void bannerRepeatsWithoutAnimatingAgain()
    {
        Ui::MailboxBanner banner;
        QAction retry;
        QSignalSpy shown(&banner, &KMessageWidget::showAnimationFinished);
        banner.showWarning(Ui::MailboxBanner::Source::Mailbox, u"Could not download Updates"_s, &retry);
        QTRY_COMPARE(shown.count(), 1);
        banner.showWarning(Ui::MailboxBanner::Source::Mailbox, u"Could not download Updates"_s, &retry);
        banner.showWarning(Ui::MailboxBanner::Source::Counts, u"Could not update the counts"_s, &retry);
        QTest::qWait(50);
        QCOMPARE(shown.count(), 1);
        QCOMPARE(banner.text(), u"Could not update the counts"_s);
        QCOMPARE(banner.actions(), QList<QAction *>{&retry});
    }

    void bannerHidesOnlyWhenItsSourceSucceeds()
    {
        Ui::MailboxBanner banner;
        banner.showWarning(Ui::MailboxBanner::Source::Counts, u"Could not update the counts"_s);
        QTRY_VERIFY(banner.isVisible() && !banner.isShowAnimationRunning());
        banner.clearWarning(Ui::MailboxBanner::Source::Mailbox);
        QTest::qWait(50);
        QVERIFY(banner.isVisible());
        banner.clearWarning(Ui::MailboxBanner::Source::Counts);
        QTRY_VERIFY(banner.isHidden());
    }

    void composeSendsThroughGmailAndShowsInSent()
    {
        openSignedInAndSettle();
        QPointer composer = compose();
        composer->body()->switchToPlainText();
        composer->to()->setText(u"Bob Example <bob@example.org>"_s);
        composer->subject()->setText(u"Lunch"_s);
        composer->body()->setPlainText(u"Noon?"_s);
        QCOMPARE(composer->windowTitle().section(u" — "_s, 0, 0), u"Lunch"_s);
        composer->actionCollection()->action(u"send"_s)->trigger();
        QTRY_VERIFY(!composer);

        const auto sent = sentMessages();
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.at(0)->to()->asUnicodeString(), u"Bob Example <bob@example.org>"_s);
        QCOMPARE(sent.at(0)->subject()->asUnicodeString(), u"Lunch"_s);
        QCOMPARE(sent.at(0)->contentType()->mimeType(), "text/plain");
        QCOMPARE(sent.at(0)->decodedText(), u"Noon?"_s);
        // Gmail fills in From, with the name the user set in Gmail.
        QVERIFY(!sent.at(0)->from());
        QVERIFY(m_window->threads()->find(u"sent-thread"_s));
    }

    void composeSendsFormattingAsHtml()
    {
        openSignedInAndSettle();
        QPointer composer = compose();
        composer->to()->setText(u"bob@example.org"_s);
        composer->body()->activateRichText();
        composer->body()->composerControler()->setTextBold(true);
        QTest::keyClicks(composer->body(), u"Noon?"_s);
        composer->actionCollection()->action(u"send"_s)->trigger();
        QTRY_VERIFY(!composer);

        const auto sent = sentMessages();
        QCOMPARE(sent.size(), 1);
        QCOMPARE(sent.at(0)->contentType()->mimeType(), "multipart/alternative");
        const auto parts = sent.at(0)->contents();
        QCOMPARE(parts[0]->decodedText().trimmed(), u"Noon?"_s);
        QVERIFY(parts[1]->decodedText().contains(u"font-weight"_s));
    }

    void composeRefusesBadAddresses()
    {
        openSignedInAndSettle();
        auto *composer = compose();
        composer->body()->setPlainText(u"Noon?"_s);
        composer->actionCollection()->action(u"send"_s)->trigger();
        QTRY_VERIFY(composer->message()->isVisible());
        QCOMPARE(composer->message()->messageType(), KMessageWidget::Error);

        composer->to()->setText(u"bob@example.org, nobody"_s);
        composer->actionCollection()->action(u"send"_s)->trigger();
        QVERIFY(composer->message()->text().contains(u"nobody"_s));
        QVERIFY(postsTo(u"messages/send"_s).isEmpty());
    }

    void composeKeepsTheMessageWhenGmailRefuses()
    {
        openSignedInAndSettle();
        auto *composer = compose();
        composer->to()->setText(u"bob@example.org"_s);
        composer->body()->setPlainText(u"Noon?"_s);
        m_gmail.modifyFailuresLeft = 1;
        composer->actionCollection()->action(u"send"_s)->trigger();
        QTRY_COMPARE(composer->message()->messageType(), KMessageWidget::Error);
        QTRY_VERIFY(composer->centralWidget()->isEnabled());
        QCOMPARE(composer->body()->toPlainText(), u"Noon?"_s);
        QVERIFY(composer->isVisible());
    }

    void composeInDemoLandsInSent()
    {
        QPointer composer = compose();
        composer->to()->setText(u"bob@example.org"_s);
        composer->subject()->setText(u"Demo hello"_s);
        composer->body()->setPlainText(u"Hi"_s);
        composer->actionCollection()->action(u"send"_s)->trigger();
        QTRY_VERIFY(!composer);
        action(u"go_sent"_s)->trigger();
        // Newest first, and nothing in the demo is newer.
        QCOMPARE(m_window->threadList()->model()->index(0, 0).data(Ui::ThreadListModel::SubjectRole).toString(), u"Demo hello"_s);
    }

    void replyThreadsInGmail()
    {
        openSignedInAndSettle();
        select(0);
        settle();
        const QString threadId = idAt(0);
        action(u"reply"_s)->trigger();
        QPointer composer = awaitComposer();
        QCOMPARE(composer->to()->text(), u"Me <me@example.com>"_s);
        QCOMPARE(composer->subject()->text(), u"Re: Design review: sync engine"_s);
        QVERIFY(composer->body()->toPlainText().contains(u"wrote:\n> "_s));
        QTest::keyClicks(composer->body(), u"Sounds good"_s);
        composer->actionCollection()->action(u"send"_s)->trigger();
        QTRY_VERIFY(!composer);

        QCOMPARE(postsTo(u"messages/send"_s).constFirst()[u"threadId"_s].toString(), threadId);
        const auto sent = sentMessages();
        QVERIFY(sent.at(0)->decodedText().startsWith(u"Sounds good"_s));
        QCOMPARE(sent.at(0)->subject()->asUnicodeString(), u"Re: Design review: sync engine"_s);
        settle();
    }

    void forwardCarriesTheAttachments()
    {
        openSignedInAndSettle();
        select(0);
        settle();
        action(u"forward"_s)->trigger();
        QPointer composer = awaitComposer();
        QVERIFY(composer->to()->text().isEmpty());
        QVERIFY(composer->attachments()->isVisible());
        QVERIFY(composer->attachments()->text().contains(u"Itinerary.pdf"_s));
        composer->to()->setText(u"bob@example.org"_s);
        composer->actionCollection()->action(u"send"_s)->trigger();
        QTRY_VERIFY(!composer);

        const auto sent = sentMessages();
        QCOMPARE(sent.at(0)->contentType()->mimeType(), "multipart/mixed");
        const auto parts = sent.at(0)->contents();
        const auto itinerary = std::ranges::find_if(parts, [](const KMime::Content *part) {
            const auto *disposition = part->contentDisposition();
            return disposition && disposition->filename() == u"Itinerary.pdf"_s;
        });
        QVERIFY(itinerary != parts.end());
        QCOMPARE((*itinerary)->decodedBody(), FakeGmail::attachment(u"ANGjdJ-itinerary"_s));
        settle();
    }

    void respondingNeedsOneThread()
    {
        m_window->threadList()->clearSelection();
        QVERIFY(!action(u"reply"_s)->isEnabled());
        m_window->threadList()->selectAll();
        QVERIFY(!action(u"reply_all"_s)->isEnabled());
        select(0);
        QVERIFY(action(u"forward"_s)->isEnabled());
    }

    void replyInDemoJoinsTheThread()
    {
        select(0);
        const QString id = idAt(0);
        const qsizetype before = m_window->threads()->find(id)->messages.size();
        action(u"reply"_s)->trigger();
        QPointer composer = awaitComposer();
        QTest::keyClicks(composer->body(), u"Thanks"_s);
        composer->actionCollection()->action(u"send"_s)->trigger();
        QTRY_VERIFY(!composer);
        QCOMPARE(m_window->threads()->find(id)->messages.size(), before + 1);
    }

    void undoArchiveRestoresInGmail()
    {
        openSignedInAndSettle();
        select(0);
        settle();
        const QString id = idAt(0);
        QVERIFY(!undoAction()->isEnabled());
        action(u"archive"_s)->trigger();
        settle();
        QTRY_VERIFY(undoBar()->isVisible());
        QCOMPARE(undoBar()->text(), u"Archived a conversation"_s);
        m_gmail.posts.clear();

        undoAction()->trigger();
        QVERIFY(m_window->threads()->find(id)->hasLabel(L::Inbox));
        QCOMPARE(m_window->threadList()->model()->rowCount(), 3);
        QVERIFY(!undoAction()->isEnabled());
        settle();
        const auto bodies = postsTo(u"messages/batchModify"_s);
        QCOMPARE(bodies.size(), 1);
        QCOMPARE(bodies.at(0)[u"addLabelIds"_s].toArray(), QJsonArray{L::Inbox});
        QCOMPARE(bodies.at(0)[u"ids"_s].toArray().size(), m_window->threads()->find(id)->messages.size());
    }

    void undoMarkReadRestoresOnlyUnreadMessages()
    {
        openSignedInAndSettle();
        // Several threads, so none opens and gets marked read on its own.
        m_window->threadList()->selectAll();
        action(u"mark_read"_s)->trigger();
        settle();
        QCOMPARE(undoBar()->text(), u"Marked 3 conversations as read"_s);
        m_gmail.posts.clear();

        undoAction()->trigger();
        settle();
        const auto bodies = postsTo(u"messages/batchModify"_s);
        QCOMPARE(bodies.size(), 1);
        QCOMPARE(bodies.at(0)[u"addLabelIds"_s].toArray(), QJsonArray{L::Unread});
        const QJsonArray ids = bodies.at(0)[u"ids"_s].toArray();
        QCOMPARE(ids.size(), 3);
        // Only the fixture's second message was unread.
        for (const auto &messageId : ids) {
            QVERIFY(messageId.toString().endsWith(u"18c0ffee0000a002"_s));
        }
    }

    void openingAThreadIsNotUndoable()
    {
        openSignedInAndSettle();
        select(1);
        settle();
        QVERIFY(!undoAction()->isEnabled());
    }

    void undoInDemo()
    {
        const QString id = idAt(0);
        const int rows = m_window->threadList()->model()->rowCount();
        select(0);
        action(u"trash"_s)->trigger();
        QCOMPARE(m_window->threadList()->model()->rowCount(), rows - 1);
        undoAction()->trigger();
        QCOMPARE(m_window->threadList()->model()->rowCount(), rows);
        QVERIFY(!m_window->threads()->find(id)->hasLabel(L::Trash));
    }

    void composeIsUnavailableOnTheWelcomePage()
    {
        m_window->showWelcome();
        QVERIFY(!action(u"compose"_s)->isEnabled());
    }

    void demoNeverPages()
    {
        QVERIFY(!m_window->threadList()->model()->canFetchMore({}));
    }

    void activityFooterIsHiddenInDemo()
    {
        auto *footer = m_window->findChild<QWidget *>(u"activityFooter"_s);
        QVERIFY(footer);
        QVERIFY(!footer->isVisible());
    }

    void plannedActionsAreDisabled()
    {
        for (const auto &name : {u"label_as"_s, u"snooze"_s}) {
            QVERIFY2(!action(name)->isEnabled(), qPrintable(name));
        }
    }

    void contextMenuComesFromXmlGui()
    {
        auto *menu = qobject_cast<QMenu *>(m_window->factory()->container(u"thread_context_menu"_s, m_window.get()));
        QVERIFY(menu);
        QVERIFY(menu->actions().contains(action(u"archive"_s)));
    }

    void opensFirstInboxThreadAndMarksItRead()
    {
        QVERIFY(m_window->windowTitle().contains(u"Inbox"_s));
        const QString first = idAt(0);
        QCOMPARE(m_window->reader()->threadId(), first);
        const auto *threads = m_window->threads();
        QVERIFY(!threads->find(first)->hasLabel(L::Unread));
    }

    void archiveContinuesWithNextThread()
    {
        const QString first = idAt(0);
        const QString second = idAt(1);
        action(u"archive"_s)->trigger();

        QCOMPARE(idAt(0), second);
        QCOMPARE(m_window->reader()->threadId(), second);
        const auto *threads = m_window->threads();
        QVERIFY(!threads->find(first)->hasLabel(L::Inbox));
    }

    void starTogglesLabel()
    {
        const QString first = idAt(0);
        const auto *threads = m_window->threads();
        const bool starred = threads->find(first)->hasLabel(L::Starred);
        action(u"star"_s)->trigger();
        QCOMPARE(threads->find(first)->hasLabel(L::Starred), !starred);
        QCOMPARE(action(u"star"_s)->isChecked(), !starred);
    }

    void jAndKMoveThroughTheList()
    {
        action(u"next_thread"_s)->trigger();
        action(u"next_thread"_s)->trigger();
        QCOMPARE(m_window->reader()->threadId(), idAt(2));
        action(u"previous_thread"_s)->trigger();
        QCOMPARE(m_window->reader()->threadId(), idAt(1));
    }

    void goActionsSwitchMailbox()
    {
        action(u"go_starred"_s)->trigger();
        QVERIFY(m_window->windowTitle().contains(u"Starred"_s));
        const auto *model = m_window->threadList()->model();
        const auto *threads = m_window->threads();
        for (int row = 0; row < model->rowCount(); ++row) {
            QVERIFY(threads->find(idAt(row))->hasLabel(L::Starred));
        }
    }
};

int main(int argc, char *argv[])
{
    // The reader loads a MailView, as in the app.
    Ui::MailView::registerScheme();
    QApplication app(argc, argv);
    MainWindowTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "mainwindowtest.moc"
