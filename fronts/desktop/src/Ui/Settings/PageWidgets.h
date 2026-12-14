#pragma once

#include <QString>

class QBoxLayout;
class QCheckBox;
class QComboBox;
class QLabel;
class QWidget;

namespace Ui::Settings {

class Page;

// The controls the settings pages build the same way, written once.

// A checkbox in the body font; toggling it tells `page` it may have become
// dirty.
QCheckBox* makeCheck(Page* page, QWidget* parent, const QString& text, bool checked);

// A line of secondary text, as a hint under a control or beside a value.
// Not word-wrapped: a caller that wants it sets that.
QLabel* makeHint(QWidget* parent, const QString& text = { });

// Adds "label, combo box" as a row of `layout` and returns the box. The
// caller fills it and only then connects its currentIndexChanged to
// dirtyChanged: adding the first item already changes the index, and the
// dialog answers by asking isDirty(), which reads the page's other boxes.
QComboBox* addComboRow(QBoxLayout* layout, QWidget* parent, const QString& label);

} // namespace Ui::Settings
