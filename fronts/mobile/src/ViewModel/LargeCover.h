#pragma once

#include <QUrl>

#include <utility>

#include "CoverArtCache.h"

namespace ViewModel {

class LargeCover {
public:
    explicit LargeCover(Covers::CoverArtCache& covers)
        : covers_(covers)
    {
    }

    const QString& url() const { return fileUrl_; }

    bool update(const QString& source, const QString& id, const QString& preferred, const QString& fallback)
    {
        const QString cover = preferred.isEmpty() ? fallback : preferred;
        if (source_ == source && id_ == id && cover_ == cover)
            return false;
        if (source_ != source || id_ != id)
            requested_ = false;
        source_ = source;
        id_ = id;
        cover_ = cover;
        const QString old = std::exchange(fileUrl_, QString());
        ready(cover_);
        return old != fileUrl_;
    }

    bool request()
    {
        requested_ = true;
        return ready(cover_);
    }

    bool ready(const QString& cover)
    {
        if (!requested_ || cover.isEmpty() || cover != cover_)
            return false;
        covers_.assignSource(source_, cover_);
        const QString file = covers_.localFile(cover_, Covers::CoverArtCache::FileSize::Large);
        const QString url = file.isEmpty() ? QString() : QUrl::fromLocalFile(file).toString();
        if (fileUrl_ == url)
            return false;
        fileUrl_ = url;
        return true;
    }

private:
    Covers::CoverArtCache& covers_;
    QString source_;
    QString id_;
    QString cover_;
    QString fileUrl_;
    bool requested_ = false;
};

} // namespace ViewModel
