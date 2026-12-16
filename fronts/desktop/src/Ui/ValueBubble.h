#pragma once

#include <QEasingCurve>
#include <QPoint>
#include <QString>
#include <QWidget>

class QVariantAnimation;

namespace Ui {

// A small rounded chip with a downward pointer triangle floating above an
// anchor (a slider handle, a remote guest badge). Pops in from its pointer
// tip (fade + scale + slight rise) on pop() and back out on dismiss(); never
// takes mouse input.
class ValueBubble : public QWidget {
    Q_OBJECT

public:
    explicit ValueBubble(QWidget* parent);

    // Maximum text width before eliding with an ellipsis (0 = no cap).
    void setMaxTextWidth(int maxWidth) { maxTextWidth_ = maxWidth; }

    // `tip` is where the pointer should point, in parent coordinates.
    void setContent(const QString& text, const QPoint& tip);

    void pop();
    void dismiss();

    const QString& text() const { return text_; }
    bool isActive() const { return active_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void animateTo(qreal target, QEasingCurve::Type curve);

    QString text_;
    QString displayText_;
    int maxTextWidth_ = 0;
    int pointerX_ = 0;
    qreal progress_ = 0.0;
    bool active_ = false;
    QVariantAnimation* anim_ = nullptr;
};

} // namespace Ui
