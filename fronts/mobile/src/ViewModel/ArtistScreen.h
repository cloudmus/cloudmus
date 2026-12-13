#pragma once

#include <QObject>

#include "LargeCover.h"
#include "OpenArtist.h"
#include "RowsModel.h"

namespace App {
class Core;
}

namespace ViewModel {

class PlaylistScreen;

class ArtistScreen : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString name READ name NOTIFY nameChanged)
    // What a picture shown large says of it (Covers::ImageCaption::linesVariant()).
    Q_PROPERTY(QVariantList captionLines READ captionLines NOTIFY captionLinesChanged)
    Q_PROPERTY(QString coverUrl READ coverUrl NOTIFY coverUrlChanged)
    Q_PROPERTY(QString largeCoverUrl READ largeCoverUrl NOTIFY largeCoverUrlChanged)
    Q_PROPERTY(bool canSave READ canSave NOTIFY canSaveChanged)
    Q_PROPERTY(bool isSaved READ isSaved NOTIFY isSavedChanged)
    Q_PROPERTY(QString description READ description NOTIFY descriptionChanged)
    Q_PROPERTY(QString facts READ facts NOTIFY factsChanged)
    Q_PROPERTY(QString webUrl READ webUrl NOTIFY webUrlChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY failedChanged)
    Q_PROPERTY(QString errorText READ errorText NOTIFY errorTextChanged)
    Q_PROPERTY(int trackCount READ trackCount NOTIFY trackCountChanged)
    Q_PROPERTY(int albumCount READ albumCount NOTIFY albumCountChanged)
    Q_PROPERTY(int similarCount READ similarCount NOTIFY similarCountChanged)
    Q_PROPERTY(int linkCount READ linkCount NOTIFY linkCountChanged)

public:
    ArtistScreen(App::Core& core, PlaylistScreen& playlist, QObject* parent = nullptr);

    OpenArtist& open() { return open_; }
    RowsModel& albumRows() { return albums_; }
    RowsModel& similarRows() { return similar_; }
    RowsModel& linkRows() { return links_; }

    QString name() const { return open_.details().name; }
    QString coverUrl() const;
    QString largeCoverUrl() const { return largeCover_.url(); }
    bool canSave() const;
    bool isSaved() const;
    QString description() const { return open_.details().description.value_or(QString()); }
    QString facts() const { return open_.facts(); }
    QString webUrl() const { return open_.details().webUrl.value_or(QString()); }
    bool loading() const { return open_.loading(); }
    bool failed() const { return !open_.error().isEmpty(); }
    QString errorText() const { return open_.error(); }
    int trackCount() const;
    int albumCount() const { return albums_.rowCount(); }
    int similarCount() const { return similar_.rowCount(); }
    int linkCount() const { return links_.rowCount(); }

public slots:
    void requestLargeCover();
    // What the picture shown large says of itself (Covers::ImageCaption::linesVariant()).
    QVariantList captionLines() const;
    void toggleSaved();
    void setFilter(const QString& text);
    void retry() { open_.retry(); }
    void refresh() { open_.refresh(); }

signals:
    void largeCoverUrlChanged();
    void canSaveChanged();
    void isSavedChanged();
    void nameChanged();
    void captionLinesChanged();
    void descriptionChanged();
    void factsChanged();
    void webUrlChanged();
    void loadingChanged();
    void failedChanged();
    void errorTextChanged();
    void trackCountChanged();
    void albumCountChanged();
    void similarCountChanged();
    void linkCountChanged();
    void coverUrlChanged();

private:
    QString localCoverUrl(const QString& url) const;
    void rebuildRows();

    App::Core& core_;
    LargeCover largeCover_;
    PlaylistScreen& playlist_;
    OpenArtist open_;
    QString filter_;
    QString sourceId_;
    QString artistId_;
    RowsModel albums_;
    RowsModel similar_;
    RowsModel links_;
};

} // namespace ViewModel
