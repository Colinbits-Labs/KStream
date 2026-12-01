// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#include "sidebar.h"

#include "mail/labels.h"
#include "threadlistmodel.h"

#include <KLocalizedString>

#include <QHeaderView>
#include <QPainter>
#include <QStandardItemModel>
#include <QStyledItemDelegate>

using namespace Qt::StringLiterals;

namespace KStream::Ui
{
namespace
{

namespace L = Mail::Labels;

class SidebarDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        const int padding = option.fontMetrics.height() / 2;
        size.setHeight(size.height() + (index.data(Sidebar::HeaderRole).toBool() ? padding * 2 : padding));
        return size;
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyleOptionViewItem opt = option;
        if (index.data(Sidebar::HeaderRole).toBool()) {
            initStyleOption(&opt, index);
            painter->save();
            QFont font = opt.font;
            font.setWeight(QFont::DemiBold);
            painter->setFont(font);
            painter->setPen(opt.palette.color(QPalette::PlaceholderText));
            const QRect r = opt.rect.adjusted(opt.fontMetrics.height() / 2, 0, 0, -opt.fontMetrics.height() / 4);
            painter->drawText(r, Qt::AlignLeft | Qt::AlignBottom, opt.fontMetrics.elidedText(opt.text, Qt::ElideRight, r.width()));
            painter->restore();
            return;
        }

        QStyledItemDelegate::paint(painter, opt, index);
        const int count = index.data(Sidebar::CountRole).toInt();
        if (count == 0) {
            return;
        }
        painter->save();
        const bool selected = opt.state.testFlag(QStyle::State_Selected);
        painter->setPen(opt.palette.color(selected ? QPalette::HighlightedText : QPalette::PlaceholderText));
        const QRect r = opt.rect.adjusted(0, 0, -opt.fontMetrics.height() / 2, 0);
        painter->drawText(r, Qt::AlignRight | Qt::AlignVCenter, QLocale().toString(count));
        painter->restore();
    }
};

/// A dot in a label's Gmail colour, sized for an icon of @p size.
QIcon swatch(const QColor &color, const QColor &outline, int size, qreal devicePixelRatio)
{
    QPixmap pixmap(QSize(size, size) * devicePixelRatio);
    pixmap.setDevicePixelRatio(devicePixelRatio);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(outline);
    painter.setBrush(color);
    const qreal diameter = size * 0.625;
    QRectF dot(0, 0, diameter, diameter);
    dot.moveCenter(QRectF(0, 0, size, size).center());
    painter.drawEllipse(dot);
    return {pixmap};
}

QStandardItem *makeHeader(const QString &title)
{
    auto *item = new QStandardItem(title);
    item->setData(true, Sidebar::HeaderRole);
    item->setFlags(Qt::ItemIsEnabled);
    return item;
}

}

Sidebar::Sidebar(ThreadListModel *threads, QWidget *parent)
    : QTreeView(parent)
    , m_model(new QStandardItemModel(this))
    , m_threads(threads)
{
    setModel(m_model);
    setItemDelegate(new SidebarDelegate(this));
    setHeaderHidden(true);
    setRootIsDecorated(false);
    setFrameShape(QFrame::NoFrame);
    setUniformRowHeights(false);
    setEditTriggers(NoEditTriggers);
    const int icon = style()->pixelMetric(QStyle::PM_SmallIconSize);
    setIconSize(QSize(icon, icon));
    // The Window role matches the sidebars of System Settings and Dolphin's Places panel.
    setBackgroundRole(QPalette::Window);
    viewport()->setBackgroundRole(QPalette::Window);

    connect(selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex &current) {
        // Headers and label folders only group mailboxes.
        if (!current.isValid() || !current.flags().testFlag(Qt::ItemIsSelectable)) {
            return;
        }
        Q_EMIT mailboxSelected({current.data(QueryRole).toStringList()}, current.data(Qt::DisplayRole).toString());
    });
    connect(threads, &QAbstractItemModel::dataChanged, this, &Sidebar::refreshCounts);
    connect(threads, &QAbstractItemModel::modelReset, this, &Sidebar::refreshCounts);
    connect(threads, &QAbstractItemModel::rowsInserted, this, &Sidebar::refreshCounts);
}

void Sidebar::setAccount(const QString &account, const QList<Mail::Label> &labels)
{
    m_model->clear();
    m_mailboxes.clear();
    m_labelCounts.clear();

    auto *accountHeader = makeHeader(account);
    m_model->appendRow(accountHeader);
    m_mailboxes.insert(Mailbox::Inbox, addMailbox(accountHeader, i18nc("@item mailbox", "Inbox"), u"mail-folder-inbox"_s, {L::Inbox}));
    m_mailboxes.insert(Mailbox::Starred, addMailbox(accountHeader, i18nc("@item mailbox", "Starred"), u"starred"_s, {L::Starred}));
    m_mailboxes.insert(Mailbox::Sent, addMailbox(accountHeader, i18nc("@item mailbox", "Sent"), u"mail-folder-sent"_s, {L::Sent}));
    auto *drafts = addMailbox(accountHeader, i18nc("@item mailbox", "Drafts"), u"document-edit"_s, {L::Draft});
    drafts->setData(true, ShowTotalRole);
    m_mailboxes.insert(Mailbox::Drafts, drafts);
    m_mailboxes.insert(Mailbox::AllMail, addMailbox(accountHeader, i18nc("@item mailbox", "All Mail"), u"folder-mail"_s, {}));
    m_mailboxes.insert(Mailbox::Spam, addMailbox(accountHeader, i18nc("@item mailbox", "Spam"), u"mail-mark-junk"_s, {L::Spam}));
    m_mailboxes.insert(Mailbox::Trash, addMailbox(accountHeader, i18nc("@item mailbox", "Trash"), u"user-trash"_s, {L::Trash}));

    // Like Gmail's sidebar: each category holds all of its mail, archived or
    // not, and Primary is not listed.
    auto *categoriesHeader = makeHeader(i18nc("@title sidebar section", "Categories"));
    m_model->appendRow(categoriesHeader);
    addMailbox(categoriesHeader, i18nc("@item mail category", "Social"), u"system-users"_s, {L::CategorySocial});
    addMailbox(categoriesHeader, i18nc("@item mail category", "Updates"), u"dialog-information"_s, {L::CategoryUpdates});
    addMailbox(categoriesHeader, i18nc("@item mail category", "Forums"), u"dialog-messages"_s, {L::CategoryForums});
    addMailbox(categoriesHeader, i18nc("@item mail category", "Promotions"), u"tag"_s, {L::CategoryPromotions});

    if (!labels.isEmpty()) {
        auto *labelsHeader = makeHeader(i18nc("@title sidebar section", "Labels"));
        m_model->appendRow(labelsHeader);
        addLabels(labelsHeader, labels);
    }

    expandAll();
    refreshCounts();
}

void Sidebar::select(Mailbox mailbox)
{
    setCurrentIndex(m_mailboxes.value(mailbox)->index());
}

void Sidebar::drawBranches(QPainter *painter, const QRect &rect, const QModelIndex &index) const
{
    // Only the disclosure arrow: Breeze's connecting lines look like a file
    // tree, not a Places-style sidebar.
    if (!model()->hasChildren(index) || index.data(HeaderRole).toBool()) {
        return;
    }
    QStyleOption opt;
    opt.initFrom(this);
    const int size = indentation();
    opt.rect = QRect(rect.right() - size + 1, rect.top(), size, rect.height());
    // Arrow primitives, because Breeze's PE_IndicatorBranch adds a stub line.
    const auto arrow = isExpanded(index) ? QStyle::PE_IndicatorArrowDown : (isRightToLeft() ? QStyle::PE_IndicatorArrowLeft : QStyle::PE_IndicatorArrowRight);
    style()->drawPrimitive(arrow, &opt, painter, this);
}

QStandardItem *Sidebar::addMailbox(QStandardItem *parent, const QString &title, const QString &icon, const QStringList &labels)
{
    auto *item = new QStandardItem(QIcon::fromTheme(icon), title);
    item->setData(labels, QueryRole);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    parent->appendRow(item);
    return item;
}

void Sidebar::addLabels(QStandardItem *header, const QList<Mail::Label> &labels)
{
    // Gmail's palette has near-white and near-black backgrounds; an outline
    // keeps those dots visible on either theme.
    QColor outline = palette().color(QPalette::WindowText);
    outline.setAlphaF(0.3);
    const int iconSize = this->iconSize().width();

    // Gmail nests labels by name alone: "Work/Clients" sits under "Work",
    // which need not be a label itself and is then only a folder.
    QHash<QString, QStandardItem *> byPath;
    for (const auto &label : labels) {
        QStandardItem *item = header;
        QString path;
        const QStringList segments = label.name.split(u'/', Qt::SkipEmptyParts);
        for (const auto &segment : segments) {
            path += path.isEmpty() ? segment : u'/' + segment;
            QStandardItem *&child = byPath[path];
            if (!child) {
                child = new QStandardItem(QIcon::fromTheme(u"folder"_s), segment);
                child->setFlags(Qt::ItemIsEnabled);
                item->appendRow(child);
            }
            item = child;
        }
        // The label's row may already exist as a folder made for a child.
        item->setIcon(label.color.isValid() ? swatch(label.color, outline, iconSize, devicePixelRatioF()) : QIcon::fromTheme(u"tag"_s));
        item->setData(QStringList{label.id}, QueryRole);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    }
}

QStringList Sidebar::countedLabelIds() const
{
    QStringList ids;
    forEachMailbox([&](QStandardItem *item) {
        const QStringList labels = item->data(QueryRole).toStringList();
        if (!labels.isEmpty()) {
            ids.append(labels.constLast());
        }
    });
    return ids;
}

void Sidebar::setLabelCounts(const QHash<QString, Mail::LabelCounts> &counts)
{
    m_labelCounts = counts;
    refreshCounts();
}

void Sidebar::refreshCounts()
{
    forEachMailbox([&](QStandardItem *item) {
        const Mail::MailboxQuery query{item->data(QueryRole).toStringList()};
        // Unread counts on All Mail/Spam/Trash are noise; Gmail hides them too.
        if (query.requiredLabels.isEmpty() || query.requiredLabels.contains(L::Trash)) {
            item->setData(0, CountRole);
            return;
        }
        const bool total = item->data(ShowTotalRole).toBool();
        int count = 0;
        if (m_labelCounts.isEmpty()) {
            count = total ? m_threads->count(query) : m_threads->unreadCount(query);
        } else {
            const Mail::LabelCounts counts = m_labelCounts.value(query.requiredLabels.constLast());
            count = total ? counts.threadsTotal : counts.threadsUnread;
        }
        item->setData(count, CountRole);
    });
}

void Sidebar::forEachMailbox(const std::function<void(QStandardItem *)> &visit) const
{
    std::function<void(QStandardItem *)> walk = [&](QStandardItem *item) {
        if (!item->data(HeaderRole).toBool()) {
            visit(item);
        }
        for (int row = 0; row < item->rowCount(); ++row) {
            walk(item->child(row));
        }
    };
    for (int row = 0; row < m_model->rowCount(); ++row) {
        walk(m_model->item(row));
    }
}
}
