#pragma once

#include <QHash>
#include <QImage>
#include <QQuickPaintedItem>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace Ui {

// One of the introduction's pictures, drawn as the desktop draws it
// (Intro::paintArt()) instead of out of QML items: an experiment, on the
// Developer page. All of it is drawn anew, and handed to the GPU, each time
// `time` changes.
class IntroArt : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString art MEMBER art_ NOTIFY changed)
    // The picture's side; the item has to be larger, by its `reach`.
    Q_PROPERTY(qreal side MEMBER side_ NOTIFY changed)
    // Milliseconds into its motion.
    Q_PROPERTY(qreal time MEMBER time_ NOTIFY changed)
    Q_PROPERTY(QColor accent MEMBER accent_ NOTIFY changed)
    // Their URLs, as the sources' model has them; empty for one with none.
    Q_PROPERTY(QStringList sourceIcons MEMBER sourceIcons_ NOTIFY changed)
    // How far the picture goes from the middle, as a share of its side.
    Q_PROPERTY(qreal reach READ reach CONSTANT)

public:
    explicit IntroArt(QQuickItem* parent = nullptr);

    qreal reach() const;
    void paint(QPainter* painter) override;

signals:
    void changed();

private:
    QImage icon(const QString& name, const QColor& color, int pixels);

    QString art_;
    qreal side_ = 0;
    qreal time_ = 0;
    QColor accent_;
    QStringList sourceIcons_;
    // Only paint()'s, which runs on the render thread.
    QHash<QString, QImage> icons_;
};

} // namespace Ui
