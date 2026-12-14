#pragma once

#include <QCoreApplication>
#include <QEvent>
#include <QObject>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include "Slides.h"

namespace Ui {

// Intro::slides() for QML: what the first launch tells, as { art, seed,
// title, text }. Told anew as the language changes: the engine retranslates
// its own qsTr() only.
class IntroSlides : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantList slides READ slides NOTIFY slidesChanged)
public:
    explicit IntroSlides(QObject* parent = nullptr) : QObject(parent)
    {
        QCoreApplication::instance()->installEventFilter(this);
    }
    QVariantList slides() const
    {
        QVariantList list;
        for (const Intro::Slide& slide : Intro::slides(Intro::Device::Phone))
            list.append(QVariantMap { { QStringLiteral("art"), slide.art }, { QStringLiteral("seed"), slide.seed },
                { QStringLiteral("title"), slide.title }, { QStringLiteral("text"), slide.text } });
        return list;
    }
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (event->type() == QEvent::LanguageChange && watched == QCoreApplication::instance())
            emit slidesChanged();
        return QObject::eventFilter(watched, event);
    }
signals:
    void slidesChanged();
};

} // namespace Ui
