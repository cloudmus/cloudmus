#pragma once

#include <QVariantList>
#include <QVariantMap>

#include "Models.h"

namespace ViewModel {

// Artists as a replica can carry them: {id, name}.
inline QVariantList artistRows(const QList<Artist>& artists)
{
    QVariantList rows;
    for (const Artist& artist : artists)
        rows.append(QVariantMap { { QStringLiteral("id"), artist.id }, { QStringLiteral("name"), artist.name } });
    return rows;
}

} // namespace ViewModel
