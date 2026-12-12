#pragma once

#include <QString>
#include <QUrl>

#include "CoverArtCache.h"

namespace ViewModel {

inline QString fileUrl(const QString& path)
{
    return path.isEmpty() ? QString() : QUrl::fromLocalFile(path).toString();
}

inline QString coverFileUrl(Covers::CoverArtCache& cache, const QString& url,
    Covers::CoverArtCache::FileSize size = Covers::CoverArtCache::FileSize::Normal)
{
    return fileUrl(cache.localFile(url, size));
}

} // namespace ViewModel
