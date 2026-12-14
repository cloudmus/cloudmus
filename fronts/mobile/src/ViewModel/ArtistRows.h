#pragma once

#include <QVariantList>
#include <QVariantMap>

#include "Models.h"

namespace ViewModel {

// Artists as a replica can carry them: {id, name}.
template <typename T> QVariantList artistRows(const QList<T>& artists)
{
    QVariantList rows;
    for (const T& artist : artists)
        rows.append(QVariantMap { { QStringLiteral("id"), artist.id }, { QStringLiteral("name"), artist.name } });
    return rows;
}

} // namespace ViewModel
