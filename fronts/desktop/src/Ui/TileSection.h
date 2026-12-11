#pragma once

class QString;
class QWidget;

namespace Ui {

class FlowLayout;

struct TileSection {
    static TileSection create(const QString& title, QWidget* parent, int spacing);
    void clear();

    QWidget* box = nullptr;
    FlowLayout* flow = nullptr;
};

} // namespace Ui
