#pragma once

class QPushButton;
class QString;
class QWidget;

namespace Ui {

class FlowLayout;

struct TileSection {
    // `foldedRows` > 0: a section with more tiles than fit in that many rows
    // shows only those, and a "Show all" button the rest; see fold().
    static TileSection create(const QString& title, QWidget* parent, int spacing, int foldedRows = 0);
    void clear();
    // Hides the tiles past the folded rows, by the width the rows have now:
    // to call when tiles come and when that width changes.
    void fold();
    // Shows only the folded rows again.
    void collapse();

    QWidget* box = nullptr;
    FlowLayout* flow = nullptr;
    QPushButton* more = nullptr;
    int foldedRows = 0;
};

} // namespace Ui
