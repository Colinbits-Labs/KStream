// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QStyledItemDelegate>

namespace KStream::Ui
{

/// Paints a Mimestream-style three-line row: senders and date, subject with
/// star/attachment marks, then the snippet. Every colour comes from the palette.
class ThreadDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    /// Today: time; this year: day and month; older: short date.
    [[nodiscard]] static QString formatDate(const QDateTime &date, const QDateTime &now);
};

}
