// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "demo/demomailbox.h"

#include <KXmlGuiWindow>

class KToggleAction;
class QLineEdit;
class QListView;
class QSplitter;

namespace KStream::Ui
{

class ReaderView;
class Sidebar;
class ThreadFilterModel;
class ThreadListModel;

/// The three-pane window: sidebar, thread list, reader. Menus, toolbar and
/// context menu come from kstreamui.rc; every action lives in actionCollection().
class MainWindow : public KXmlGuiWindow
{
    Q_OBJECT

public:
    explicit MainWindow(Demo::Mailbox mailbox, QWidget *parent = nullptr);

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

    ThreadListModel *m_threads;
    ThreadFilterModel *m_filter;
    Sidebar *m_sidebar;
    QListView *m_list;
    ReaderView *m_reader;
    QSplitter *m_splitter;
    QLineEdit *m_search;
    QList<QAction *> m_selectionActions;
    KToggleAction *m_star = nullptr;
};

}
