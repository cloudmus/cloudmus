#pragma once

#include <QString>
#include <QWidget>

class QLineEdit;
class QToolButton;

namespace Ui {

// The toolbar over the active playlist's rows: its name and how many tracks,
// and a search button that brings the filter field into the name's place (as
// the mobile front does). The name slides and fades away to the left while
// the field comes in from the right, and back.
class PlaylistBar : public QWidget {
    Q_OBJECT

public:
    explicit PlaylistBar(QWidget* parent = nullptr);

    // Elided to the room there is, in full in the tooltip then. Another title
    // replaces the last one with the same slide.
    void setTitle(const QString& title, int count);

    QLineEdit* filterEdit() const;
    QToolButton* searchButton() const { return button_; }

    bool isFilterOpen() const;
    // Opens the filter (if it isn't) and puts the cursor in it.
    void openFilter();
    // Empties the field and gives the name its place back.
    void closeFilter(bool animate = true);

signals:
    // The field is closing with the keyboard in it: take it elsewhere.
    void focusReleased();

private:
    class Stage;

    void refreshButton();

    Stage* stage_;
    QToolButton* button_;
};

} // namespace Ui
