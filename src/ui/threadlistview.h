// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QListView>

namespace KStream::Ui
{

/// The thread list. When it has no rows it says why (loading, empty mailbox,
/// no search hits) instead of showing a blank pane.
class ThreadListView : public QListView
{
    Q_OBJECT

public:
    explicit ThreadListView(QWidget *parent = nullptr);

    [[nodiscard]] QString placeholderText() const;
    void setPlaceholderText(const QString &text);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_placeholder;
};

}
