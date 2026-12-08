// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <KColorScheme>

#include <QListView>
#include <QPersistentModelIndex>
#include <QPointer>

class QVariantAnimation;

namespace KStream::Ui
{

/// The thread list. When it has no rows it says why (loading, empty mailbox,
/// no search hits) instead of showing a blank pane, and it asks the model for
/// more rows a screen before the end, so the next page is usually there by the
/// time it is scrolled to.
///
/// A two-finger horizontal touchpad scroll over a row slides it aside to
/// reveal that direction's swipe action; letting go past 40% of the row's
/// width emits swiped(), anything less slides it back.
class ThreadListView : public QListView
{
    Q_OBJECT

public:
    enum class SwipeDirection {
        Left,
        Right
    };

    /// What a swipe reveals and triggers, and the background it shows on.
    struct SwipeAction {
        QPointer<QAction> action;
        KColorScheme::BackgroundRole background = KColorScheme::NormalBackground;
    };

    explicit ThreadListView(QWidget *parent = nullptr);

    [[nodiscard]] QString placeholderText() const;
    void setPlaceholderText(const QString &text);

    /// Calls fetchMore() when fewer rows are left below the view than fit on
    /// screen and the model has more.
    void fetchMoreIfNearEnd();

    void setSwipeAction(SwipeDirection direction, const SwipeAction &swipe);
    [[nodiscard]] SwipeAction swipeAction(SwipeDirection direction) const;

    /// How far the row at @p index is slid sideways, in pixels; positive is
    /// to the right.
    [[nodiscard]] int swipeOffset(const QModelIndex &index) const;

Q_SIGNALS:
    /// The row at @p index was swiped far enough to act on it.
    void swiped(const QModelIndex &index, KStream::Ui::ThreadListView::SwipeDirection direction);

protected:
    void paintEvent(QPaintEvent *event) override;
    void verticalScrollbarValueChanged(int value) override;
    void updateGeometries() override;
    void wheelEvent(QWheelEvent *event) override;

private:
    enum class SwipeState {
        Idle,
        Deciding,
        Swiping,
        Scrolling,
        Done
    };

    /// Feeds a phased wheel event to the swipe; true when the swipe used it
    /// and the list must not scroll.
    bool swipe(const QWheelEvent *event);
    void beginSwipe(const QPoint &position);
    void endSwipe();
    void setSwipeOffset(int offset);

    QString m_placeholder;
    SwipeAction m_swipeLeft;
    SwipeAction m_swipeRight;
    SwipeState m_swipeState = SwipeState::Idle;
    QPersistentModelIndex m_swipeIndex;
    QPoint m_swipeTravel;
    int m_swipeOffset = 0;
    QVariantAnimation *m_snapBack;
};

}
