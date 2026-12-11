#include "TileSection.h"

#include <QHBoxLayout>
#include <QPushButton>
#include <QVBoxLayout>

#include "FlowLayout.h"
#include "PictureTile.h"
#include "SectionTitle.h"
#include "Spacing.h"
#include "Typography.h"

namespace Ui {

TileSection TileSection::create(const QString& title, QWidget* column, int spacing, int foldedRows)
{
    TileSection section;
    section.foldedRows = foldedRows;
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
    if (foldedRows > 0) {
        // As ArtistPanel's "Show more", under the tiles, in line with the heading.
        section.more = new QPushButton(section.box);
        section.more->setProperty("variant", "chip");
        section.more->setFont(Theme::font(Theme::TextStyle::Button));
        section.more->setText(QObject::tr("Show all"));
        section.more->hide();
        auto* line = new QHBoxLayout;
        line->setContentsMargins(PictureTile::padding, Theme::Spacing::space1, PictureTile::padding, 0);
        line->addWidget(section.more, 0, Qt::AlignLeft);
        layout->addLayout(line);
        QObject::connect(section.more, &QPushButton::clicked, section.more, [section]() mutable {
            section.more->setProperty("expanded", !section.more->property("expanded").toBool());
            section.fold();
        });
    }
    return section;
}

void TileSection::fold()
{
    if (!more)
        return;
    // As FlowLayout wraps: n tiles and n - 1 gaps in the width.
    int perRow = 1;
    // The widget's own hint: a hidden one's item reports none.
    if (const auto* first = flow->itemAt(0)) {
        const int step = first->widget()->sizeHint().width() + flow->spacing();
        perRow = qMax(1, (flow->parentWidget()->width() + flow->spacing()) / qMax(1, step));
    }
    const int shown = perRow * foldedRows;
    const bool expanded = more->property("expanded").toBool();
    for (int i = 0; i < flow->count(); ++i)
        flow->itemAt(i)->widget()->setVisible(expanded || i < shown);
    more->setVisible(flow->count() > shown);
    more->setText(expanded ? QObject::tr("Show less") : QObject::tr("Show all"));
}

void TileSection::collapse()
{
    if (more) {
        more->setProperty("expanded", false);
        fold();
    }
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
