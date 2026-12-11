#include "TileSection.h"

#include <QVBoxLayout>

#include "FlowLayout.h"
#include "PictureTile.h"
#include "SectionTitle.h"
#include "Spacing.h"

namespace Ui {

TileSection TileSection::create(const QString& title, QWidget* column, int spacing)
{
    TileSection section;
    section.box = new QWidget(column);
    auto* layout = new QVBoxLayout(section.box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space1);
    if (!title.isEmpty()) {
        auto* heading = new QHBoxLayout;
        heading->setContentsMargins(PictureTile::padding, 0, PictureTile::padding, 0);
        heading->addWidget(new SectionTitle(title, section.box));
        layout->addLayout(heading);
    }
    auto* rows = new QWidget(section.box);
    section.flow = new FlowLayout(rows);
    section.flow->setSpacing(spacing);
    layout->addWidget(rows);
    return section;
}

void TileSection::clear()
{
    while (QLayoutItem* item = flow->takeAt(0)) {
        // Later: this may be answering a click on one of them.
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    flow->invalidate();
}

} // namespace Ui
