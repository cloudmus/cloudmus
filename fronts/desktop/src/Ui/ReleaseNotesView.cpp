#include "ReleaseNotesView.h"

#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>

#include <algorithm>

#include "OverlayScrollBar.h"
#include "SmoothScroller.h"
#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

ReleaseNotesView::ReleaseNotesView(QWidget* parent)
    : QTextBrowser(parent)
{
    setOpenExternalLinks(true);
    setFont(Theme::font(Theme::TextStyle::Body));
    setFrameShape(QFrame::NoFrame); // only the stylesheet's border
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    QPalette notesPalette = palette();
    notesPalette.setColor(QPalette::Link, Theme::palette().accent);
    setPalette(notesPalette);
    document()->setDocumentMargin(Theme::Spacing::space2);
    SmoothScroller::attach(this);
    OverlayScrollBar::attach(this);
}

void ReleaseNotesView::setNotes(const QString& markdown, const QStringList& versionLines, const QString& warning)
{
    setMarkdown(warning.isEmpty() ? markdown : QStringLiteral("**%1**\n\n").arg(warning) + markdown);
    // Air above each release but the first: the Markdown import gives a
    // version line the same small gap as any paragraph.
    QTextBlockFormat gap;
    gap.setTopMargin(Theme::Spacing::space5);
    QTextCursor cursor(document());
    if (!warning.isEmpty()) {
        // The warning is the first block: tinted, with a gap below it.
        QColor tint = Theme::palette().accent;
        tint.setAlphaF(0.18);
        QTextBlockFormat format;
        format.setBackground(tint);
        format.setBottomMargin(Theme::Spacing::space5);
        cursor.setPosition(document()->begin().position());
        cursor.mergeBlockFormat(format);
    }
    for (QTextBlock block = document()->begin(); block.isValid(); block = block.next()) {
        const QString text = block.text();
        const bool isVersionLine = !block.textList() && text != versionLines.value(0)
            && std::any_of(versionLines.cbegin(), versionLines.cend(),
                [&text](const QString& name) { return text == name || text.startsWith(name + QStringLiteral(" · ")); });
        if (isVersionLine) {
            cursor.setPosition(block.position());
            cursor.mergeBlockFormat(gap);
        }
    }
}

QStringList ReleaseNotesView::versionLinesOf(const QString& markdown)
{
    static const QRegularExpression head(QStringLiteral(R"(^\*\*([^*\n]+)\*\*(?: · [^\n]*)?$)"));
    QStringList names;
    for (const QString& paragraph : markdown.split(QStringLiteral("\n\n"))) {
        const QRegularExpressionMatch match = head.match(paragraph.trimmed());
        if (match.hasMatch())
            names.append(match.captured(1));
    }
    return names;
}

} // namespace Ui
