// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QListView>

namespace KStream::Ui
{

/// The thread list. When it has no rows it says why (loading, empty mailbox,
/// no search hits) instead of showing a blank pane, and it asks the model for
/// more rows a screen before the end, so the next page is usually there by the
/// time it is scrolled to.
class ThreadListView : public QListView
{
    Q_OBJECT

public:
    explicit ThreadListView(QWidget *parent = nullptr);

    [[nodiscard]] QString placeholderText() const;
    void setPlaceholderText(const QString &text);

    /// Calls fetchMore() when fewer rows are left below the view than fit on
    /// screen and the model has more.
    void fetchMoreIfNearEnd();

protected:
    void paintEvent(QPaintEvent *event) override;
    void verticalScrollbarValueChanged(int value) override;
    void updateGeometries() override;

private:
    QString m_placeholder;
};

}
