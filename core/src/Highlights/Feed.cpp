#include "Feed.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QVariantMap>

#include <algorithm>
#include <utility>

#include "Animation.h"
#include "Languages.h"
#include "Translator.h"

namespace Highlights {

namespace {

Q_LOGGING_CATEGORY(lcHighlights, "cloudmus.highlights")

constexpr int kMaxRedirects = 5;

QString deviceKey(Intro::Device device)
{
    return device == Intro::Device::Phone ? QStringLiteral("phone") : QStringLiteral("computer");
}

bool isValidArtPath(const QString& path, QString* hash8 = nullptr)
{
    static const QRegularExpression pattern(QStringLiteral(R"(^\d+\.\d+\.\d+/[a-z0-9-]+-([0-9a-f]{8})\.json$)"));
    const QRegularExpressionMatch match = pattern.match(path);
    if (!match.hasMatch())
        return false;
    if (hash8 != nullptr)
        *hash8 = match.captured(1);
    return true;
}

bool verifyLottieBytes(const QByteArray& bytes, const QString& expectedHash8)
{
    if (bytes.isEmpty() || bytes.size() > Lottie::Animation::kMaxBytes)
        return false;
    const QByteArray digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
    if (!digest.startsWith(expectedHash8.toLatin1()))
        return false;
    Lottie::Animation animation(bytes);
    return !animation.isNull();
}

bool writeAtomically(const QString& filePath, const QByteArray& bytes)
{
    const QFileInfo info(filePath);
    if (!QDir().mkpath(info.absolutePath()))
        return false;
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(lcHighlights).noquote() << "can't write" << filePath << ":" << file.errorString();
        return false;
    }
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        qCWarning(lcHighlights).noquote() << "can't save" << filePath << ":" << file.errorString();
        file.cancelWriting();
        return false;
    }
    return true;
}

QByteArray readCappedFile(const QString& filePath, qsizetype maxBytes)
{
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly))
        return { };
    if (file.size() > maxBytes)
        return { };
    QByteArray bytes = file.read(maxBytes + 1);
    if (bytes.size() > maxBytes)
        return { };
    return bytes;
}

struct ParsedSlide {
    Slide slide;
    QString artRelPath;
    QString hash8;
};

struct ParsedRelease {
    Update::Version version;
    QList<ParsedSlide> slides;
};

struct ParsedIndex {
    QList<ParsedRelease> releases;
    QSet<QString> namedArtPaths;
};

std::optional<ParsedIndex> parseIndex(const QByteArray& json, Intro::Device device)
{
    const QJsonDocument doc = QJsonDocument::fromJson(json);
    if (!doc.isObject())
        return std::nullopt;
    const QJsonObject root = doc.object();
    const QJsonValue releasesVal = root.value(QLatin1String("releases"));
    if (!releasesVal.isArray())
        return std::nullopt;

    const QString devKey = deviceKey(device);
    ParsedIndex result;

    for (const QJsonValue& relVal : releasesVal.toArray()) {
        if (!relVal.isObject())
            continue;
        const QJsonObject relObj = relVal.toObject();
        const QJsonValue verVal = relObj.value(QLatin1String("version"));
        const QJsonValue slidesVal = relObj.value(QLatin1String("slides"));
        if (!verVal.isString() || !slidesVal.isArray())
            continue;
        const std::optional<Update::Version> version = Update::parseVersion(verVal.toString());
        if (!version || version->dev)
            continue;

        ParsedRelease release;
        release.version = *version;

        for (const QJsonValue& slideVal : slidesVal.toArray()) {
            if (!slideVal.isObject())
                continue;
            const QJsonObject slideObj = slideVal.toObject();

            // Collect all valid art paths referenced anywhere in the index so
            // stale cache cleanup never drops pictures still named for another
            // device or release.
            const QJsonValue artVal = slideObj.value(QLatin1String("art"));
            QString selectedArt;
            if (artVal.isString()) {
                const QString path = artVal.toString();
                if (isValidArtPath(path))
                    result.namedArtPaths.insert(path);
                selectedArt = path;
            } else if (artVal.isObject()) {
                const QJsonObject artObj = artVal.toObject();
                for (auto it = artObj.begin(); it != artObj.end(); ++it) {
                    if (it.value().isString() && isValidArtPath(it.value().toString()))
                        result.namedArtPaths.insert(it.value().toString());
                }
                if (artObj.value(devKey).isString())
                    selectedArt = artObj.value(devKey).toString();
            } else {
                continue;
            }

            if (slideObj.contains(QLatin1String("devices"))) {
                const QJsonValue devVal = slideObj.value(QLatin1String("devices"));
                if (!devVal.isArray())
                    continue;
                const QJsonArray devArr = devVal.toArray();
                const bool matches = std::any_of(devArr.cbegin(), devArr.cend(),
                    [&devKey](const QJsonValue& v) { return v.isString() && v.toString() == devKey; });
                if (!matches)
                    continue;
            }

            QString hash8;
            if (!isValidArtPath(selectedArt, &hash8))
                continue;

            const QJsonValue idVal = slideObj.value(QLatin1String("id"));
            if (!idVal.isString() || idVal.toString().isEmpty())
                continue;

            if (slideObj.contains(QLatin1String("seed")) && !slideObj.value(QLatin1String("seed")).isString())
                continue;

            const QJsonValue textsVal = slideObj.value(QLatin1String("texts"));
            if (!textsVal.isObject())
                continue;
            const QJsonObject textsObj = textsVal.toObject();
            QHash<QString, SlideText> parsedTexts;
            for (auto it = textsObj.begin(); it != textsObj.end(); ++it) {
                if (!it.value().isObject())
                    continue;
                const QJsonObject entry = it.value().toObject();
                const QJsonValue titleVal = entry.value(QLatin1String("title"));
                const QJsonValue textVal = entry.value(QLatin1String("text"));
                if (!titleVal.isString() || titleVal.toString().isEmpty() || !textVal.isString()
                    || textVal.toString().isEmpty())
                    continue;
                SlideText st;
                st.title = titleVal.toString();
                st.text = textVal.toString();
                const QJsonValue phoneVal = entry.value(QLatin1String("textPhone"));
                if (phoneVal.isString() && !phoneVal.toString().isEmpty())
                    st.textPhone = phoneVal.toString();
                parsedTexts.insert(it.key(), std::move(st));
            }
            if (!parsedTexts.contains(QStringLiteral("en")))
                continue;

            ParsedSlide parsed;
            parsed.slide.id = idVal.toString();
            parsed.slide.version = *version;
            parsed.slide.seed = slideObj.value(QLatin1String("seed")).toString();
            parsed.slide.texts = std::move(parsedTexts);
            parsed.slide.device = device;
            parsed.artRelPath = std::move(selectedArt);
            parsed.hash8 = std::move(hash8);
            release.slides.append(std::move(parsed));
        }
        result.releases.append(std::move(release));
    }

    std::stable_sort(result.releases.begin(), result.releases.end(),
        [](const ParsedRelease& a, const ParsedRelease& b) { return a.version > b.version; });
    return result;
}

void removeStalePictures(const QString& cacheDir, const QSet<QString>& namedArtPaths)
{
    const QDir root(cacheDir);
    if (!root.exists())
        return;

    QStringList dirs;
    QDirIterator it(cacheDir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        const QString rel
            = QDir::cleanPath(root.relativeFilePath(info.filePath())).replace(QLatin1Char('\\'), QLatin1Char('/'));
        if (info.isDir()) {
            dirs.append(info.filePath());
            continue;
        }
        if (rel == QLatin1String("index.json"))
            continue;
        if (!namedArtPaths.contains(rel))
            QFile::remove(info.filePath());
    }
    // Deepest subdirectories first so nested empty folders clean up too.
    std::sort(dirs.begin(), dirs.end(), [](const QString& a, const QString& b) { return a.size() > b.size(); });
    for (const QString& dir : dirs)
        QDir().rmdir(dir);
}

class FetchRequest final : public Request {
public:
    FetchRequest(QNetworkAccessManager& network, Intro::Device device, QString cacheDir, QUrl indexUrl,
        QString userAgent, std::function<bool(const Update::Version&)> wanted, int timeoutMs, QObject* parent)
        : Request(parent)
        , network_(network)
        , device_(device)
        , cacheDir_(std::move(cacheDir))
        , indexUrl_(std::move(indexUrl))
        , userAgent_(std::move(userAgent))
        , wanted_(std::move(wanted))
    {
        timeoutTimer_.setSingleShot(true);
        connect(&timeoutTimer_, &QTimer::timeout, this, &FetchRequest::onTimeout);
        timeoutTimer_.start(qMax(0, timeoutMs));
        QTimer::singleShot(0, this, &FetchRequest::start);
    }

    ~FetchRequest() override
    {
        finished_ = true;
        timeoutTimer_.stop();
        abortAllReplies();
    }

private:
    struct Candidate {
        enum class State {
            Pending,
            Ready,
            Dropped,
        };
        Slide slide;
        QString artRelPath;
        QString hash8;
        QString cachePath;
        State state = State::Pending;
    };

    struct ReplyState {
        QPointer<QNetworkReply> reply;
        QByteArray buffer;
        QUrl currentUrl;
        int redirects = 0;
        bool aborted = false;
    };

    void start()
    {
        if (finished_)
            return;
        if (!indexUrl_.isValid() || indexUrl_.isEmpty()) {
            useCachedIndexFallback();
            return;
        }
        startGet(indexUrl_, Feed::kMaxIndexBytes, [this](bool ok, const QByteArray& body) { onIndexReply(ok, body); });
    }

    void startGet(const QUrl& url, qsizetype maxBytes, std::function<void(bool, QByteArray)> onDone)
    {
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::UserAgentHeader, userAgent_);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
        request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
        request.setMaximumRedirectsAllowed(kMaxRedirects);

        QNetworkReply* reply = network_.get(request);
        auto state = std::make_shared<ReplyState>();
        state->reply = reply;
        state->currentUrl = url;
        replies_.append(reply);

        connect(reply, &QNetworkReply::redirected, this, [this, state](const QUrl& target) {
            if (finished_ || state->aborted || !state->reply)
                return;
            if (!Feed::isRedirectAllowed(state->currentUrl, target) || state->redirects >= kMaxRedirects) {
                qCWarning(lcHighlights).noquote()
                    << "blocked redirect from" << state->currentUrl.toString() << "to" << target.toString();
                state->aborted = true;
                state->reply->abort();
                return;
            }
            ++state->redirects;
            state->currentUrl = target;
            emit state->reply->redirectAllowed();
        });

        connect(reply, &QNetworkReply::metaDataChanged, this, [this, state, maxBytes]() {
            if (finished_ || state->aborted || !state->reply)
                return;
            const QVariant lenVar = state->reply->header(QNetworkRequest::ContentLengthHeader);
            if (lenVar.isValid() && lenVar.toLongLong() > maxBytes) {
                qCWarning(lcHighlights).noquote()
                    << state->currentUrl.toString() << "exceeds size limit:" << lenVar.toLongLong();
                state->aborted = true;
                state->reply->abort();
            }
        });

        connect(reply, &QNetworkReply::readyRead, this, [this, state, maxBytes]() {
            if (finished_ || state->aborted || !state->reply)
                return;
            const qint64 available = state->reply->bytesAvailable();
            if (available <= 0)
                return;
            if (state->buffer.size() + available > maxBytes) {
                qCWarning(lcHighlights).noquote()
                    << state->currentUrl.toString() << "exceeded size limit while reading";
                state->aborted = true;
                state->reply->abort();
                return;
            }
            state->buffer.append(state->reply->read(maxBytes - state->buffer.size() + 1));
            if (state->buffer.size() > maxBytes) {
                state->aborted = true;
                state->reply->abort();
            }
        });

        connect(reply, &QNetworkReply::finished, this, [this, state, maxBytes, onDone = std::move(onDone)]() mutable {
            QNetworkReply* r = state->reply;
            replies_.removeAll(r);
            if (r != nullptr) {
                r->disconnect(this);
                r->deleteLater();
            }
            if (finished_)
                return;
            if (state->aborted || r == nullptr) {
                onDone(false, { });
                return;
            }
            const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (r->error() != QNetworkReply::NoError || status < 200 || status >= 300) {
                qCWarning(lcHighlights).noquote()
                    << state->currentUrl.toString() << "failed:" << status << r->errorString();
                onDone(false, { });
                return;
            }
            if (r->bytesAvailable() > 0) {
                if (state->buffer.size() + r->bytesAvailable() > maxBytes) {
                    onDone(false, { });
                    return;
                }
                state->buffer.append(r->readAll());
            }
            if (state->buffer.size() > maxBytes) {
                onDone(false, { });
                return;
            }
            onDone(true, std::move(state->buffer));
        });
    }

    void onIndexReply(bool ok, const QByteArray& body)
    {
        if (finished_)
            return;
        if (ok) {
            if (const std::optional<ParsedIndex> parsed = parseIndex(body, device_)) {
                if (!cacheDir_.isEmpty()) {
                    writeAtomically(cacheDir_ + QStringLiteral("/index.json"), body);
                    removeStalePictures(cacheDir_, parsed->namedArtPaths);
                }
                processIndex(*parsed, true);
                return;
            }
            qCWarning(lcHighlights) << "index from" << indexUrl_.toString() << "could not be parsed";
        }
        useCachedIndexFallback();
    }

    void useCachedIndexFallback()
    {
        if (finished_)
            return;
        if (cacheDir_.isEmpty()) {
            finishWith({ }, false);
            return;
        }
        const QByteArray cached = readCappedFile(cacheDir_ + QStringLiteral("/index.json"), Feed::kMaxIndexBytes);
        if (cached.isEmpty()) {
            finishWith({ }, false);
            return;
        }
        const std::optional<ParsedIndex> parsed = parseIndex(cached, device_);
        if (!parsed) {
            finishWith({ }, false);
            return;
        }
        processIndex(*parsed, false);
    }

    void processIndex(const ParsedIndex& parsed, bool fresh)
    {
        indexRead_ = true;
        if (cacheDir_.isEmpty() || QFileInfo(cacheDir_).isFile() || !QDir().mkpath(cacheDir_)) {
            finishWith({ }, false);
            return;
        }

        for (const ParsedRelease& release : parsed.releases) {
            if (wanted_ && !wanted_(release.version))
                continue;
            for (const ParsedSlide& ps : release.slides) {
                if (candidates_.size() >= Feed::kMaxSlides)
                    break;
                Candidate c;
                c.slide = ps.slide;
                c.artRelPath = ps.artRelPath;
                c.hash8 = ps.hash8;
                c.cachePath = cacheDir_ + QLatin1Char('/') + ps.artRelPath;
                candidates_.append(std::move(c));
            }
            if (candidates_.size() >= Feed::kMaxSlides)
                break;
        }

        fresh_ = fresh;
        if (candidates_.isEmpty()) {
            finishWith({ }, fresh_);
            return;
        }

        // Check cached pictures first; group uncached downloads by relative path
        // so duplicate references don't race on the same file.
        QHash<QString, QList<int>> toFetch;
        QHash<QString, QString> pathHash;
        for (int i = 0; i < candidates_.size(); ++i) {
            Candidate& c = candidates_[i];
            if (QFileInfo::exists(c.cachePath)) {
                const QByteArray cached = readCappedFile(c.cachePath, Lottie::Animation::kMaxBytes);
                if (verifyLottieBytes(cached, c.hash8)) {
                    c.slide.artFile = c.cachePath;
                    c.state = Candidate::State::Ready;
                    continue;
                }
                QFile::remove(c.cachePath);
            }
            if (timedOut_) {
                // Timeout already hit while waiting for index.
                continue;
            }
            toFetch[c.artRelPath].append(i);
            pathHash.insert(c.artRelPath, c.hash8);
        }

        if (timedOut_ || toFetch.isEmpty()) {
            emitLeadingComplete();
            return;
        }

        for (auto it = toFetch.cbegin(); it != toFetch.cend(); ++it) {
            const QString relPath = it.key();
            const QString hash8 = pathHash.value(relPath);
            const QList<int> indices = it.value();
            const QUrl picUrl = indexUrl_.resolved(QUrl(relPath));
            startGet(
                picUrl, Lottie::Animation::kMaxBytes, [this, relPath, hash8, indices](bool ok, const QByteArray& body) {
                    onPictureReply(ok, body, relPath, hash8, indices);
                });
        }
    }

    void onPictureReply(
        bool ok, const QByteArray& body, const QString& relPath, const QString& hash8, const QList<int>& indices)
    {
        if (finished_)
            return;
        bool valid = ok && verifyLottieBytes(body, hash8);
        const QString cachePath = cacheDir_ + QLatin1Char('/') + relPath;
        if (valid && !writeAtomically(cachePath, body))
            valid = false;
        for (int idx : indices) {
            Candidate& c = candidates_[idx];
            if (valid) {
                c.slide.artFile = cachePath;
                c.state = Candidate::State::Ready;
            } else {
                c.state = Candidate::State::Dropped;
            }
        }
        const bool allDone = std::none_of(candidates_.cbegin(), candidates_.cend(),
            [](const Candidate& c) { return c.state == Candidate::State::Pending; });
        if (allDone)
            emitLeadingComplete();
    }

    void onTimeout()
    {
        if (finished_)
            return;
        timedOut_ = true;
        abortAllReplies();
        if (!indexRead_) {
            // Index didn't arrive in time: fall back to cached index + cached pictures.
            useCachedIndexFallback();
            return;
        }
        emitLeadingComplete();
    }

    void emitLeadingComplete()
    {
        QList<Slide> result;
        for (const Candidate& c : std::as_const(candidates_)) {
            if (c.state == Candidate::State::Pending)
                break;
            if (c.state == Candidate::State::Ready)
                result.append(c.slide);
        }
        const bool complete = fresh_ && result.size() == candidates_.size();
        finishWith(std::move(result), complete);
    }

    void finishWith(QList<Slide> slides, bool complete)
    {
        if (finished_)
            return;
        finished_ = true;
        timeoutTimer_.stop();
        abortAllReplies();
        emit finished(std::move(slides), complete);
    }

    void abortAllReplies()
    {
        const QList<QPointer<QNetworkReply>> active = std::exchange(replies_, { });
        for (const QPointer<QNetworkReply>& reply : active) {
            if (!reply)
                continue;
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
        }
    }

    QNetworkAccessManager& network_;
    Intro::Device device_;
    QString cacheDir_;
    QUrl indexUrl_;
    QString userAgent_;
    std::function<bool(const Update::Version&)> wanted_;
    QTimer timeoutTimer_;
    QList<QPointer<QNetworkReply>> replies_;
    QList<Candidate> candidates_;
    bool indexRead_ = false;
    bool fresh_ = false; // from the network, not the cache
    bool timedOut_ = false;
    bool finished_ = false;
};

} // namespace

QString Slide::title(const QString& language) const
{
    if (const auto it = texts.constFind(language); it != texts.constEnd() && !it->title.isEmpty())
        return it->title;
    return texts.value(QStringLiteral("en")).title;
}

QString Slide::text(const QString& language) const
{
    const auto pick = [this](const SlideText& st) {
        return device == Intro::Device::Phone && !st.textPhone.isEmpty() ? st.textPhone : st.text;
    };
    if (const auto it = texts.constFind(language); it != texts.constEnd() && !it->text.isEmpty())
        return pick(*it);
    return pick(texts.value(QStringLiteral("en")));
}

QVariantList toVariantList(const QList<Slide>& slides, const QString& language)
{
    QVariantList out;
    out.reserve(slides.size());
    for (const Slide& slide : slides) {
        out.append(QVariantMap {
            { QStringLiteral("id"), slide.id },
            { QStringLiteral("seed"), slide.seed },
            { QStringLiteral("title"), slide.title(language) },
            { QStringLiteral("text"), slide.text(language) },
            { QStringLiteral("art"), slide.artFile },
        });
    }
    return out;
}

QString resolveSlideLanguage(const I18n::Translator* translator)
{
    if (translator != nullptr && !translator->language().isEmpty())
        return translator->language();
    return I18n::resolveLanguage(QString(), { QLocale().bcp47Name() });
}

Feed::Feed(QNetworkAccessManager& network, Intro::Device device, QString cacheDir, QObject* parent)
    : QObject(parent)
    , network_(network)
    , device_(device)
    , cacheDir_(std::move(cacheDir))
    , url_(defaultUrl())
{
}

QUrl Feed::defaultUrl() { return QUrl(QStringLiteral("https://cloudmus.app/highlights/v1/index.json")); }

QString Feed::defaultCacheDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/cloudmus/highlights");
}

bool Feed::isRedirectAllowed(const QUrl& from, const QUrl& to)
{
    if (!to.isValid() || to.isEmpty())
        return false;
    const QString fromScheme = from.scheme().toLower();
    const QString toScheme = to.scheme().toLower();
    if (toScheme != QLatin1String("http") && toScheme != QLatin1String("https"))
        return false;
    if (fromScheme == QLatin1String("https") && toScheme == QLatin1String("http"))
        return false;
    return from.host().compare(to.host(), Qt::CaseInsensitive) == 0;
}

void Feed::setUrl(QUrl url) { url_ = std::move(url); }

void Feed::setVersion(QString version) { version_ = std::move(version); }

Request* Feed::fetch(std::function<bool(const Update::Version&)> wanted, int timeoutMs, QObject* parent)
{
    const QString version = version_.isEmpty() ? QCoreApplication::applicationVersion() : version_;
    return new FetchRequest(
        network_, device_, cacheDir_, url_, Update::userAgent(version), std::move(wanted), timeoutMs, parent);
}

} // namespace Highlights
