#pragma once

#include <QStringList>
#include <QTextBrowser>

namespace Ui {

// The notes of the releases, as Markdown, in the app's look: the update
// dialog's and the What's New dialog's.
class ReleaseNotesView : public QTextBrowser {
    Q_OBJECT

public:
    explicit ReleaseNotesView(QWidget* parent = nullptr);

    // `versionLines`: the names that head each release's notes, which get
    // air above them; `warning`: a line over the notes, tinted.
    void setNotes(const QString& markdown, const QStringList& versionLines, const QString& warning = QString());

    // The names of the releases in notes as Update::formatReleaseNotes()
    // writes them: "**0.9.0** · 3 October 2026".
    static QStringList versionLinesOf(const QString& markdown);
};

} // namespace Ui
