#pragma once

#include <QStringList>
#include <QWidget>

namespace Ui {

// What a source can do, as tags: ViewModel::SourcePage::capabilityIds().
// Worded as the mobile front's.
class CapabilityTags : public QWidget {
    Q_OBJECT

public:
    explicit CapabilityTags(QWidget* parent = nullptr);

    void setCapabilities(const QStringList& ids);
    bool isEmpty() const { return ids_.isEmpty(); }

private:
    static QString title(const QString& id);

    QStringList ids_;
};

} // namespace Ui
