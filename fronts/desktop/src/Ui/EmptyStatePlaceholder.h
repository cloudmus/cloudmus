#pragma once

#include <QWidget>

class QLabel;
class QPushButton;

namespace Ui {

// Shown in the content area in place of contentSplitter_/sourcePanel_
// until the user's first selection (a playlist, History, or a source) —
// see MainWindow::refreshMainList(). Static: logo + app name + a hint to pick
// something. The compact form shows a message and an optional retry action.
class EmptyStatePlaceholder : public QWidget {
    Q_OBJECT

public:
    explicit EmptyStatePlaceholder(QWidget* parent = nullptr);
    EmptyStatePlaceholder(const QString& hint, QWidget* parent);

    void setHint(const QString& hint);
    void setRetryAvailable(bool available);

signals:
    void retryRequested();

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void addHint(const QString& hint, bool branded);
    QLabel* hint_ = nullptr;
    QPushButton* retry_ = nullptr;
};

} // namespace Ui
