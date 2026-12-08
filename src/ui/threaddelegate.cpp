// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "threaddelegate.h"

#include "threadlistmodel.h"

#include <KColorScheme>
#include <KLocalizedString>

#include <QAction>
#include <QApplication>
#include <QIcon>
#include <QLocale>
#include <QPainter>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{
namespace
{

struct Metrics {
    int margin;
    int lineHeight;
    int spacing;
    int dot;
};

Metrics metricsFor(const QFont &font)
{
    const QFontMetrics fm(font);
    return {.margin = fm.height() * 3 / 4, .lineHeight = fm.height(), .spacing = fm.height() / 5, .dot = fm.height() * 2 / 5};
}

}

QString ThreadDelegate::formatDate(const QDateTime &date, const QDateTime &now)
{
    const QLocale locale;
    if (date.date() == now.date()) {
        return locale.toString(date.time(), QLocale::ShortFormat);
    }
    if (date.date().year() == now.date().year()) {
        // QLocale has no year-less short date format; this matches Mimestream's "Nov 28".
        return locale.toString(date.date(), u"MMM d"_s);
    }
    return locale.toString(date.date(), QLocale::ShortFormat);
}

QSize ThreadDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex & /*index*/) const
{
    const Metrics m = metricsFor(option.font);
    // Width 0: rows take the viewport's width instead of forcing a horizontal scrollbar.
    return {0, (2 * m.margin) + (3 * m.lineHeight) + (2 * m.spacing)};
}

void ThreadDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const auto *view = qobject_cast<const ThreadListView *>(option.widget);
    const int offset = view != nullptr ? view->swipeOffset(index) : 0;
    if (offset == 0) {
        paintThread(painter, option, index);
        return;
    }
    paintSwipeAction(painter, option, view->swipeAction(offset > 0 ? ThreadListView::SwipeDirection::Right : ThreadListView::SwipeDirection::Left), offset);
    painter->save();
    painter->setClipRect(option.rect);
    painter->translate(offset, 0);
    // Rows are normally drawn straight on the view's background; a sliding
    // row needs its own so the action beneath does not show through.
    painter->fillRect(option.rect, option.palette.base());
    paintThread(painter, option, index);
    painter->restore();
}

void ThreadDelegate::paintSwipeAction(QPainter *painter, const QStyleOptionViewItem &option, const ThreadListView::SwipeAction &swipe, int offset)
{
    const auto group = option.state.testFlag(QStyle::State_Active) ? QPalette::Active : QPalette::Inactive;
    const KColorScheme scheme(group, KColorScheme::View);
    const QRect revealed = offset > 0 ? QRect(option.rect.left(), option.rect.top(), offset, option.rect.height())
                                      : QRect(option.rect.right() + offset + 1, option.rect.top(), -offset, option.rect.height());
    painter->save();
    painter->setClipRect(revealed);
    painter->fillRect(revealed, scheme.background(swipe.background));
    if (swipe.action) {
        const Metrics m = metricsFor(option.font);
        QFont bold = option.font;
        bold.setWeight(QFont::DemiBold);
        painter->setFont(bold);
        painter->setPen(scheme.foreground(KColorScheme::NormalText).color());
        const QString label = swipe.action->iconText();
        const int iconSize = m.lineHeight;
        const int width = iconSize + m.spacing + painter->fontMetrics().horizontalAdvance(label);
        // Pinned to the edge the row left, so it is the first thing uncovered.
        const int left = offset > 0 ? option.rect.left() + m.margin : option.rect.right() - m.margin - width;
        const int top = option.rect.center().y() - (iconSize / 2);
        swipe.action->icon().paint(painter, QRect(left, top, iconSize, iconSize));
        painter->drawText(QRect(left + iconSize + m.spacing, top, width - iconSize - m.spacing, iconSize), Qt::AlignLeft | Qt::AlignVCenter, label);
    }
    painter->restore();
}

void ThreadDelegate::paintThread(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    opt.text.clear();
    opt.icon = QIcon();
    const QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
    style->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, painter, opt.widget);

    const Metrics m = metricsFor(opt.font);
    const bool selected = opt.state.testFlag(QStyle::State_Selected);
    const bool unread = index.data(ThreadListModel::UnreadRole).toBool();
    const auto group = opt.state.testFlag(QStyle::State_Active) ? QPalette::Active : QPalette::Inactive;
    const QColor text = opt.palette.color(group, selected ? QPalette::HighlightedText : QPalette::Text);
    const QColor muted = selected ? text : opt.palette.color(group, QPalette::PlaceholderText);

    painter->save();
    const QRect content = opt.rect.adjusted(m.margin, m.margin, -m.margin, -m.margin);
    const int textLeft = content.left() + m.dot + m.margin;
    auto line = [&](int n) {
        return QRect(textLeft, content.top() + (n * (m.lineHeight + m.spacing)), content.right() - textLeft, m.lineHeight);
    };

    if (unread) {
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(selected ? text : opt.palette.color(group, QPalette::Highlight));
        const QRect first = line(0);
        painter->drawEllipse(content.left(), first.center().y() - (m.dot / 2), m.dot, m.dot);
    }

    // Line 1: senders (+ message count) on the left, date on the right.
    QFont bold = opt.font;
    bold.setWeight(QFont::DemiBold);
    const QRect top = line(0);
    const QString date = formatDate(index.data(ThreadListModel::DateRole).toDateTime(), QDateTime::currentDateTime());
    painter->setFont(opt.font);
    painter->setPen(muted);
    const int dateWidth = painter->fontMetrics().horizontalAdvance(date);
    painter->drawText(top, Qt::AlignRight | Qt::AlignVCenter, date);

    const int count = index.data(ThreadListModel::MessageCountRole).toInt();
    const QString countText = count > 1 ? u"  %1"_s.arg(count) : QString();
    const int countWidth = painter->fontMetrics().horizontalAdvance(countText);
    painter->setFont(unread ? bold : opt.font);
    painter->setPen(text);
    const QString senders = index.data(ThreadListModel::SendersRole).toStringList().join(u", "_s);
    const int sendersRoom = top.width() - dateWidth - countWidth - m.margin;
    const QString elidedSenders = painter->fontMetrics().elidedText(senders, Qt::ElideRight, sendersRoom);
    painter->drawText(top, Qt::AlignLeft | Qt::AlignVCenter, elidedSenders);
    if (!countText.isEmpty()) {
        const int x = top.left() + painter->fontMetrics().horizontalAdvance(elidedSenders);
        painter->setFont(opt.font);
        painter->setPen(muted);
        painter->drawText(QRect(x, top.top(), countWidth, top.height()), Qt::AlignLeft | Qt::AlignVCenter, countText);
    }

    // Line 2: subject, with star and attachment marks at the right edge.
    QRect subject = line(1);
    const QSize iconSize(m.lineHeight, m.lineHeight);
    const auto mode = selected ? QIcon::Selected : QIcon::Normal;
    auto drawMark = [&](const QString &iconName) {
        const QRect r(QPoint(subject.right() - iconSize.width() + 1, subject.top()), iconSize);
        QIcon::fromTheme(iconName).paint(painter, r, Qt::AlignCenter, mode);
        subject.setRight(r.left() - m.spacing);
    };
    if (index.data(ThreadListModel::StarredRole).toBool()) {
        drawMark(u"starred"_s);
    }
    if (index.data(ThreadListModel::AttachmentRole).toBool()) {
        drawMark(u"mail-attachment"_s);
    }
    painter->setFont(opt.font);
    painter->setPen(text);
    QString subjectText = index.data(ThreadListModel::SubjectRole).toString();
    if (subjectText.isEmpty()) {
        subjectText = i18nc("@info thread without a subject", "(no subject)");
    }
    painter->drawText(subject, Qt::AlignLeft | Qt::AlignVCenter, painter->fontMetrics().elidedText(subjectText, Qt::ElideRight, subject.width()));

    // Line 3: snippet.
    const QRect snippet = line(2);
    painter->setPen(muted);
    painter->drawText(snippet,
                      Qt::AlignLeft | Qt::AlignVCenter,
                      painter->fontMetrics().elidedText(index.data(ThreadListModel::SnippetRole).toString(), Qt::ElideRight, snippet.width()));

    painter->restore();
}

}
