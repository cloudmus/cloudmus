#pragma once

#include <QFile>
#include <QStringList>

namespace About {

inline QStringList licenseParagraphs()
{
    QStringList paragraphs;
    for (const char* path : { ":/about/LICENSE", ":/about/ThorVG-LICENSE", ":/about/RapidJSON-LICENSE" }) {
        QFile file(QString::fromLatin1(path));
        if (file.open(QIODevice::ReadOnly)) {
            // Reflow the upstream notices to fit the width of the About page.
            for (const auto& block : QString::fromUtf8(file.readAll()).split(QStringLiteral("\n\n"))) {
                const auto paragraph = block.simplified();
                if (!paragraph.isEmpty())
                    paragraphs.append(paragraph);
            }
        }
    }
    return paragraphs;
}

} // namespace About
