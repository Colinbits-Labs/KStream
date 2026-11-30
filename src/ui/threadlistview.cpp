// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "threadlistview.h"

#include <QPainter>

namespace KStream::Ui
{

ThreadListView::ThreadListView(QWidget *parent)
    : QListView(parent)
{
}

QString ThreadListView::placeholderText() const
{
    return m_placeholder;
}

void ThreadListView::setPlaceholderText(const QString &text)
{
    if (text == m_placeholder) {
        return;
    }
    m_placeholder = text;
    viewport()->update();
}

void ThreadListView::fetchMoreIfNearEnd()
{
    if (model() == nullptr || !model()->canFetchMore(rootIndex())) {
        return;
    }
    const QModelIndex first = indexAt(viewport()->rect().topLeft());
    const QModelIndex last = indexAt(viewport()->rect().bottomLeft());
    // No row at the bottom edge means the rows end on screen.
    if (!last.isValid()) {
        model()->fetchMore(rootIndex());
        return;
    }
    const int onScreen = last.row() - first.row() + 1;
    const int below = model()->rowCount(rootIndex()) - 1 - last.row();
    if (below < onScreen) {
        model()->fetchMore(rootIndex());
    }
}

void ThreadListView::verticalScrollbarValueChanged(int value)
{
    QListView::verticalScrollbarValueChanged(value);
    fetchMoreIfNearEnd();
}

void ThreadListView::updateGeometries()
{
    QListView::updateGeometries();
    fetchMoreIfNearEnd();
}

void ThreadListView::paintEvent(QPaintEvent *event)
{
    QListView::paintEvent(event);
    if (model() == nullptr || model()->rowCount(rootIndex()) > 0 || m_placeholder.isEmpty()) {
        return;
    }
    QPainter painter(viewport());
    painter.setPen(palette().color(QPalette::PlaceholderText));
    const int margin = fontMetrics().height() * 2;
    painter.drawText(viewport()->rect().adjusted(margin, margin, -margin, -margin), Qt::AlignCenter | Qt::TextWordWrap, m_placeholder);
}

}
