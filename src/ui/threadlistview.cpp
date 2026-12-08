// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "threadlistview.h"

#include <QAction>
#include <QApplication>
#include <QPainter>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <algorithm>
#include <cstdlib>

namespace KStream::Ui
{

ThreadListView::ThreadListView(QWidget *parent)
    : QListView(parent)
    , m_snapBack(new QVariantAnimation(this))
{
    m_snapBack->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_snapBack, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        setSwipeOffset(value.toInt());
    });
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

void ThreadListView::setSwipeAction(SwipeDirection direction, const SwipeAction &swipe)
{
    (direction == SwipeDirection::Left ? m_swipeLeft : m_swipeRight) = swipe;
}

ThreadListView::SwipeAction ThreadListView::swipeAction(SwipeDirection direction) const
{
    return direction == SwipeDirection::Left ? m_swipeLeft : m_swipeRight;
}

int ThreadListView::swipeOffset(const QModelIndex &index) const
{
    return index.isValid() && index == m_swipeIndex ? m_swipeOffset : 0;
}

void ThreadListView::wheelEvent(QWheelEvent *event)
{
    if (swipe(event)) {
        event->accept();
        return;
    }
    QListView::wheelEvent(event);
}

bool ThreadListView::swipe(const QWheelEvent *event)
{
    switch (event->phase()) {
    // A mouse wheel has no phases, so there is no lifting of the fingers to
    // commit on; it only ever scrolls.
    case Qt::NoScrollPhase:
        return false;
    case Qt::ScrollBegin:
        beginSwipe(event->position().toPoint());
        return false;
    // The kinetic tail after the fingers lift belongs to the swipe that just
    // ended; acting on it would trigger a second action on the next row.
    case Qt::ScrollMomentum:
        return m_swipeState == SwipeState::Done;
    case Qt::ScrollEnd:
        if (m_swipeState == SwipeState::Swiping) {
            endSwipe();
            m_swipeState = SwipeState::Done;
            return true;
        }
        if (m_swipeState != SwipeState::Done) {
            m_swipeState = SwipeState::Idle;
        }
        return m_swipeState == SwipeState::Done;
    case Qt::ScrollUpdate:
        break;
    }

    // Not every platform sends ScrollBegin.
    if (m_swipeState == SwipeState::Idle || m_swipeState == SwipeState::Done) {
        beginSwipe(event->position().toPoint());
    }
    // Deltas say which way the content scrolls, which is the way the fingers
    // move only with natural scrolling; inverted() tells them apart, so the
    // row follows the fingers either way.
    const QPoint fingers = event->inverted() ? event->pixelDelta() : -event->pixelDelta();
    int delta = fingers.x();
    if (m_swipeState == SwipeState::Deciding) {
        m_swipeTravel += fingers;
        if (m_swipeTravel.manhattanLength() < QApplication::startDragDistance()) {
            return false;
        }
        // Two fingers never move perfectly straight, so a vertical scroll
        // drifts sideways too; only a clearly horizontal movement is a swipe.
        const bool horizontal = std::abs(m_swipeTravel.x()) > 2 * std::abs(m_swipeTravel.y());
        if (!horizontal || !m_swipeIndex.isValid()) {
            m_swipeState = SwipeState::Scrolling;
            return false;
        }
        m_swipeState = SwipeState::Swiping;
        delta = m_swipeTravel.x();
    }
    if (m_swipeState != SwipeState::Swiping) {
        return false;
    }
    const int width = viewport()->width();
    const int leftmost = m_swipeLeft.action ? -width : 0;
    const int rightmost = m_swipeRight.action ? width : 0;
    setSwipeOffset(std::clamp(m_swipeOffset + delta, leftmost, rightmost));
    return true;
}

void ThreadListView::beginSwipe(const QPoint &position)
{
    m_snapBack->stop();
    setSwipeOffset(0);
    m_swipeIndex = indexAt(position);
    m_swipeTravel = {};
    m_swipeState = SwipeState::Deciding;
}

void ThreadListView::endSwipe()
{
    const QModelIndex index = m_swipeIndex;
    const SwipeDirection direction = m_swipeOffset > 0 ? SwipeDirection::Right : SwipeDirection::Left;
    if (index.isValid() && swipeAction(direction).action != nullptr && std::abs(m_swipeOffset) * 10 >= viewport()->width() * 4) {
        // The row usually leaves the list; when it stays (archiving outside
        // the Inbox), it is back in place.
        setSwipeOffset(0);
        Q_EMIT swiped(index, direction);
        return;
    }
    // Breeze scales this by the user's animation speed and returns 0 when
    // animations are off.
    const int duration = style()->styleHint(QStyle::SH_Widget_Animation_Duration, nullptr, this);
    if (duration <= 0) {
        setSwipeOffset(0);
        return;
    }
    m_snapBack->setDuration(duration);
    m_snapBack->setStartValue(m_swipeOffset);
    m_snapBack->setEndValue(0);
    m_snapBack->start();
}

void ThreadListView::setSwipeOffset(int offset)
{
    if (offset == m_swipeOffset) {
        return;
    }
    m_swipeOffset = offset;
    viewport()->update(visualRect(m_swipeIndex));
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
