#include "Settings/PageWidgets.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QStyledItemDelegate>

#include "Settings/Page.h"
#include "Spacing.h"
#include "Typography.h"

namespace Ui::Settings {

QCheckBox* makeCheck(Page* page, QWidget* parent, const QString& text, bool checked)
{
    auto* check = new QCheckBox(text, parent);
    check->setChecked(checked);
    check->setFont(Theme::font(Theme::TextStyle::Body));
    QObject::connect(check, &QCheckBox::toggled, page, &Page::dirtyChanged);
    return check;
}

QLabel* makeHint(QWidget* parent, const QString& text)
{
    auto* hint = new QLabel(text, parent);
    hint->setProperty("hint", true);
    hint->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    return hint;
}

QComboBox* addComboRow(QBoxLayout* layout, QWidget* parent, const QString& label)
{
    auto* text = new QLabel(label, parent);
    text->setFont(Theme::font(Theme::TextStyle::Body));
    auto* combo = new QComboBox(parent);
    combo->setFont(Theme::font(Theme::TextStyle::Body));
    // See DownloadsPage: only a QStyledItemDelegate honors the ::item QSS.
    combo->setItemDelegate(new QStyledItemDelegate(combo));
    auto* row = new QHBoxLayout;
    row->setSpacing(Theme::Spacing::space3);
    row->addWidget(text);
    row->addWidget(combo);
    row->addStretch(1);
    layout->addLayout(row);
    return combo;
}

} // namespace Ui::Settings
