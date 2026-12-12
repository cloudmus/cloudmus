#include "TrackFilterField.h"

#include <QAction>
#include <QCoreApplication>
#include <QLineEdit>
#include <QStyle>
#include <QToolButton>

#include <utility>

#include "Icons.h"

namespace Ui {

void configureTrackFilterField(QLineEdit* field, std::function<void(const QString&)> openSearch)
{
    auto* leading = field->addAction(QIcon(), QLineEdit::LeadingPosition);
    // QLineEdit puts its built-in clear button nearest the text.
    auto* clear = field->addAction(QIcon(), QLineEdit::TrailingPosition);
    auto* everywhere = field->addAction(QIcon(), QLineEdit::TrailingPosition);
    const QString label = QCoreApplication::translate("TrackFilterField", "Search everywhere");
    everywhere->setText(label);
    everywhere->setToolTip(label);
    for (auto* button : field->findChildren<QToolButton*>()) {
        if (button->defaultAction() == everywhere)
            button->setAccessibleName(label);
    }
    Theme::followTheme(field, [field, leading, clear, everywhere] {
        leading->setIcon(Theme::icon(QStringLiteral("search"), Theme::IconColor::InkTertiary, 16));
        clear->setIcon(field->style()->standardIcon(QStyle::SP_LineEditClearButton, nullptr, field));
        everywhere->setIcon(Theme::icon(QStringLiteral("public"), Theme::IconColor::Ink, 16));
    });
    const auto updateActions = [clear, everywhere](const QString& text) {
        clear->setVisible(!text.isEmpty());
        everywhere->setVisible(!text.isEmpty());
    };
    updateActions(field->text());
    QObject::connect(field, &QLineEdit::textChanged, field, updateActions);
    QObject::connect(clear, &QAction::triggered, field, [field] {
        field->selectAll();
        field->del();
    });
    QObject::connect(everywhere, &QAction::triggered, field,
        [field, openSearch = std::move(openSearch)] { openSearch(field->text()); });
}

} // namespace Ui
