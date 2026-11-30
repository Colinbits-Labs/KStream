// SPDX-FileCopyrightText: 2026 Colin Wood
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "mail/thread.h"

#include <QHash>
#include <QWidget>

class QLabel;
class QStackedLayout;
class QVBoxLayout;

namespace KStream::Ui
{

/// The conversation pane: subject, labels, then one card per message. Read
/// messages start collapsed to a one-line snippet, as in Mimestream.
///
/// Bodies are plain text until milestone 3 replaces them with the sandboxed
/// WebEngine reader.
class ReaderView : public QWidget
{
    Q_OBJECT

public:
    explicit ReaderView(QWidget *parent = nullptr);

    /// Display names for the labels worth showing above a conversation.
    void setLabelNames(QHash<QString, QString> labelNames);

    void setThread(const Mail::Thread &thread);
    /// Refreshes the label line without rebuilding (and re-collapsing) the messages.
    void updateLabels(const Mail::Thread &thread);
    void clear();

    [[nodiscard]] QString threadId() const;
    [[nodiscard]] QString subject() const;

private:
    QHash<QString, QString> m_labelNames;
    QString m_threadId;
    QStackedLayout *m_stack;
    QWidget *m_placeholder;
    QWidget *m_conversation;
    QLabel *m_subject;
    QLabel *m_labels;
    QVBoxLayout *m_messages;
};

}
