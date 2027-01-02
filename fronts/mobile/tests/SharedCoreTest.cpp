#include <QAbstractItemModel>
#include <QColor>
#include <QDir>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaProperty>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QHostAddress>
#include <QNetworkProxy>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QDateTime>
#include <QSettings>
#include <QStandardItemModel>
#include <QPointingDevice>
#include <QSignalSpy>
#include <QStyleHints>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTcpSocket>
#include <QThread>
#include <QScopeGuard>
#include <QTest>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>

#include <QClipboard>
#include <QCryptographicHash>

#include "AmbientClock.h"
#include "Snow.h"
#include "AuraImageProvider.h"
#include "Backend.h"
#include "CoverImageProvider.h"
#include "EmojiImageProvider.h"
#include "FakeBackend.h"
#include "FakeUpstream.h"
#include "FolderModel.h"
#include "ImitatedMusic.h"
#include "Host.h"
#include "Localizer.h"
#include "LogoSound.h"
#include "LogModel.h"
#include "LottieSample.h"
#include "MobileCore.h"
#include "HostMedia.h"
#include "Platform.h"
#include "PowerSaver.h"
#include "PulseScreen.h"
#include "QmlErrors.h"
#include "SourcePage.h"
#include "QrImageProvider.h"
#include "QrPicture.h"
#include "QueueDrag.h"
#include "TestRunner.h"
#include "TestSupport.h"

#include <QtQml/QQmlExtensionPlugin>
Q_IMPORT_QML_PLUGIN(Cloudmus_MobilePlugin)

namespace {

void writeLog(const QString& path, const QByteArray& text)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::Append));
    file.write(text);
}

Playlist fakePlaylist()
{
    Playlist playlist;
    playlist.id = QStringLiteral("p1");
    playlist.title = QStringLiteral("Playlist One");
    playlist.kind = QStringLiteral("playlist");
    return playlist;
}

// Starts p1 of the fake source once it's up.
void playFake(App::MobileCore& core)
{
    QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(QStringLiteral("fake")) != nullptr
            && core.core().sourceManager().client(QStringLiteral("fake"))->available(),
        10000);
    Tests::await(core.activePlaylist().activateAndPlay(QStringLiteral("fake"), fakePlaylist()));
}

int roleOf(const QAbstractItemModel& model, const QByteArray& name) { return model.roleNames().key(name, -1); }

// By what's shown inside what: a Repeater's items aren't its page's QObject
// children, which findChild() goes by.
QQuickItem* findItem(QQuickItem* root, const QString& name)
{
    if (root->objectName() == name)
        return root;
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, name))
            return found;
    }
    return nullptr;
}

// The start screen gone from over the pages (StartSplash.qml): they're
// drawn, at their own size, once the core is up and it has faded.
AuthMethod codeMethod(const QString& code, std::optional<int> expiresInSec = std::nullopt)
{
    AuthMethod method;
    method.kind = QStringLiteral("code");
    method.url = QStringLiteral("https://ya.ru/device");
    method.code = code;
    method.expiresInSec = expiresInSec;
    return method;
}

// A file with `size` bytes in it, its folders made.
void touch(const QString& path, int size = 1)
{
    QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(QByteArray(size, 'x'));
}

// The platform's volumes and its permission question, as the picker has them
// (Ui::Platform has no USB drives off Android).
const char* const kPickerWindow = R"(
    import QtQuick
    import QtQuick.Controls.Basic
    import Cloudmus.Mobile
    ApplicationWindow {
        width: 420; height: 860; visible: true
        property alias picker: picker
        property alias platform: stub
        property var picks: []
        QtObject {
            id: stub
            property var storageVolumes: []
            property int permissionRequests: 0
            function requestMusicPermission() { permissionRequests++ }
        }
        PathPicker {
            id: picker
            objectName: "picker"
            platform: stub
            onPicked: (path) => picks = picks.concat([path])
        }
    }
)";

QVariantMap volume(const QString& title, const QString& path, bool removable, bool readable = true)
{
    return { { "title", title }, { "path", path }, { "removable", removable }, { "readable", readable } };
}

// What's in sight in the picker, by object name.
QQuickItem* inPicker(QQuickWindow* window, const QString& name) { return findItem(window->contentItem(), name); }

// The picker's path, as its chips have it.
QStringList pickerPath(QQuickWindow* window)
{
    QStringList titles;
    while (auto* chip = inPicker(window, QStringLiteral("crumb_%1").arg(titles.size())))
        titles.append(chip->property("text").toString());
    return titles;
}

void clickCenter(QQuickWindow* window, QQuickItem* item)
{
    QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
        item->mapToScene(item->boundingRect().center()).toPoint());
}

// The Android one: a drive that can't be read, as the core has it.
class FakeHostMedia : public Rpc::HostMedia {
public:
    QString libraryPath() const override { return { }; }
    qint64 revision() const override { return 0; }
    void want(const QString&, bool) override { }
    std::optional<Rpc::BlockedVolume> blockedVolume() const override { return blocked; }
    void setBlocked(std::optional<Rpc::BlockedVolume> volume)
    {
        blocked = volume;
        emit blockedVolumeChanged();
    }
    std::optional<Rpc::BlockedVolume> blocked;
};

bool startScreenGone(QQuickWindow* window)
{
    auto* splash = window->findChild<QQuickItem*>(QStringLiteral("startSplash"));
    return splash && QTest::qWaitFor([&] { return !splash->isVisible(); }, 10000);
}

// The release views on stand-ins for what the core hands them (the Update
// page's `updateScreen`, What's New's `highlightsScreen`), the page being
// PAGE: what each does is the stand-in's counters.
const char* const kReleaseWindow = R"(
    import QtQuick
    import QtQuick.Controls.Basic
    import Cloudmus.Mobile
    ApplicationWindow {
        id: root
        width: 360; height: 640; visible: true
        color: Theme.windowBackground
        // The words are set in the app's own font, wider than the fallback.
        FontLoader { source: "qrc:/fonts/Manrope-Regular.ttf" }
        FontLoader { source: "qrc:/fonts/Manrope-Medium.ttf" }
        FontLoader { source: "qrc:/fonts/Manrope-SemiBold.ttf" }
        FontLoader { source: "qrc:/fonts/Manrope-Bold.ttf" }
        property alias update: update
        property alias highlights: highlights
        property alias page: page
        property int closes: 0
        QtObject {
            id: update
            property int step: 1
            property int via: 0
            property string version: "0.9.0"
            property string currentVersionText: "0.8.2 of 12 September 2026"
            property string notes: ""
            property var slides: []
            property string unavailableReason: ""
            property double progress: -1
            property string progressText: ""
            property string downloadedFile: ""
            property string error: ""
            property string releasePage: ""
            property int seen: 0
            property int skipped: 0
            property int installed: 0
            function slidesSeen() { seen++ }
            function skip() { skipped++ }
            function install() { installed++ }
            function close() { }
        }
        QtObject {
            id: highlights
            property bool open: true
            property bool loading: false
            property string version: "0.9.0"
            property string notes: ""
            property string error: ""
            property var slides: []
            property int seen: 0
            property int closed: 0
            function slidesSeen() { seen++ }
            function close() { closed++; open = false }
        }
        QtObject {
            id: stubBackend
            property var updateScreen: update
            property var highlightsScreen: highlights
            property var nowPlaying: null
        }
        QtObject {
            id: stubPlatform
            function canInstallPackages() { return false }
        }
        PAGE {
            id: page
            anchors.fill: parent
            backend: stubBackend
            platform: stubPlatform
            onCloseRequested: root.closes++
        }
    }
)";

// The version the app takes itself for. Not the build's own: built from a
// release's tag, it opens What's New from the real site over what is tested.
constexpr char kVersion[] = "999.0.0-1-g0000000";

// The longest title and the longest text of each language of the slides of
// 0.9.0 (highlights/0.9.0/texts.json), the phone's text where there's one.
struct LongestTexts {
    const char* language;
    const char* title;
    const char* text;
};
const LongestTexts kLongestTexts[] = {
    { "en", "Not in the mood? Out of the queue",
        "Connect phones to the remote and set them around the room: front, center, rear, subwoofer. Each plays its own channel, as in a 5.1 system, and a microphone evens them out." },
    { "be", "Аб'ёмны гук з вашых тэлефонаў",
        "Падключыце тэлефоны да пульта і расстаўце іх па пакоі: спераду, у цэнтры, ззаду, сабвуфер. Кожны грае свой канал, як у сістэме 5.1, а мікрафон іх падладзіць." },
    { "de", "Ihre Warteschlange, Ihre Reihenfolge",
        "Verbinden Sie Handys mit der Fernbedienung und verteilen Sie sie im Raum: vorn, Mitte, hinten, Subwoofer. Jedes spielt seinen eigenen Kanal wie in einem 5.1-System, das Mikrofon gleicht sie ab." },
    { "es", "Sonido envolvente con tus móviles",
        "Conecta móviles al mando y repártelos por la sala: delante, centro, detrás, subwoofer. Cada uno reproduce su canal, como en un sistema 5.1, y el micrófono los iguala." },
    { "fr", "Une télécommande sur tout téléphone",
        "Connectez des téléphones à la télécommande et placez-les dans la pièce : avant, centre, arrière, caisson. Chacun joue son canal, comme un système 5.1, et le micro les accorde." },
    { "it", "Non è il momento? Fuori dalla coda",
        "Collega i telefoni al telecomando e disponili nella stanza: davanti, centro, dietro, subwoofer. Ognuno riproduce il suo canale, come in un sistema 5.1, e il microfono li allinea." },
    { "pt", "Som surround com os seus telemóveis",
        "Ligue telemóveis ao comando e distribua-os pela sala: frente, centro, trás, subwoofer. Cada um toca o seu canal, como num sistema 5.1, e o microfone acerta-os." },
    { "ru", "Не под настроение? Вон из очереди",
        "Подключите телефоны к пульту и расставьте по комнате: спереди, в центре, сзади, сабвуфер. Каждый играет свой канал, как в системе 5.1, а микрофон их подстроит." },
};

// Slides as the view models give them; their pictures the one file.
QVariantList releaseSlides(const QString& art, int count, const QString& title = QStringLiteral("Slide"),
    const QString& text = QStringLiteral("What it does, in a sentence or two."))
{
    QVariantList slides;
    for (int i = 0; i < count; ++i)
        slides.append(QVariantMap { { QStringLiteral("id"), QStringLiteral("slide-%1").arg(i) },
            { QStringLiteral("seed"), QStringLiteral("CloudMus · %1").arg(i) },
            { QStringLiteral("title"), count > 1 ? QStringLiteral("%1 %2").arg(title).arg(i + 1) : title },
            { QStringLiteral("text"), text }, { QStringLiteral("art"), art } });
    return slides;
}

// The orange of the sample animation's square, counted in a part of a picture.
int orangePixels(const QImage& image, const QRect& part)
{
    int count = 0;
    for (int y = part.top(); y < part.bottom(); ++y) {
        for (int x = part.left(); x < part.right(); ++x) {
            const QColor color = image.pixelColor(x, y);
            count += color.red() > 200 && color.green() > 70 && color.green() < 140 && color.blue() < 100;
        }
    }
    return count;
}

// What the header of an album, a playlist, a folder or an artist does with its
// filter (CatalogHeader.qml): hidden as the page opens, shown with focus by the
// search button, typing filters, the button again empties and hides it, and
// Back shuts it before the page.
void checkHeaderFilter(QQuickWindow* window, QQuickItem* stack, QQuickItem* page, const QString& filterName,
    const QString& nothingFoundName)
{
    auto* filter = findItem(page, filterName);
    auto* search = findItem(page, QStringLiteral("headerSearch"));
    auto* nothing = findItem(page, nothingFoundName);
    QVERIFY(filter && search && nothing);
    const int depth = stack->property("depth").toInt();

    // As the page opens nothing is typed into: no field, no focus, no keyboard.
    QVERIFY(!filter->isVisible());
    QVERIFY(!filter->hasActiveFocus());
    QVERIFY(!window->activeFocusItem() || window->activeFocusItem() == window->contentItem()
            || !window->activeFocusItem()->inherits("QQuickTextInput"));
    QVERIFY(!QGuiApplication::inputMethod()->isVisible());
    QCOMPARE(search->property("iconName").toString(), QStringLiteral("search"));

    // The button brings it, focused, and turns into the one that closes it.
    QMetaObject::invokeMethod(search, "clicked");
    QTRY_VERIFY(filter->isVisible());
    QTRY_VERIFY(filter->hasActiveFocus());
    QCOMPARE(search->property("iconName").toString(), QStringLiteral("close"));

    // What's typed filters.
    filter->setProperty("text", QStringLiteral("no such thing, nowhere"));
    QTRY_VERIFY(nothing->isVisible());
    // Closing empties it, and hides it, and the filter lets go.
    QMetaObject::invokeMethod(search, "clicked");
    QTRY_VERIFY(!filter->isVisible());
    QCOMPARE(filter->property("text").toString(), QString());
    QVERIFY(!filter->hasActiveFocus());
    QTRY_VERIFY(!nothing->isVisible());
    QCOMPARE(search->property("iconName").toString(), QStringLiteral("search"));

    // Text that arrives otherwise shows the field, and Back closes it before
    // the page: the filter is emptied, and the page stays.
    filter->setProperty("text", QStringLiteral("no such thing, nowhere"));
    QTRY_VERIFY(filter->isVisible());
    QTRY_VERIFY(nothing->isVisible());
    QMetaObject::invokeMethod(stack, "goBack");
    QTRY_VERIFY(!filter->isVisible());
    QCOMPARE(filter->property("text").toString(), QString());
    QTRY_VERIFY(!nothing->isVisible());
    QCOMPARE(stack->property("depth").toInt(), depth);
    // (With none open, Back is the page's.)
}

void forEachItem(QQuickItem* root, const std::function<void(QQuickItem*)>& visit)
{
    visit(root);
    for (QQuickItem* child : root->childItems())
        forEachItem(child, visit);
}

// The main screen over replicas, as on Android, with a queue of the fake
// playlist's two tracks and `extra` more (a1, a2…) after them.
struct QueueScreen {
    QTemporaryDir dir;
    App::MobileCore core { App::MobileCore::Paths { dir.filePath("core.ini") } };
    Remote::Host host { core, dir.filePath("core.sock") };
    Ui::Backend backend { dir.filePath("core.sock") };
    Ui::Platform platform { dir.path() };
    QQmlApplicationEngine engine;
    QQuickWindow* window = nullptr;
    QQuickItem* list = nullptr;
    std::unique_ptr<QPointingDevice> finger { QTest::createTouchDevice() };

    void open(int extra, QSize size = QSize(420, 860))
    {
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        playFake(core);
        for (int i = 1; i <= extra; ++i) {
            Track track;
            track.id = QStringLiteral("a%1").arg(i);
            track.title = QStringLiteral("Added %1").arg(i);
            track.durationMs = 180000;
            core.core().activePlaylist().addToQueue(QStringLiteral("fake"), track);
        }
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(size);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        list = findItem(window->contentItem(), QStringLiteral("mainList"));
        QVERIFY(list);
        QTRY_COMPARE(list->property("count").toInt(), extra + 2);
        QTRY_VERIFY(row(1) && row(1)->property("editable").toBool());
    }

    // The queue's tracks, in the order they play.
    QStringList ids()
    {
        QStringList ids;
        for (const auto& entry : core.core().activePlaylist().entries())
            ids.append(entry.track.id);
        return ids;
    }
    quint64 uid(int at) { return core.core().activePlaylist().entries().at(at).uid; }

    QQuickItem* row(int at) const
    {
        QQuickItem* item = nullptr;
        QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, at));
        return item;
    }
    // The middle of the row's grip, in the window.
    QPoint grip(int at) const { return row(at)->mapToScene(QPointF(row(at)->width() - 20, row(at)->height() / 2)).toPoint(); }

    void press(QPoint at) { QTest::touchEvent(window, finger.get()).press(0, at, window); }
    void move(QPoint from, QPoint to)
    {
        for (int i = 1; i <= 10; ++i) {
            QTest::qWait(16);
            QTest::touchEvent(window, finger.get()).move(0, from + (to - from) * i / 10, window);
        }
        QTest::qWait(32);
    }
    void release(QPoint at) { QTest::touchEvent(window, finger.get()).release(0, at, window); }
    void drag(QPoint from, QPoint to)
    {
        press(from);
        move(from, to);
        release(to);
    }
    // Dragged by its grip, by so many rows, once the last drag is over: the
    // replica's rows come late.
    void dragRow(int at, int rows)
    {
        QTRY_VERIFY(!busy());
        const QPoint from = grip(at);
        drag(from, from + QPoint(0, rows * int(row(at)->height())));
    }
    bool dragging() const
    {
        return findItem(window->contentItem(), QStringLiteral("queueReorder"))->property("dragging").toBool();
    }
    bool busy() const { return findItem(window->contentItem(), QStringLiteral("queueReorder"))->property("busy").toBool(); }
    QQuickItem* button() const { return findItem(window->contentItem(), QStringLiteral("currentTrackButton")); }
    void shot(const char* name) const
    {
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (shots.isEmpty())
            return;
        QDir().mkpath(shots);
        QTest::qWait(400);
        window->grabWindow().save(shots + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
    }
};

} // namespace

// The QR provider, counting what it draws and noting where.
class CountingQrProvider : public Ui::QrImageProvider {
public:
    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override
    {
        ++draws;
        if (QThread::currentThread() == QCoreApplication::instance()->thread())
            ++drawsOnUiThread;
        return Ui::QrImageProvider::requestImage(id, size, requestedSize);
    }
    static inline std::atomic_int draws = 0;
    static inline std::atomic_int drawsOnUiThread = 0;
};

// A slot for a signal of a replica, which has no member function to point at.
class Receiver : public QObject {
    Q_OBJECT
public slots:
    void run() { emit ran(); }
signals:
    void ran();
};

// App::Core behind the views, over the fake backend of the desktop's tests.
class SharedCoreTest : public QObject {
    Q_OBJECT

    QTemporaryDir settingsDir_;

private slots:
    // The picture itself is the core's (QrPictureTest); here, what QrCode.qml
    // asks the provider for.
    void qrProviderDrawsThePercentEncodedText()
    {
        Ui::QrImageProvider provider;
        QSize size;
        const QImage image = provider.requestImage(
            QString::fromLatin1(QUrl::toPercentEncoding(QStringLiteral("https://ya.ru/device"))), &size, QSize(240, 240));
        QCOMPARE(size, QSize(240, 240));
        QCOMPARE(image, Qr::picture(QStringLiteral("https://ya.ru/device"), 240));
    }

    void emojiProviderDrawsThePercentEncodedEmoji()
    {
        Ui::EmojiImageProvider provider;
        QSize size;
        const QImage image = provider.requestImage(
            QString::fromLatin1(QUrl::toPercentEncoding(QStringLiteral("🦊"))), &size, QSize(48, 48));
        QCOMPARE(size, QSize(48, 48));
        QVERIFY(!image.isNull());
        QCOMPARE(image.size(), QSize(48, 48));
    }

    // A panel opens and folds over a moment, taking its layout's spacing with it.
    void panelsComeAndGoSmoothly()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Layouts
            import Cloudmus.Mobile
            Window {
                width: 300
                height: 600
                visible: true
                property alias column: column
                property alias panel: panel
                property alias row: row
                property real extra: 0
                ColumnLayout {
                    id: column
                    width: parent.width
                    spacing: 16
                    Panel {
                        id: panel
                        shown: false
                        Item { implicitHeight: 100 + extra }
                    }
                    Item { implicitHeight: 10 }
                    SettingsRow { id: row; text: "Row" }
                }
            }
        )",
            { });
        const std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(object.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* column = object->property("column").value<QQuickItem*>();
        auto* panel = object->property("panel").value<QQuickItem*>();
        auto* row = object->property("row").value<QQuickItem*>();
        QTest::qWait(300);
        QVERIFY(!panel->isVisible());
        const qreal without = column->implicitHeight();

        // Coming in: part of the way first, then all of it.
        panel->setProperty("shown", true);
        const qreal full = panel->property("padding").toReal() * 2 + 100;
        QTRY_VERIFY(panel->height() > 0 && panel->height() < full);
        // To the very end: the layout's rounded height gets there sooner.
        QTRY_COMPARE(panel->implicitHeight(), full);
        QTRY_COMPARE(column->implicitHeight(), without + full + 16);

        // Growing.
        object->setProperty("extra", 80);
        QTRY_VERIFY(panel->height() > full && panel->height() < full + 80);
        QTRY_COMPARE(panel->height(), full + 80);

        // Going, as a row does.
        const qreal rowHeight = row->height();
        row->setProperty("shown", false);
        QTRY_VERIFY(row->height() > 0 && row->height() < rowHeight);
        QTRY_VERIFY(!row->isVisible());
        panel->setProperty("shown", false);
        QTRY_VERIFY(!panel->isVisible());
        QTRY_COMPARE(column->implicitHeight(), 10.0);
    }

    void initTestCase()
    {
        QVERIFY(settingsDir_.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settingsDir_.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir_.path());
        // The first launch's slides would be over every page; their own test
        // starts without this.
        QSettings().setValue(QStringLiteral("ui/onboardingSeen"), true);
        Tests::installFakeBackendManifest();
    }

    // What plays reaches the views in another process: the rows, the current
    // one, and the track's own properties, each after every change.
    void replicasFollowTheCore()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        QVERIFY(host.listening());
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        playFake(core);

        QObject* nowPlaying = backend.nowPlaying();
        QObject* playlist = backend.playlist();
        QAbstractItemModel* tracks = backend.tracks();
        QTRY_COMPARE(playlist->property("title").toString(), QStringLiteral("Playlist One"));
        QTRY_COMPARE(tracks->rowCount(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(core.core().playback().hasCurrentTrack(), 10000);
        QTRY_COMPARE(nowPlaying->property("title").toString(), core.nowPlaying().title());
        QVERIFY(!nowPlaying->property("title").toString().isEmpty());
        const QString first = nowPlaying->property("title").toString();
        QTRY_COMPARE(tracks->data(tracks->index(0, 0), roleOf(*tracks, "isCurrent")).toBool(), true);

        // A slot called on the replica runs in the core.
        QMetaObject::invokeMethod(playlist, "playRow", Q_ARG(int, 1));
        QTRY_COMPARE(core.core().playback().currentIndex(), 1);
        QTRY_VERIFY(nowPlaying->property("title").toString() != first);
        QTRY_COMPARE(nowPlaying->property("title").toString(), core.nowPlaying().title());
        QTRY_COMPARE(tracks->data(tracks->index(1, 0), roleOf(*tracks, "isCurrent")).toBool(), true);
        QTRY_COMPARE(tracks->data(tracks->index(0, 0), roleOf(*tracks, "isCurrent")).toBool(), false);

        QMetaObject::invokeMethod(backend.settings(), "setAutoplay", Q_ARG(bool, false));
        QTRY_COMPARE(core.settings().autoplay(), false);

        QMetaObject::invokeMethod(nowPlaying, "setVolume", Q_ARG(int, 40));
        QTRY_COMPARE(core.nowPlaying().volume(), 40);
        QTRY_COMPARE(nowPlaying->property("volume").toInt(), 40);
    }

    // A hidden view (its event loop may be stopped) isn't sent each track that
    // plays meanwhile: on return it's the same objects, showing the current one.
    void aHiddenViewComesBackToTheCurrentTrack()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        playFake(core);
        QTRY_COMPARE_WITH_TIMEOUT(core.core().playback().currentIndex(), 0, 10000);
        QObject* nowPlaying = backend.nowPlaying();
        QAbstractItemModel* tracks = backend.tracks();
        QTRY_COMPARE(nowPlaying->property("title").toString(), QStringLiteral("Track t1"));
        QTRY_COMPARE(tracks->rowCount(), 2);

        QSignalSpy readiness(&backend, &Ui::Backend::readyChanged);
        QSignalSpy resets(tracks, &QAbstractItemModel::modelReset);
        QStringList shown;
        bool animated = false;
        Receiver title;
        QVERIFY(QObject::connect(nowPlaying, SIGNAL(titleChanged()), &title, SLOT(run())));
        connect(&title, &Receiver::ran, this, [&] {
            shown.append(nowPlaying->property("title").toString());
            animated = animated || !backend.catchingUp();
        });
        // An inactive window is still seen.
        backend.setApplicationState(Qt::ApplicationInactive);
        QVERIFY(!backend.catchingUp());

        for (int cycle = 0; cycle < 3; ++cycle) {
            const int before = core.core().playback().currentIndex();
            backend.setApplicationState(Qt::ApplicationSuspended);
            QVERIFY(backend.catchingUp());
            QTest::qWait(100);
            shown.clear();
            for (int row : { 1 - before, before, 1 - before }) {
                core.activePlaylist().playRow(row);
                QTRY_COMPARE(core.core().playback().currentIndex(), row);
                QTest::qWait(30);
            }
            QVERIFY2(shown.isEmpty(), qPrintable(shown.join(", ")));
            const QString latest = core.nowPlaying().title();

            backend.setApplicationState(Qt::ApplicationActive);
            QTRY_VERIFY_WITH_TIMEOUT(!backend.catchingUp(), 5000);
            QCOMPARE(nowPlaying->property("title").toString(), latest);
            QCOMPARE(shown, QStringList { latest });
            QVERIFY(!animated);
            QCOMPARE(backend.nowPlaying(), nowPlaying);
            QCOMPARE(backend.tracks(), tracks);
        }
        QCOMPARE(readiness.count(), 0);
        QCOMPARE(resets.count(), 0);

        // Gone and back before anything was heard of it.
        for (int i = 0; i < 5; ++i) {
            backend.setApplicationState(Qt::ApplicationHidden);
            backend.setApplicationState(Qt::ApplicationActive);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!backend.catchingUp(), 5000);
        QCOMPARE(readiness.count(), 0);
        // Live again, both ways.
        const int other = 1 - core.core().playback().currentIndex();
        QMetaObject::invokeMethod(backend.playlist(), "playRow", Q_ARG(int, other));
        QTRY_COMPARE(core.core().playback().currentIndex(), other);
        QTRY_COMPARE(nowPlaying->property("title").toString(), core.nowPlaying().title());
    }

    // A view that was killed while hidden leaves NowPlaying held back: the next
    // one gets it all the same. And a core that dies is still noticed.
    void aNewViewOfAHeldBackCoreGetsEverything()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        auto host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
        {
            Ui::Backend first(dir.filePath("core.sock"));
            QTRY_VERIFY_WITH_TIMEOUT(first.ready(), 5000);
            first.setViewVisible(false);
            QTest::qWait(100);
        }
        playFake(core);
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QTRY_COMPARE(backend.nowPlaying()->property("title").toString(), core.nowPlaying().title());

        backend.setViewVisible(false);
        QTest::qWait(100);
        QVERIFY(backend.ready());
        host.reset();
        QTRY_VERIFY(!backend.ready());
        host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
        // Back while still hidden, or it would be started over and over.
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QTest::qWait(300);
        QVERIFY(backend.ready());
        backend.setViewVisible(true);
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready() && !backend.catchingUp(), 10000);
        QCOMPARE(backend.nowPlaying()->property("title").toString(), core.nowPlaying().title());
    }

    // What there is to tell a hidden view waits for it, but not for long.
    void noticesWaitForTheViewForAWhile()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        ViewModel::ViewSession& session = core.viewSession();
        qint64 now = 1000;
        session.setClock([&] { return now; });
        auto& messages = core.core().messages();
        QStringList told;
        connect(&session, &ViewModel::ViewSession::message, this,
            [&](int, const QString& text, const QString&) { told.append(text); });
        const auto ours = [&] {
            QStringList result = told.filter(QStringLiteral("note"));
            told.clear();
            return result;
        };

        session.show(1);
        told.clear();
        messages.info(QStringLiteral("note seen"));
        QCOMPARE(ours(), QStringList { "note seen" });

        session.hide();
        messages.info(QStringLiteral("note old"));
        now += ViewModel::ViewSession::noticeLifetimeMs + 1;
        messages.info(QStringLiteral("note twice"));
        messages.error(QStringLiteral("note new"));
        messages.info(QStringLiteral("note twice"));
        QCOMPARE(ours(), QStringList());
        session.show(2);
        QCOMPARE(ours(), (QStringList { "note new", "note twice" }));
        session.show(3);
        QCOMPARE(ours(), QStringList());

        session.hide();
        for (int i = 0; i < ViewModel::ViewSession::maxNotices + 2; ++i)
            messages.info(QStringLiteral("note %1").arg(i));
        session.show(4);
        QCOMPARE(ours(), (QStringList { "note 2", "note 3", "note 4", "note 5" }));
    }

    void noticesReachAViewThatComesBack()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QSignalSpy messages(&backend, &Ui::Backend::message);
        const auto heard = [&](const QString& text) {
            return std::count_if(messages.cbegin(), messages.cend(),
                [&](const QList<QVariant>& message) { return message.at(1).toString() == text; });
        };
        backend.setViewVisible(false);
        QTest::qWait(100);
        core.core().messages().error(QStringLiteral("While away"));
        QTest::qWait(100);
        QCOMPARE(heard("While away"), 0);
        backend.setViewVisible(true);
        QTRY_COMPARE(heard("While away"), 1);
        core.core().messages().info(QStringLiteral("Back"));
        QTRY_COMPARE(heard("Back"), 1);
    }

    // What changes while the app catches up comes with no show, even if it's
    // applied a moment later, when the catching up is over.
    void whatChangedWhileAwayComesWithNoShow()
    {
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 300; height: 200; visible: true
                TrackTitleBlock { objectName: "title"; width: 300; title: "First"; artist: "A" }
                CrossfadeImage {
                    objectName: "picture"
                    y: 100; width: 50; height: 50
                    pixels: Qt.size(50, 50)
                }
            }
        )",
            QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* title = window->findChild<QQuickItem*>("title");
        auto* picture = window->findChild<QQuickItem*>("picture");
        auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
        QVERIFY(title && picture && theme);
        QTRY_VERIFY(theme->property("settled").toBool());
        // Set from here: moc trips over a "//" in a raw string.
        const auto aura = [](const char* seed) { return QStringLiteral("image://aura/") + QLatin1String(seed); };
        picture->setProperty("target", aura("first"));
        QTRY_VERIFY(picture->property("showing").toBool());

        QSignalSpy wipes(title, SIGNAL(wipingChanged()));
        QSignalSpy fades(picture, SIGNAL(changingChanged()));
        theme->setProperty("catchingUp", true);
        title->setProperty("title", QStringLiteral("Second"));
        picture->setProperty("target", aura("second"));
        theme->setProperty("catchingUp", false);
        QTRY_COMPARE(title->property("currentTitle").toString(), QStringLiteral("Second"));
        QTRY_COMPARE(picture->property("shownSource").toString(), aura("second"));
        QCOMPARE(wipes.count(), 0);
        QCOMPARE(fades.count(), 0);

        // The next change has its show again.
        title->setProperty("title", QStringLiteral("Third"));
        picture->setProperty("target", aura("third"));
        QTRY_VERIFY(wipes.count() > 0);
        QTRY_VERIFY(fades.count() > 0);
    }

    // The Library through a replica: sources, tiles, the star, and a tile
    // that starts playing, which says so; the active one isn't started over.
    void libraryThroughAReplica()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        QObject* library = backend.library();
        QAbstractItemModel* sources = backend.sources();
        QAbstractItemModel* favorites = backend.favorites();
        QAbstractItemModel* others = backend.otherPlaylists();
        QTRY_COMPARE_WITH_TIMEOUT(sources->rowCount(), 1, 10000);
        QTRY_COMPARE(sources->data(sources->index(0, 0), roleOf(*sources, "name")).toString(),
            QStringLiteral("Fake Source"));
        QTRY_COMPARE(library->property("currentSourceId").toString(), QStringLiteral("fake"));
        QTRY_COMPARE_WITH_TIMEOUT(others->rowCount() + favorites->rowCount(), 2, 10000);

        const int before = core.library().favoriteRows().rowCount();
        QMetaObject::invokeMethod(library, "toggleFavorite", Q_ARG(QString, QStringLiteral("p2")));
        // In the core first, then through the replica.
        QTRY_VERIFY(core.library().favoriteRows().rowCount() != before);
        QTRY_COMPARE(favorites->rowCount(), core.library().favoriteRows().rowCount());

        Receiver activated;
        QVERIFY(QObject::connect(library, SIGNAL(activated()), &activated, SLOT(run())));
        QSignalSpy spy(&activated, &Receiver::ran);
        QMetaObject::invokeMethod(library, "playPlaylist", Q_ARG(QString, QStringLiteral("p1")));
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 10000);
        QTRY_VERIFY(core.core().playback().hasCurrentTrack());
        QTRY_COMPARE(backend.tracks()->rowCount(), 2);
        // An earlier test's saved track may be what it went on with.
        QMetaObject::invokeMethod(backend.playlist(), "playRow", Q_ARG(int, 0));
        QTRY_COMPARE(core.core().playback().currentIndex(), 0);
        const QString track = core.nowPlaying().title();

        QMetaObject::invokeMethod(backend.playlist(), "playRow", Q_ARG(int, 1));
        QTRY_COMPARE(core.core().playback().currentIndex(), 1);
        QMetaObject::invokeMethod(library, "playPlaylist", Q_ARG(QString, QStringLiteral("p1")));
        QTRY_COMPARE(spy.count(), 2);
        QCOMPARE(core.core().playback().currentIndex(), 1);
        QVERIFY(core.nowPlaying().title() != track);
    }

    void libraryRowsResetOnlyWhenTheirSourceChanges()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        auto& sources = core.core().sources();
        QTRY_COMPARE_WITH_TIMEOUT(sources.playlists(QStringLiteral("fake")).size(), 2, 10000);

        Playlist favorite = fakePlaylist();
        favorite.featured = true;
        Playlist other = favorite;
        other.id = QStringLiteral("p2");
        other.featured = false;
        const QString first = QStringLiteral("first");
        const QString second = QStringLiteral("second");
        // Identical ids and row values across sources still mean new entities.
        sources.model().setSource(first, first, { favorite, other });
        sources.model().setSource(second, second, { favorite, other });
        auto& library = core.library();
        library.selectSource(first);
        QCOMPARE(library.favoriteRows().rowCount(), 1);
        QCOMPARE(library.otherRows().rowCount(), 1);
        QSignalSpy favoriteReset(&library.favoriteRows(), &QAbstractItemModel::modelReset);
        QSignalSpy otherReset(&library.otherRows(), &QAbstractItemModel::modelReset);
        QSignalSpy sourceReset(&library.sourceRows(), &QAbstractItemModel::modelReset);
        QSignalSpy favoriteChanged(&library.favoriteRows(), &QAbstractItemModel::dataChanged);
        QSignalSpy otherChanged(&library.otherRows(), &QAbstractItemModel::dataChanged);

        library.selectSource(second);
        QCOMPARE(library.currentSourceId(), second);
        QCOMPARE(favoriteReset.count(), 1);
        QCOMPARE(otherReset.count(), 1);
        QCOMPARE(sourceReset.count(), 0);
        QCOMPARE(favoriteChanged.count(), 0);
        QCOMPARE(otherChanged.count(), 0);

        favorite.title = QStringLiteral("Updated favorite");
        other.title = QStringLiteral("Updated other");
        // As Sources::fetch does: publish its listing, then tell the screen.
        sources.model().setSource(second, second, { favorite, other });
        emit sources.sourceChanged(second);
        QCOMPARE(favoriteChanged.count(), 1);
        QCOMPARE(otherChanged.count(), 1);
        QCOMPARE(favoriteReset.count(), 1);
        QCOMPARE(otherReset.count(), 1);

        library.selectSource(second);
        emit core.core().coverArtCache().pixmapReady(QStringLiteral("unused"));
        QCOMPARE(favoriteReset.count(), 1);
        QCOMPARE(otherReset.count(), 1);
        QCOMPARE(favoriteChanged.count(), 1);
        QCOMPARE(otherChanged.count(), 1);

        library.selectSource(first);
        QCOMPARE(favoriteReset.count(), 2);
        QCOMPARE(otherReset.count(), 2);
        QCOMPARE(sourceReset.count(), 0);
    }

    void reusedPlaylistScreenResetsItsFolders()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        const QString fake = QStringLiteral("fake");
        auto& sources = core.core().sources();
        QTRY_COMPARE_WITH_TIMEOUT(sources.playlists(fake).size(), 2, 10000);
        Playlist parent = fakePlaylist();
        Playlist child = parent;
        child.id = QStringLiteral("child");
        child.parentId = parent.id;
        Playlist grandchild = child;
        grandchild.id = QStringLiteral("grandchild");
        grandchild.parentId = child.id;
        sources.model().setSource(fake, QStringLiteral("Fake Source"), { parent, child, grandchild });

        const int last = ViewModel::PlaylistScreens::kLevels - 1;
        auto& screen = core.playlistScreens().at(last);
        screen.openPlaylist(fake, parent.id);
        QCOMPARE(screen.folderRows().rowCount(), 1);
        QSignalSpy reset(&screen.folderRows(), &QAbstractItemModel::modelReset);
        QSignalSpy changed(&screen.folderRows(), &QAbstractItemModel::dataChanged);
        core.playlistScreens().openFolder(last, child.id);
        QCOMPARE(screen.open().context().playlist.id, parent.id);
        QCOMPARE(reset.count(), 0);
        screen.openPlaylist(fake, child.id);
        QCOMPARE(screen.folderRows().rowCount(), 1);
        QCOMPARE(reset.count(), 1);
        QCOMPARE(changed.count(), 0);

        grandchild.title = QStringLiteral("Updated folder");
        sources.model().setSource(fake, QStringLiteral("Fake Source"), { parent, child, grandchild });
        emit sources.sourceChanged(fake);
        QCOMPARE(reset.count(), 1);
        QCOMPARE(changed.count(), 1);
    }

    // What a car's Media Center lists: the source as a folder, even the one
    // source (its tabs are the root's folders), its playlists in it,
    // favorites first, and a tap starts one.
    void mediaBrowsersListThePlaylists()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        ViewModel::MediaTree& tree = core.mediaTree();
        QSignalSpy changed(&tree, &ViewModel::MediaTree::changed);
        QTRY_COMPARE_WITH_TIMEOUT(tree.children(QStringLiteral("source/fake")).size(), 2, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);

        core.library().selectSource(QStringLiteral("fake"));
        if (!core.core().sources().isFavorite(QStringLiteral("fake"), QStringLiteral("p2")))
            core.library().toggleFavorite(QStringLiteral("p2"));
        if (core.core().sources().isFavorite(QStringLiteral("fake"), QStringLiteral("p1")))
            core.library().toggleFavorite(QStringLiteral("p1"));
        const QList<ViewModel::MediaTree::Item> root = tree.children(QLatin1String(ViewModel::MediaTree::kRootId));
        QCOMPARE(root.size(), 1);
        QCOMPARE(root.first().id, QStringLiteral("source/fake"));
        QVERIFY(root.first().browsable);
        const QList<ViewModel::MediaTree::Item> items = tree.children(QStringLiteral("source/fake"));
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.first().id, QStringLiteral("playlist/fake/p2"));
        for (const ViewModel::MediaTree::Item& item : items) {
            QVERIFY(!item.browsable);
            QVERIFY(!item.title.isEmpty());
            QCOMPARE(tree.item(item.id), item);
        }
        QCOMPARE(tree.item(QStringLiteral("source/fake")).title, QStringLiteral("Fake Source"));
        QVERIFY(tree.item(QStringLiteral("source/nothing")).id.isEmpty());
        QVERIFY(tree.item(QStringLiteral("playlist/fake/nothing")).id.isEmpty());
        QVERIFY(tree.item(QStringLiteral("nonsense")).id.isEmpty());
        QVERIFY(tree.children(items.first().id).isEmpty());

        // A car's search: every word, whatever the case.
        QCOMPARE(tree.search(QStringLiteral("sav")).size(), 1);
        QCOMPARE(tree.search(QStringLiteral("  SAVED ")).first().id, QStringLiteral("playlist/fake/p2"));
        QCOMPARE(tree.search(QStringLiteral("fir xyz")).size(), 0); // every word, not any
        QCOMPARE(tree.search(QStringLiteral("s")).size(), 2); // "First", "Saved": favorites first
        QCOMPARE(tree.search(QStringLiteral("s")).first().id, QStringLiteral("playlist/fake/p2"));
        QVERIFY(tree.search(QStringLiteral("nothing like it")).isEmpty());
        QVERIFY(tree.search(QStringLiteral("   ")).isEmpty());

        // Asked again only when something else is listed.
        QTest::qWait(1500); // what the toggles above said is told by now
        changed.clear();
        QTest::qWait(1500);
        QCOMPARE(changed.count(), 0);
        core.library().toggleFavorite(QStringLiteral("p2"));
        QTRY_VERIFY_WITH_TIMEOUT(changed.count() > 0, 5000);

        tree.play(QStringLiteral("playlist/fake/p1"));
        QTRY_VERIFY_WITH_TIMEOUT(core.core().playback().hasCurrentTrack(), 10000);
        QCOMPARE(core.activePlaylist().context().playlist.id, QStringLiteral("p1"));

        // With a queue, search finds its tracks too, before the playlists.
        const QString title = core.nowPlaying().title();
        const QList<ViewModel::MediaTree::Item> found = tree.search(title.toUpper());
        QVERIFY(!found.isEmpty());
        QVERIFY(found.first().id.startsWith(QLatin1String(ViewModel::MediaTree::kQueuePrefix)));
        const Playback::PlaybackController& playback = core.core().playback();
        const QString playing = QStringLiteral("queue/%1/fake/%2")
                                    .arg(playback.currentIndex())
                                    .arg(playback.queue().at(playback.currentIndex()).track.id);
        const auto it = std::find_if(found.cbegin(), found.cend(), [&](const auto& item) { return item.id == playing; });
        QVERIFY(it != found.cend());
        QCOMPARE(it->title, title);
        QVERIFY(!it->browsable);
        QCOMPARE(tree.search(QStringLiteral("saved")).first().id, QStringLiteral("playlist/fake/p2"));
        // Nonsense does nothing.
        tree.play(QStringLiteral("playlist/fake/nothing"));
        tree.play(QStringLiteral("nonsense"));
        QCOMPARE(core.activePlaylist().context().playlist.id, QStringLiteral("p1"));
    }

    // A car's Media Center lists what's saved the moment the car starts, and
    // a tap on it can't be lost for the source not being up yet.
    void aPickInAMediaBrowserWaitsForItsSource()
    {
        QTemporaryDir dir;
        const App::MobileCore::Paths paths { dir.filePath("core.ini"), 500, 0 };
        {
            App::MobileCore core(paths);
            QTRY_VERIFY_WITH_TIMEOUT(!core.mediaTree().children(QStringLiteral("root")).isEmpty(), 10000);
        }
        App::MobileCore core(paths);
        QVERIFY(core.core().sourceManager().client(QStringLiteral("fake")) == nullptr);
        QVERIFY(!core.mediaTree().children(QStringLiteral("root")).isEmpty());
        core.mediaTree().play(QStringLiteral("playlist/fake/p1"));
        QVERIFY(!core.core().playback().hasCurrentTrack());
        QTRY_VERIFY_WITH_TIMEOUT(core.core().playback().hasCurrentTrack(), 10000);
        QCOMPARE(core.activePlaylist().context().playlist.id, QStringLiteral("p1"));
    }

    // The settings as a phone reaches them: over a replica, applied at once,
    // with a source's own form and its restart.
    void settingsThroughAReplica()
    {
        qputenv("CLOUDMUS_FAKE_SETTINGS", "1");
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        // The config file outlives a test.
        core.core().settings().setProxies({ });
        core.core().settings().setSourceConnection(QStringLiteral("fake"), QLatin1String(Config::Settings::kSystemConnection));
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        const QString fake = QStringLiteral("fake");
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr
                && core.core().sourceManager().client(fake)->available(),
            10000);
        qunsetenv("CLOUDMUS_FAKE_SETTINGS");

        QObject* screen = backend.settingsScreen();
        const int tracks = core.core().preload().playlistTracks() + 1;
        QMetaObject::invokeMethod(screen, "setPlaylistTracks", Q_ARG(int, tracks));
        QTRY_COMPARE(core.core().settings().preloadPlaylistTracks(), tracks);
        QTRY_COMPARE(screen->property("playlistTracks").toInt(), tracks);
        QMetaObject::invokeMethod(screen, "setTracksMaxMb", Q_ARG(int, 512));
        QTRY_COMPARE(screen->property("tracksMaxMb").toInt(), 512);
        QMetaObject::invokeMethod(screen, "setCoversDiskMaxMb", Q_ARG(int, 300));
        QTRY_COMPARE(screen->property("coversDiskMaxMb").toInt(), 300);
        QTRY_COMPARE(core.core().settings().coversDiskMaxMb(), 300);
        QMetaObject::invokeMethod(screen, "setCoversMemoryMb", Q_ARG(int, 128));
        QTRY_COMPARE(screen->property("coversMemoryMb").toInt(), 128);
        QTRY_COMPARE(core.core().coverArtCache().memoryLimit(), qint64(128) * 1024 * 1024);
        // What the covers take: the number and its share of the limit, as a
        // page has them — bound, so read when their signal comes. On a signal
        // shared by two properties one of them is read before its value has
        // arrived, and stays an update behind.
        const QString coverFiles = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
            + QStringLiteral("/cloudmus/cover-files");
        core.core().caching().clearCovers(); // here and now: over the replica it could catch the file below
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQml
            QtObject {
                required property QtObject screen
                readonly property string used: screen.coversDiskUsedText
                readonly property real share: screen.coversDiskUsedFraction
            }
        )", QUrl());
        std::unique_ptr<QObject> view(component.createWithInitialProperties(
            { { QStringLiteral("screen"), QVariant::fromValue(screen) } }));
        QVERIFY2(view, qPrintable(component.errorString()));
        QVERIFY(QDir().mkpath(coverFiles));
        QFile cover(coverFiles + QStringLiteral("/a.jpg"));
        QVERIFY(cover.open(QIODevice::WriteOnly));
        QVERIFY(cover.resize(qint64(150) * 1024 * 1024));
        cover.close();
        QMetaObject::invokeMethod(screen, "refreshCachesUsage");
        QTRY_COMPARE(view->property("share").toDouble(), 0.5);
        QTRY_COMPARE(view->property("used").toString(), QLocale().formattedDataSize(qint64(150) * 1024 * 1024));
        QMetaObject::invokeMethod(screen, "clearCovers");
        QTRY_COMPARE(view->property("share").toDouble(), 0.0);
        QTRY_COMPARE(view->property("used").toString(), QLocale().formattedDataSize(0));
        const bool analytics = core.core().settings().analyticsEnabled();
        QMetaObject::invokeMethod(screen, "setAnalytics", Q_ARG(bool, !analytics));
        QTRY_COMPARE(screen->property("analytics").toBool(), !analytics);
        QMetaObject::invokeMethod(screen, "setAnalytics", Q_ARG(bool, analytics));
        QVERIFY(!screen->property("tracksUsedText").toString().isEmpty());

        QAbstractItemModel* sources = backend.settingsSources();
        QTRY_COMPARE(sources->rowCount(), 1);
        QTRY_COMPARE(sources->data(sources->index(0, 0), roleOf(*sources, "name")).toString(), QStringLiteral("Fake Source"));

        // A proxy: saved, listed, offered to the source.
        QAbstractItemModel* proxies = backend.settingsProxies();
        QMetaObject::invokeMethod(screen, "saveProxy", Q_ARG(QString, QString()), Q_ARG(QString, QStringLiteral("Home")),
            Q_ARG(QString, QStringLiteral("socks5")), Q_ARG(QString, QStringLiteral("10.0.0.1")), Q_ARG(int, 1081),
            Q_ARG(QString, QStringLiteral("me")), Q_ARG(QString, QStringLiteral("secret")));
        QTRY_COMPARE(proxies->rowCount(), 1);
        const Config::ProxyConfig saved = core.core().settings().proxies().first();
        QCOMPARE(saved.type, Config::ProxyConfig::Type::Socks5);
        QCOMPARE(saved.port, 1081);
        QTRY_COMPARE(proxies->data(proxies->index(0, 0), roleOf(*proxies, "kind")).toString(), QStringLiteral("socks5"));

        QObject* page = backend.sourceSettings();
        QAbstractItemModel* connections = backend.sourceConnections();
        QAbstractItemModel* fields = backend.sourceFields();
        QMetaObject::invokeMethod(page, "open", Q_ARG(QString, fake));
        QTRY_COMPARE(page->property("name").toString(), QStringLiteral("Fake Source"));
        QTRY_COMPARE(connections->rowCount(), 3);
        QTRY_COMPARE(connections->data(connections->index(0, 0), roleOf(*connections, "isCurrent")).toBool(), true);
        QTRY_COMPARE_WITH_TIMEOUT(fields->rowCount(), 5, 5000);
        const auto field = [&](int row, const char* role) { return fields->data(fields->index(row, 0), roleOf(*fields, role)); };
        // The untitled group first, its heading on the first of a titled one.
        QTRY_COMPARE(field(0, "key").toString(), QStringLiteral("quality"));
        QTRY_COMPARE(field(1, "groupTitle").toString(), QStringLiteral("More"));
        QTRY_COMPARE(field(2, "groupTitle").toString(), QString());
        QTRY_COMPARE(field(0, "options").toList().size(), 2);
        QTRY_COMPARE(field(0, "options").toList().first().toMap().value(QStringLiteral("label")).toString(), QStringLiteral("High"));

        // What the source turns down says so in its row, and goes when it's taken.
        QMetaObject::invokeMethod(page, "setFieldText", Q_ARG(QString, QStringLiteral("name")), Q_ARG(QString, QStringLiteral("bad")));
        QTRY_COMPARE(field(3, "error").toString(), QStringLiteral("Not that name"));
        QMetaObject::invokeMethod(page, "setFieldText", Q_ARG(QString, QStringLiteral("name")), Q_ARG(QString, QStringLiteral(" good ")));
        QTRY_COMPARE(field(3, "error").toString(), QString());
        QTRY_COMPARE(field(3, "value").toString(), QStringLiteral("good"));
        // A secret isn't sent back or shown.
        QVERIFY(!field(4, "isSet").toBool());
        QMetaObject::invokeMethod(page, "setFieldText", Q_ARG(QString, QStringLiteral("token")), Q_ARG(QString, QStringLiteral("t")));
        QTRY_VERIFY(field(4, "isSet").toBool());
        QVERIFY(field(4, "value").toString().isEmpty());

        // A setting that takes a restart: the source comes back, and its form.
        const Rpc::RpcClient* before = core.core().sourceManager().client(fake);
        QSignalSpy ready(&core.core().sourceManager(), &Rpc::SourceManager::sourceReady);
        qputenv("CLOUDMUS_FAKE_SETTINGS", "1");
        QMetaObject::invokeMethod(page, "setFieldBool", Q_ARG(QString, QStringLiteral("flag")), Q_ARG(bool, true));
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(fields->rowCount(), 5, 5000);

        // A connection: saved, and the source restarts on it.
        ready.clear();
        QMetaObject::invokeMethod(page, "setConnection", Q_ARG(QString, saved.id));
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 10000);
        QCOMPARE(core.core().settings().sourceConnection(fake), saved.id);
        QTRY_COMPARE(connections->data(connections->index(2, 0), roleOf(*connections, "isCurrent")).toBool(), true);
        // Its proxy goes: it falls back, says so, and restarts.
        ready.clear();
        QMetaObject::invokeMethod(screen, "removeProxy", Q_ARG(QString, saved.id));
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 10000);
        QTRY_COMPARE(proxies->rowCount(), 0);
        qunsetenv("CLOUDMUS_FAKE_SETTINGS");
        QTRY_VERIFY(page->property("connectionHint").toString().contains(QStringLiteral("removed")));
        QTRY_COMPARE(connections->data(connections->index(0, 0), roleOf(*connections, "isCurrent")).toBool(), true);

        // Off, it's off for good; on, it comes back.
        QMetaObject::invokeMethod(page, "setEnabled", Q_ARG(bool, false));
        QTRY_VERIFY(!core.core().sourceManager().isEnabled(fake));
        QTRY_COMPARE(page->property("enabled").toBool(), false);
        QTRY_VERIFY(!page->property("status").toString().isEmpty());
        QTRY_COMPARE(sources->data(sources->index(0, 0), roleOf(*sources, "status")).toString(), QStringLiteral("Off"));
        ready.clear();
        QMetaObject::invokeMethod(page, "setEnabled", Q_ARG(bool, true));
        QTRY_COMPARE_WITH_TIMEOUT(ready.count(), 1, 10000);
    }

    // The language: chosen in the views, saved by the core, in force in both —
    // the views' own texts and the ones the core builds — and "Auto" follows
    // the system again.
    void languageSwitches()
    {
        QTemporaryDir dir;
        // The core's language is saved in the shared test config, the views'
        // own copy next to the app's: leave neither behind.
        const auto forget = [] {
            Config::Settings().setLanguage(QString());
            QSettings().remove(QStringLiteral("ui/language"));
        };
        forget();
        const auto guard = qScopeGuard(forget);
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        QQmlEngine engine;
        Ui::Localizer localizer(backend, engine);
        QVERIFY(localizer.languages().size() > 1);
        QCOMPARE(QCoreApplication::translate("SettingsPage", "Language"), QStringLiteral("Language"));

        QSignalSpy changed(&localizer, &Ui::Localizer::settingChanged);
        localizer.setSetting(QStringLiteral("ru"));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(QCoreApplication::translate("SettingsPage", "Language"), QStringLiteral("Язык"));
        QCOMPARE(core.core().settings().language(), QStringLiteral("ru"));
        QCOMPARE(core.core().translator().language(), QStringLiteral("ru"));
        // A text the desktop has too reads the same.
        QCOMPARE(QCoreApplication::translate("SignInCard", "Sign in"), QStringLiteral("Войти"));

        // The system's language is what Auto means, as the views see it.
        core.settingsScreen().setSystemLanguages({ QStringLiteral("de-DE") });
        localizer.setSetting(QString());
        QCOMPARE(core.core().settings().language(), QString());
        QCOMPARE(core.core().translator().language(), QStringLiteral("de"));
        QCOMPARE(QCoreApplication::translate("SettingsPage", "Language"), QStringLiteral("Sprache"));
    }

    // The pages on a phone: all of it can be reached and nothing runs off the
    // side, in the narrowest there is.
    void settingsPagesFitAPhone()
    {
        qputenv("CLOUDMUS_FAKE_SETTINGS", "1");
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        core.core().settings().setProxies({ }); // the config file outlives a test
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        const QString fake = QStringLiteral("fake");
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr
                && core.core().sourceManager().client(fake)->available(),
            10000);
        qunsetenv("CLOUDMUS_FAKE_SETTINGS");

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(360, 780);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
        QVERIFY(theme);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        const auto shot = [&](const char* name) {
            if (!shots.isEmpty()) {
                QTest::qWait(500);
                window->grabWindow().save(shots + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
            }
        };
        const auto fits = [&](QQuickItem* page) {
            QVERIFY(page != nullptr);
            forEachItem(page, [&](QQuickItem* item) {
                if (!item->isVisible() || item->objectName().isEmpty())
                    return;
                const QRectF rect = item->mapRectToScene(item->boundingRect());
                QVERIFY2(rect.left() >= 0 && rect.right() <= window->width() + 0.5, qPrintable(item->objectName()));
            });
        };
        const auto press = [&](QQuickItem* page, const char* name) {
            auto* item = findItem(page, QLatin1String(name));
            QVERIFY2(item != nullptr, name);
            QVERIFY2(QMetaObject::invokeMethod(item, "clicked"), name);
        };

        const auto stack = window->findChild<QObject*>("stack");
        QVERIFY(stack);
        // A page of the list: pressed as a tap does, and open once it's there.
        QQuickItem* page = nullptr;
        const auto openPage = [&](QQuickItem* from, const char* row, const char* name) {
            press(from, row);
            QTRY_VERIFY(window->findChild<QQuickItem*>(name) != nullptr);
            page = window->findChild<QQuickItem*>(name);
            QTest::qWait(400); // it slides in
        };
        const auto closePage = [&](const char* name) {
            QVERIFY(QMetaObject::invokeMethod(stack, "close"));
            QTRY_VERIFY(window->findChild<QQuickItem*>(name) == nullptr);
        };

        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "settingsRequested"));
        QTRY_VERIFY(window->findChild<QQuickItem*>("settings") != nullptr);
        auto* settings = window->findChild<QQuickItem*>("settings");
        QTRY_VERIFY(findItem(settings, QStringLiteral("sourceRow_fake")) != nullptr);
        QTest::qWait(500); // it slides in
        fits(settings);
        shot("settings");

        // The theme: the user's, or the system's, at once.
        openPage(settings, "interfaceSettingsRow", "interfaceSettings");
        auto* interfacePage = page;
        fits(interfacePage);
        shot("settings-interface");
        const QColor pageColor = theme->property("surface0").value<QColor>();
        press(interfacePage, "scheme_light");
        QTRY_VERIFY(findItem(interfacePage, QStringLiteral("scheme_light"))->property("checked").toBool());
        QCOMPARE(theme->property("dark").toBool(), false);
        // Black until it was renamed: QML takes "on..." for a signal handler.
        QCOMPARE(theme->property("inkOnAccent").value<QColor>(), QColor(Qt::white));
        shot("settings-interface-light");
        const QColor lightPage = theme->property("surface0").value<QColor>();
        press(interfacePage, "scheme_dark");
        QCOMPARE(theme->property("dark").toBool(), true);
        QVERIFY(theme->property("surface0").value<QColor>() != lightPage);
        QVERIFY(!findItem(interfacePage, QStringLiteral("scheme_light"))->property("checked").toBool());
        press(interfacePage, "scheme_auto");
        QCOMPARE(theme->property("surface0").value<QColor>(), pageColor); // the config file outlives a test
        const auto systemDark = QGuiApplication::styleHints()->colorScheme() != Qt::ColorScheme::Light;
        QCOMPARE(theme->property("dark").toBool(), systemDark);
        closePage("interfaceSettings");

        openPage(settings, "playbackSettingsRow", "playbackSettings");
        fits(page);
        shot("settings-playback");
        closePage("playbackSettings");

        openPage(settings, "savingSettingsRow", "savingSettings");
        fits(page);
        shot("settings-saving");
        closePage("savingSettings");

        // A step at a time, and no further than it goes.
        openPage(settings, "cachingSettingsRow", "cachingSettings");
        fits(page);
        shot("settings-caching");
        auto* cache = findItem(page, QStringLiteral("cacheSize"));
        QVERIFY(cache);
        const int megabytes = core.core().caching().tracksMaxMb();
        QVERIFY(QMetaObject::invokeMethod(findItem(cache, QStringLiteral("stepUp")), "clicked"));
        QCOMPARE(core.core().caching().tracksMaxMb(), megabytes + 256);
        closePage("cachingSettings");

        openPage(settings, "batterySettingsRow", "batterySettings");
        fits(page);
        shot("settings-battery");
        closePage("batterySettings");

        openPage(settings, "privacySettingsRow", "privacySettings");
        fits(page);
        shot("settings-privacy");
        closePage("privacySettings");

        // A source's page, with its own form.
        press(settings, "sourceRow_fake");
        QTRY_VERIFY(window->findChild<QQuickItem*>("sourceSettings") != nullptr);
        auto* source = window->findChild<QQuickItem*>("sourceSettings");
        QTRY_VERIFY_WITH_TIMEOUT(findItem(source, QStringLiteral("option_low")) != nullptr, 5000);
        QTest::qWait(400);
        fits(source);
        shot("source-settings");
        press(source, "option_low");
        QTRY_VERIFY(findItem(source, QStringLiteral("option_low"))->property("checked").toBool());
        QTRY_VERIFY(!findItem(source, QStringLiteral("option_high"))->property("checked").toBool());
        closePage("sourceSettings");

        // A new proxy: not without a host; then listed, and open to edit.
        openPage(settings, "networkSettingsRow", "networkSettings");
        auto* network = page;
        fits(network);
        shot("settings-network");
        openPage(network, "addProxy", "proxy");
        auto* proxy = page;
        fits(proxy);
        shot("proxy");
        auto* save = findItem(proxy, QStringLiteral("proxySave"));
        QVERIFY(save);
        QVERIFY(!save->isEnabled());
        QVERIFY(findItem(proxy, QStringLiteral("proxyHost"))->setProperty("text", QStringLiteral("10.0.0.1")));
        QTRY_VERIFY(save->isEnabled());
        QVERIFY(!findItem(proxy, QStringLiteral("proxyRemove"))->isVisible());
        press(proxy, "proxySave");
        QTRY_VERIFY(window->findChild<QQuickItem*>("proxy") == nullptr);
        QCOMPARE(core.core().settings().proxies().first().host, QStringLiteral("10.0.0.1"));
        QCOMPARE(core.core().settings().proxies().first().port, 1080);
        QTRY_VERIFY(findItem(network, QStringLiteral("proxyRow_10.0.0.1")) != nullptr);
        openPage(network, "proxyRow_10.0.0.1", "proxy");
        proxy = page;
        QTRY_COMPARE(findItem(proxy, QStringLiteral("proxyHost"))->property("text").toString(), QStringLiteral("10.0.0.1"));
        QVERIFY(findItem(proxy, QStringLiteral("proxyRemove"))->isVisible());
        press(proxy, "proxyRemove");
        QTRY_VERIFY(core.core().settings().proxies().isEmpty());
    }

    // On a phone Now Playing follows the finger: up from the mini player, down
    // from itself, staying where a short swipe leaves it.
    void nowPlayingFollowsTheFinger()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* sheet = window->findChild<QQuickItem*>("nowPlayingSheet");
        QVERIFY(sheet);
        // The mini player is Now Playing folded up: one page, all along.
        QTRY_VERIFY(window->findChild<QQuickItem*>("nowPlaying") != nullptr);
        auto* page = window->findChild<QQuickItem*>("nowPlaying");
        QTRY_VERIFY(findItem(page, QStringLiteral("trackTitle")) != nullptr);
        QTRY_VERIFY(findItem(page, QStringLiteral("trackTitle"))->isVisible());
        const auto progress = [&] { return sheet->property("progress").toReal(); };
        // Slowly, so that it's the distance that counts.
        const auto drag = [&](int x, int fromY, int toY, bool release) {
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, QPoint(x, fromY));
            const int steps = 12;
            for (int i = 1; i <= steps; ++i) {
                QTest::qWait(30);
                QTest::mouseMove(window, QPoint(x, fromY + (toY - fromY) * i / steps));
            }
            QTest::qWait(250);
            QTest::mouseMove(window, QPoint(x, toY));
            if (release)
                QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, QPoint(x, toY));
        };
        const int miniY = 860 - 36;
        const int titleX = 200;

        // The mini player's controls, in the bar at the bottom: what's asked of the core.
        auto* surface = findItem(page, QStringLiteral("nowPlayingSurface"));
        QVERIFY(surface);
        QCOMPARE(surface->y(), 860.0 - 124);
        for (const char* name : { "transportLike", "transportPrevious", "transportPlay", "transportNext", "transportDislike" }) {
            auto* button = findItem(page, QLatin1String(name));
            QVERIFY2(button && button->isVisible(), name);
            const QRectF at = button->mapRectToScene(button->boundingRect());
            QVERIFY2(at.top() >= 860 - 124 && at.bottom() <= 860, name);
        }
        // Shuffle and repeat, top right, right of the title.
        {
            auto* title = findItem(page, QStringLiteral("trackTitle"));
            const QRectF titleAt = title->mapRectToScene(title->boundingRect());
            for (const char* name : { "shuffleButton", "repeatButton" }) {
                auto* button = findItem(page, QLatin1String(name));
                QVERIFY2(button, name);
                QTRY_VERIFY2(button->isVisible() && button->isEnabled(), name);
                const QRectF at = button->mapRectToScene(button->boundingRect());
                QVERIFY2(at.top() >= 860 - 124 && at.bottom() <= 860 - 124 + 70 && at.right() <= 420, name);
                QVERIFY2(at.left() >= titleAt.left() + title->width() * title->scale() - 1, name);
            }
            const int repeat = core.nowPlaying().repeat();
            QVERIFY(QMetaObject::invokeMethod(findItem(page, QStringLiteral("repeatButton")), "clicked"));
            QTRY_VERIFY(core.nowPlaying().repeat() != repeat);
            while (core.nowPlaying().repeat() != repeat)
                core.nowPlaying().cycleRepeat();
        }
        // The cover, small, at the bar's left.
        {
            auto* cover = findItem(page, QStringLiteral("trackCover"));
            const QRectF at = cover->mapRectToScene(cover->boundingRect());
            QVERIFY2(qAbs(at.width() - 48) < 1 && at.top() >= 860 - 124 && at.left() < 30,
                qPrintable(QStringLiteral("%1,%2 %3").arg(at.left()).arg(at.top()).arg(at.width())));
        }
        QTRY_VERIFY(findItem(page, QStringLiteral("transportLike"))->isEnabled());
        // From whichever way it is: what's saved of a track outlives a test.
        const bool liked = core.nowPlaying().liked();
        QVERIFY(QMetaObject::invokeMethod(findItem(page, QStringLiteral("transportLike")), "clicked"));
        QTRY_COMPARE(core.nowPlaying().liked(), !liked);
        QTRY_COMPARE(findItem(page, QStringLiteral("transportLike"))->property("iconName").toString(),
            liked ? QStringLiteral("favorite_border") : QStringLiteral("favorite"));
        QVERIFY(QMetaObject::invokeMethod(findItem(page, QStringLiteral("transportLike")), "clicked"));
        QTRY_COMPARE(core.nowPlaying().liked(), liked);

        // Follows, then falls back from a short pull: what's in the bar grows with it.
        drag(titleX, miniY, miniY - 100, false);
        QVERIFY(progress() > 0.05 && progress() < 0.2);
        QVERIFY(surface->y() < 860 - 124 - 80);
        QVERIFY(findItem(page, QStringLiteral("trackCover"))->width() > 48);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, QPoint(titleX, miniY - 100));
        QTRY_COMPARE(progress(), 0.0);

        // The rest of the way from a long one.
        drag(titleX, miniY, miniY - 300, true);
        QTRY_COMPARE(progress(), 1.0);
        // All of the screen, the cover as large as the width allows.
        QCOMPARE(surface->y(), 0.0);
        // The same buttons, moved to the panel's slots.
        QVERIFY(findItem(page, QStringLiteral("shuffleButton"))->isVisible());
        QVERIFY(findItem(page, QStringLiteral("trackCover"))->width() > 300);
        // It says what it plays from.
        auto* playlistName = findItem(page, QStringLiteral("nowPlayingPlaylist"));
        QVERIFY(playlistName);
        QTRY_COMPARE(playlistName->property("text").toString(), core.activePlaylist().title());
        QVERIFY(!playlistName->property("text").toString().isEmpty());

        // Down from the top of it: a short push goes back up...
        drag(210, 100, 180, true);
        QTRY_COMPARE(progress(), 1.0);
        // ...and a long one closes it.
        drag(210, 100, 400, true);
        QTRY_COMPARE(progress(), 0.0);

        // On the way, for a look: CLOUDMUS_MOBILE_SHOTS.
        if (const QString dir = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !dir.isEmpty()) {
            for (const qreal at : { 0.0, 0.25, 0.5, 0.75, 1.0 }) {
                QMetaObject::invokeMethod(sheet, "follow", Q_ARG(QVariant, at));
                QTest::qWait(100);
                window->grabWindow().save(QStringLiteral("%1/nowplaying-at-%2.png").arg(dir).arg(int(at * 100)));
            }
        }

        // Closing folds it back into the bar, going no further down than that.
        QMetaObject::invokeMethod(sheet, "open");
        QTRY_COMPARE(progress(), 1.0);
        QMetaObject::invokeMethod(sheet, "close");
        qreal lowest = 0;
        for (int i = 0; i < 80 && progress() > 0; ++i) {
            lowest = std::max(lowest, surface->y());
            QTest::qWait(8);
        }
        QVERIFY2(lowest <= 860 - 124, qPrintable(QString::number(lowest)));
        QTRY_COMPARE(surface->y(), 860.0 - 124);

        // A track's sheet goes the same way, and a press on a row in it isn't
        // taken for a press of the row.
        core.trackScreen().showActiveRow(0);
        auto* trackSheet = window->findChild<QObject*>("trackSheet");
        QVERIFY(trackSheet);
        QVERIFY(QMetaObject::invokeMethod(trackSheet, "open"));
        QTRY_VERIFY(trackSheet->property("opened").toBool());
        const auto sheetTop = [&] { return 860 - trackSheet->property("height").toInt(); };
        QTRY_VERIFY(sheetTop() < 800);
        const QString track = core.nowPlaying().title();
        // A finger, as a phone has: a mouse moves differently under a popup.
        std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
        const auto swipe = [&](int fromY, int toY, bool release) {
            QTest::touchEvent(window, finger.get()).press(0, QPoint(300, fromY), window);
            const int steps = 12;
            for (int i = 1; i <= steps; ++i) {
                QTest::qWait(30);
                QTest::touchEvent(window, finger.get()).move(0, QPoint(300, fromY + (toY - fromY) * i / steps), window);
            }
            QTest::qWait(250);
            if (release)
                QTest::touchEvent(window, finger.get()).release(0, QPoint(300, toY), window);
        };
        // From the part with nothing to press, a short way: back up.
        const int inSheet = sheetTop() + 60;
        swipe(inSheet, inSheet + 60, false);
        QVERIFY(trackSheet->property("slide").toReal() > 0);
        QTest::touchEvent(window, finger.get()).release(0, QPoint(300, inSheet + 60), window);
        QTRY_COMPARE(trackSheet->property("slide").toReal(), 0.0);
        QVERIFY(trackSheet->property("opened").toBool());
        // Starting on a row, all the way: it goes, and the row isn't pressed.
        swipe(sheetTop() + 260, 850, true);
        QTRY_VERIFY(!trackSheet->property("visible").toBool());
        QCOMPARE(core.nowPlaying().title(), track);

        // Glass is blurred anew as what's behind changes, only while it's there,
        // and once when the Developer tools setting turns that off.
        {
            auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
            QVERIFY(theme);
            auto* snapshot = trackSheet->findChild<QObject*>("sheetSnapshot");
            QVERIFY(snapshot);
            QVERIFY(theme->setProperty("dynamicBlur", true));
            QCOMPARE(snapshot->property("live").toBool(), false);
            QVERIFY(QMetaObject::invokeMethod(trackSheet, "open"));
            QTRY_VERIFY(trackSheet->property("opened").toBool());
            QCOMPARE(snapshot->property("live").toBool(), true);
            QVERIFY(theme->setProperty("dynamicBlur", false));
            QCOMPARE(snapshot->property("live").toBool(), false);
            QVERIFY(QMetaObject::invokeMethod(trackSheet, "close"));
            QTRY_VERIFY(!trackSheet->property("visible").toBool());
        }

        // Over Now Playing, a swipe takes the sheet and leaves that where it is.
        QVERIFY(QMetaObject::invokeMethod(sheet, "open"));
        QTRY_COMPARE(progress(), 1.0);
        {
            // Sideways it changes the track, the cover going with the finger: not
            // for a short way, and it doesn't take Now Playing down.
            auto* cover = findItem(findItem(window->contentItem(), QStringLiteral("nowPlaying")), QStringLiteral("trackCover"));
            auto* panel = cover->parentItem();
            const auto sideways = [&](int fromX, int toX, bool release) {
                QTest::touchEvent(window, finger.get()).press(0, QPoint(fromX, 300), window);
                for (int i = 1; i <= 10; ++i) {
                    QTest::qWait(30);
                    QTest::touchEvent(window, finger.get()).move(0, QPoint(fromX + (toX - fromX) * i / 10, 300), window);
                }
                QTest::qWait(200);
                if (release)
                    QTest::touchEvent(window, finger.get()).release(0, QPoint(toX, 300), window);
            };
            // Begun sideways, a gesture stays that: going down from there doesn't
            // take the panel with it, and begun downwards it doesn't change the track.
            QTest::touchEvent(window, finger.get()).press(0, QPoint(300, 300), window);
            for (int i = 1; i <= 6; ++i) {
                QTest::qWait(30);
                QTest::touchEvent(window, finger.get()).move(0, QPoint(300 - i * 10, 300), window);
            }
            for (int i = 1; i <= 10; ++i) {
                QTest::qWait(30);
                QTest::touchEvent(window, finger.get()).move(0, QPoint(240, 300 + i * 30), window);
            }
            QCOMPARE(progress(), 1.0);
            QVERIFY(panel->property("_swipeX").toReal() < 0);
            QTest::qWait(150);
            QTest::touchEvent(window, finger.get()).release(0, QPoint(240, 600), window);
            QTRY_COMPARE(panel->property("_swipeX").toReal(), 0.0);
            QCOMPARE(progress(), 1.0);

            QTest::touchEvent(window, finger.get()).press(0, QPoint(300, 200), window);
            for (int i = 1; i <= 6; ++i) {
                QTest::qWait(30);
                QTest::touchEvent(window, finger.get()).move(0, QPoint(300, 200 + i * 10), window);
            }
            QTRY_VERIFY(progress() < 1.0);
            for (int i = 1; i <= 10; ++i) {
                QTest::qWait(30);
                QTest::touchEvent(window, finger.get()).move(0, QPoint(300 - i * 25, 260), window);
            }
            QCOMPARE(panel->property("_swipeX").toReal(), 0.0);
            QTest::qWait(150);
            QTest::touchEvent(window, finger.get()).release(0, QPoint(50, 260), window);
            QTRY_COMPARE(progress(), 1.0);

            // What's next and what's before it, for it to come in.
            core.activePlaylist().playRow(0);
            ViewModel::MainScreen& main = core.mainScreen();
            QTRY_VERIFY(main.canGoNext());
            QVERIFY(!main.canGoPrevious());
            QVERIFY(!main.nextSeed().isEmpty());
            const int playing = 0;
            QTRY_COMPARE(core.core().playback().currentIndex(), playing);

            // A short way: back, and the track stays.
            sideways(300, 260, false);
            QVERIFY(panel->property("_swipeX").toReal() < 0);
            auto* neighbor = findItem(cover, QStringLiteral("trackCoverNeighbor"));
            QVERIFY(neighbor);
            QVERIFY(neighbor->isVisible());
            QVERIFY(neighbor->x() > 0 && neighbor->x() < cover->width() + 40);
            // It's dissolving as it goes.
            QVERIFY(findItem(cover, QStringLiteral("trackCoverPicture"))->opacity() < 1);
            // Not cut off where it was, but not to be taken far either.
            QVERIFY(!cover->clip());
            QVERIFY(qAbs(panel->property("_swipeX").toReal()) < cover->width());
            // The neighbor only looks out: it comes in on the throw.
            QVERIFY(panel->property("_newNear").toReal() < 0.6);
            QTest::touchEvent(window, finger.get()).release(0, QPoint(260, 300), window);
            QTRY_COMPARE(panel->property("_swipeX").toReal(), 0.0);
            QTRY_VERIFY(!neighbor->isVisible());
            QCOMPARE(core.core().playback().currentIndex(), playing);

            // Nothing before the first: it only gives a little, and goes back.
            sideways(60, 360, false);
            QVERIFY(qAbs(panel->property("_swipeX").toReal()) < 60);
            QVERIFY(!neighbor->isVisible());
            QTest::touchEvent(window, finger.get()).release(0, QPoint(360, 300), window);
            QTRY_COMPARE(panel->property("_swipeX").toReal(), 0.0);
            QCOMPARE(core.core().playback().currentIndex(), playing);

            // All the way: the next track, and what's before it is known. What comes
            // in stays what it was as the track changes under it.
            QSignalSpy neighborChanged(neighbor, SIGNAL(seedChanged()));
            sideways(380, 40, false);
            const QString coming = neighbor->property("seed").toString();
            QVERIFY(!coming.isEmpty());
            QCOMPARE(core.mainScreen().nextSeed(), coming);
            neighborChanged.clear();
            QTest::touchEvent(window, finger.get()).release(0, QPoint(40, 300), window);
            QTRY_VERIFY(panel->property("_handingOver").toBool() || core.core().playback().currentIndex() != playing);
            QTRY_VERIFY(core.core().playback().currentIndex() != playing);
            if (neighbor->isVisible())
                QCOMPARE(neighbor->property("seed").toString(), coming);
            QTRY_VERIFY(core.core().playback().currentIndex() != playing);
            QTRY_COMPARE(panel->property("_swipeX").toReal(), 0.0);
            QTRY_VERIFY(!panel->property("_handingOver").toBool());
            QVERIFY(!neighbor->isVisible());
            // At most going away with the rest once it's over, never to another's.
            QVERIFY(neighborChanged.count() <= 1);
            QVERIFY(neighbor->property("seed").toString().isEmpty());
            QCOMPARE(findItem(cover, QStringLiteral("trackCoverPicture"))->opacity(), 1.0);
            QCOMPARE(progress(), 1.0);
            QTRY_VERIFY(main.canGoPrevious());
            sideways(40, 380, true);
            QTRY_COMPARE(core.core().playback().currentIndex(), playing);
            QTRY_COMPARE(panel->property("_swipeX").toReal(), 0.0);
        }
        {
            // With a finger on its own button.
            QQuickItem* menu = nullptr;
            forEachItem(findItem(window->contentItem(), QStringLiteral("nowPlaying")), [&](QQuickItem* item) {
                if (item->objectName() == QStringLiteral("nowPlayingMenu"))
                    menu = item;
            });
            QVERIFY(menu);
            QTRY_VERIFY(menu->isVisible());
            const QPoint at = menu->mapToScene(QPointF(menu->width() / 2, menu->height() / 2)).toPoint();
            QTest::touchEvent(window, finger.get()).press(0, at, window);
            QTest::qWait(30);
            QTest::touchEvent(window, finger.get()).release(0, at, window);
        }
        QTRY_VERIFY(trackSheet->property("opened").toBool());
        swipe(sheetTop() + 60, 850, false);
        QVERIFY(trackSheet->property("slide").toReal() > 0);
        QCOMPARE(progress(), 1.0);
        QTest::touchEvent(window, finger.get()).release(0, QPoint(300, 850), window);
        QTRY_VERIFY(!trackSheet->property("visible").toBool());
        QTest::qWait(400);
        QCOMPARE(progress(), 1.0);
        QVERIFY(QMetaObject::invokeMethod(sheet, "close"));
        QTRY_COMPARE(progress(), 0.0);

        // Playback going on brings the list to its row; a finger may take it
        // away again, and the next track brings it back.
        window->resize(320, 300); // still taller than wide enough to be a phone
        auto* list = findItem(window->contentItem(), QStringLiteral("mainList"));
        QVERIFY(list);
        QTRY_VERIFY(list->height() < list->property("contentHeight").toReal());
        core.activePlaylist().playRow(0);
        QTRY_COMPARE(list->property("contentY").toReal(), 0.0);
        core.activePlaylist().playRow(1);
        QTRY_VERIFY(list->property("contentY").toReal() > 0);
    }

    // From the speakers to the web remote's settings: over the main screen, the
    // player folded, and not a second time when they're open already.
    void speakersLeadToTheRemoteSettings()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        // The settings are the other tests' too.
        const auto reset = qScopeGuard([&] {
            core.remoteControl().setSpeakersAllowed(false);
            core.remoteControl().setEnabled(false);
        });
        core.remoteControl().setEnabled(true);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 900);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* player = window->findChild<QObject*>(QStringLiteral("nowPlayingSheet"));
        QVERIFY(player);
        const auto settingsPages = [&]() {
            int count = 0;
            forEachItem(window->contentItem(), [&](QQuickItem* item) {
                count += item->objectName() == QStringLiteral("remoteSettings");
            });
            return count;
        };
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        for (int round = 0; round < 2; ++round) {
            QVERIFY(QMetaObject::invokeMethod(player, "open"));
            QTRY_COMPARE(player->property("progress").toReal(), 1.0);
            auto* speakers = findItem(window->contentItem(), QStringLiteral("nowPlayingSpeakers"));
            QVERIFY(speakers);
            // Not in the way until guests may play the sound.
            if (round == 0) {
                QVERIFY(!speakers->isVisible());
                core.remoteControl().setSpeakersAllowed(true);
            }
            QTRY_VERIFY(speakers->isVisible());
            if (!shots.isEmpty() && round == 0) {
                core.nowPlaying().setVolume(60);
                QTest::qWait(1200);
                window->grabWindow().save(shots + QStringLiteral("/player-volume.png"));
                window->resize(900, 420);
                QTest::qWait(1200);
                window->grabWindow().save(shots + QStringLiteral("/player-volume-wide.png"));
                window->resize(1280, 720);
                QTest::qWait(1200);
                window->grabWindow().save(shots + QStringLiteral("/player-volume-unit.png"));
                window->resize(420, 900);
                core.nowPlaying().setVolume(100);
                QTRY_VERIFY(player->property("narrow").toBool());
                QVERIFY(QMetaObject::invokeMethod(player, "open"));
                QTRY_COMPARE(player->property("progress").toReal(), 1.0);
                speakers = findItem(window->contentItem(), QStringLiteral("nowPlayingSpeakers"));
            }
            QVERIFY(QMetaObject::invokeMethod(speakers, "clicked"));
            auto* sheet = window->findChild<QObject*>(QStringLiteral("speakerSheet"));
            QVERIFY(sheet);
            QTRY_VERIFY(sheet->property("opened").toBool());
            if (!shots.isEmpty() && round == 0)
                window->grabWindow().save(shots + QStringLiteral("/speakers-sheet.png"));
            if (round == 0) {
                // Taken away by a swipe down, as the track's is; a finger that
                // goes across, on a slider say, leaves it where it is.
                std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
                const QPoint from(200, int(window->height() - sheet->property("height").toReal()) + 60);
                const auto swipe = [&](QPoint first, QPoint then) {
                    QTest::touchEvent(window, finger.get()).press(0, from, window);
                    for (int i = 1; i <= 20; ++i) {
                        QTest::qWait(16);
                        const QPoint at = i <= 10 ? from + first * i / 10 : from + first + then * (i - 10) / 10;
                        QTest::touchEvent(window, finger.get()).move(0, at, window);
                    }
                    QTest::qWait(150);
                    const qreal slid = sheet->property("slide").toReal();
                    QTest::touchEvent(window, finger.get()).release(0, from + first + then, window);
                    return slid;
                };
                QCOMPARE(swipe(QPoint(100, 0), QPoint(0, 100)), 0.0);
                QVERIFY(sheet->property("opened").toBool());
                QVERIFY(swipe(QPoint(0, 100), QPoint(0, 200)) > 0.3);
                QTRY_VERIFY(!sheet->property("visible").toBool());
                QCOMPARE(player->property("progress").toReal(), 1.0);
                QVERIFY(QMetaObject::invokeMethod(speakers, "clicked"));
                QTRY_VERIFY(sheet->property("opened").toBool());
            }
            auto* settings = findItem(
                sheet->property("contentItem").value<QQuickItem*>(), QStringLiteral("speakersSettings"));
            QVERIFY(settings);
            QVERIFY(QMetaObject::invokeMethod(settings, "clicked"));
            QTRY_VERIFY(!sheet->property("visible").toBool());
            QTRY_COMPARE(player->property("progress").toReal(), 0.0);
            QTRY_COMPARE(settingsPages(), 1);
        }
    }

    // Sideways along the folded mini player seeks, by the width being the
    // whole track: a bubble says the time while the finger is down, and it
    // doesn't open Now Playing.
    void miniPlayerSeeksBySideSwipe()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* sheet = window->findChild<QQuickItem*>("nowPlayingSheet");
        QVERIFY(sheet);
        QTRY_VERIFY(window->findChild<QQuickItem*>("nowPlaying") != nullptr);
        auto* page = window->findChild<QQuickItem*>("nowPlaying");
        auto* bubble = findItem(page, QStringLiteral("miniSeekBubble"));
        QVERIFY(bubble);
        QTRY_VERIFY(core.nowPlaying().durationMs() > 0);
        const qint64 before = core.nowPlaying().positionMs();

        // Across the cover and title, where the finger can come down on nothing
        // that takes it: right, half the width.
        const int y = 860 - 80;
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, QPoint(100, y));
        for (int i = 1; i <= 12; ++i) {
            QTest::qWait(30);
            QTest::mouseMove(window, QPoint(100 + 210 * i / 12, y));
        }
        QTRY_VERIFY(bubble->property("shown").toBool());
        QVERIFY(!bubble->property("text").toString().isEmpty());
        QCOMPARE(sheet->property("progress").toReal(), 0.0);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, QPoint(310, y));
        QTRY_VERIFY(!bubble->property("shown").toBool());
        QCOMPARE(sheet->property("progress").toReal(), 0.0);
        QTRY_VERIFY(core.nowPlaying().positionMs() > before);
    }

    // A pinch over a picture is the picture's: its second finger, going across
    // the mini player under it, doesn't seek, nor go up and open the player.
    void aPinchOverAPictureStaysOffWhatsUnder()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* sheet = window->findChild<QQuickItem*>("nowPlayingSheet");
        QVERIFY(sheet);
        QTRY_VERIFY(window->findChild<QQuickItem*>("nowPlaying") != nullptr);
        auto* page = window->findChild<QQuickItem*>("nowPlaying");
        auto* bubble = findItem(page, QStringLiteral("miniSeekBubble"));
        QVERIFY(bubble);
        QTRY_VERIFY(core.nowPlaying().durationMs() > 0);
        auto* picture = window->findChild<QObject*>("trackCoverViewer");
        QVERIFY(picture);
        QMetaObject::invokeMethod(picture, "open");
        QTRY_VERIFY(picture->property("opened").toBool());

        // One finger on the picture, the other down on the mini player's place,
        // then across it, and up.
        static QPointingDevice* fingers = QTest::createTouchDevice();
        const QPoint first(210, 400);
        QPoint second(100, 860 - 80);
        QTest::touchEvent(window, fingers).press(0, first);
        QTest::qWait(30);
        QTest::touchEvent(window, fingers).stationary(0).press(1, second);
        bool seeking = false;
        for (int i = 1; i <= 12; ++i) {
            QTest::qWait(30);
            second = QPoint(100 + 210 * i / 12, 860 - 80 - 20 * i);
            QTest::touchEvent(window, fingers).stationary(0).move(1, second);
            seeking = seeking || bubble->property("shown").toBool();
        }
        QTest::touchEvent(window, fingers).stationary(0).release(1, second);
        QTest::qWait(30);
        QTest::touchEvent(window, fingers).release(0, first);
        QVERIFY(!seeking);
        QTest::qWait(300);
        QCOMPARE(sheet->property("progress").toReal(), 0.0);

        // Gone, what's under it takes the fingers again.
        QMetaObject::invokeMethod(picture, "close");
        QTRY_VERIFY(!picture->property("visible").toBool());
        const int y = 860 - 80;
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, QPoint(100, y));
        for (int i = 1; i <= 12; ++i) {
            QTest::qWait(30);
            QTest::mouseMove(window, QPoint(100 + 210 * i / 12, y));
        }
        QTRY_VERIFY(bubble->property("shown").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, QPoint(310, y));
    }

    // On a head unit a swipe works all over the panel's side of the screen, in
    // either layout, also where the panel itself has moved away from: not on the
    // list beside it.
    void aSwipeWorksAllOverTheHeadUnitsPanel()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1280, 720);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        QTest::qWait(600);
        core.activePlaylist().playRow(1);
        QTRY_VERIFY(core.mainScreen().canGoPrevious());
        auto* panel = window->findChild<QQuickItem*>("trackPanel");
        auto* toggle = window->findChild<QQuickItem*>("screenModeToggle");
        QVERIFY(panel && toggle);
        std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
        const auto reaches = [&](int fromX, int y) {
            QTest::touchEvent(window, finger.get()).press(0, QPoint(fromX, y), window);
            for (int i = 1; i <= 8; ++i) {
                QTest::qWait(30);
                QTest::touchEvent(window, finger.get()).move(0, QPoint(fromX + i * 8, y), window);
            }
            const bool moved = panel->property("_swipeX").toReal() != 0;
            QTest::qWait(200);
            QTest::touchEvent(window, finger.get()).release(0, QPoint(fromX + 64, y), window);
            QTest::qWaitFor([&]() { return panel->property("_swipeX").toReal() == 0; }, 3000);
            return moved;
        };
        const int edge = 4;
        for (const bool expanded : { false, true }) {
            if (expanded) {
                QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
                QTRY_COMPARE(panel->property("progress").toReal(), 1.0);
                QTest::qWait(100);
            }
            // The very edge, away from the buttons up and down it; and over the panel.
            QVERIFY2(reaches(edge, 360), expanded ? "edge, expanded" : "edge, normal");
            // On the cover: the details beside it, the seek bar, take a drag themselves.
            auto* cover = window->findChild<QQuickItem*>("trackCover");
            QVERIFY(cover);
            QVERIFY2(reaches(int(cover->mapToScene(QPointF(cover->width() / 2, 0)).x()), 360),
                expanded ? "panel, expanded" : "panel, normal");
        }
        // Over the list it scrolls the list.
        QVERIFY(!reaches(window->width() - 40, 360));
        // Up and down the cover sets the volume: with no system volume to set
        // (as on a car with a fixed one, or here), the player's own.
        QCOMPARE(platform.systemVolumeMax(), 0);
        core.nowPlaying().setVolume(100);
        auto* cover = window->findChild<QQuickItem*>("trackCover");
        const auto drag = [&](int dy) {
            const QPoint from = cover->mapToScene(QPointF(cover->width() / 2, cover->height() / 2)).toPoint();
            QTest::touchEvent(window, finger.get()).press(0, from, window);
            for (int i = 1; i <= 10; ++i) {
                QTest::qWait(30);
                QTest::touchEvent(window, finger.get()).move(0, from + QPoint(0, dy * i / 10), window);
            }
            QTest::qWait(200);
            QTest::touchEvent(window, finger.get()).release(0, from + QPoint(0, dy), window);
            // The level eases after the finger.
            QTest::qWait(400);
        };
        drag(120);
        const int lowered = core.nowPlaying().volume();
        QVERIFY(!panel->property("volumeShown").toBool());
        QVERIFY2(lowered > 0 && lowered < 90, qPrintable(QString::number(lowered)));
        // The next swipe goes on from there.
        drag(-60);
        const int raised = core.nowPlaying().volume();
        QVERIFY2(raised > lowered && raised < 100, qPrintable(QString::number(raised)));
        core.nowPlaying().setVolume(100);
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QTRY_COMPARE(panel->property("progress").toReal(), 0.0);
    }

    // A head unit's screen left turned to the track's comes up that way, not
    // unfolding from the other; the track's panel over it has a grip (as the
    // sheet on a phone has), and its glass follows what's behind unless told
    // not to.
    void anExpandedScreenStartsExpanded()
    {
        QSettings().setValue(QStringLiteral("ui/screenExpanded"), true);
        {
            QTemporaryDir dir;
            App::MobileCore core({ dir.filePath("core.ini") });
            Ui::Backend backend(core);
            Ui::Platform platform(dir.path());
            playFake(core);
            QQmlApplicationEngine engine;
            engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
            engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
            engine.setInitialProperties({
                { "backend", QVariant::fromValue<QObject*>(&backend) },
                { "platform", QVariant::fromValue<QObject*>(&platform) },
            });
            engine.loadFromModule("Cloudmus.Mobile", "Main");
            auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
            QVERIFY(window);
            auto* page = window->findChild<QQuickItem*>("playlist");
            QVERIFY(page);
            QList<qreal> drawn;
            connect(window, &QQuickWindow::frameSwapped, window,
                [&]() { drawn.append(page->property("screenProgress").toReal()); });
            window->resize(1280, 720);
            QVERIFY(QTest::qWaitForWindowExposed(window));
            QVERIFY(startScreenGone(window));
            QTest::qWait(800);
            QCOMPARE(page->property("screenProgress").toReal(), 1.0);
            for (const qreal progress : std::as_const(drawn))
                QVERIFY2(progress == 0.0 || progress == 1.0, qPrintable(QString::number(progress)));
            // Shuffle and repeat right of the title from the start, not over it.
            {
                auto* title = window->findChild<QQuickItem*>("trackTitle");
                QVERIFY(title);
                const QRectF titleAt = title->mapRectToScene(title->boundingRect());
                for (const char* name : { "shuffleButton", "repeatButton" }) {
                    auto* button = window->findChild<QQuickItem*>(QLatin1String(name));
                    QVERIFY2(button && button->isVisible(), name);
                    const QRectF at = button->mapRectToScene(button->boundingRect());
                    QVERIFY2(at.left() >= titleAt.left() + title->width() * title->scale() - 1,
                        qPrintable(QStringLiteral("%1 at %2, the title %3..%4").arg(name).arg(at.left())
                            .arg(titleAt.left()).arg(titleAt.left() + title->width() * title->scale())));
                    QVERIFY2(qAbs(at.center().y() - titleAt.center().y()) < titleAt.height(), name);
                }
            }
            // The list's menu, from the button at the left, clear of a system
            // bar there: not right-aligned with the button, off the screen.
            {
                auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
                QVERIFY(theme->setProperty("insetLeft", 60));
                auto* menu = window->findChild<QObject*>("railDropMenu");
                QVERIFY(menu);
                QVERIFY(QMetaObject::invokeMethod(menu, "open"));
                QTRY_VERIFY(menu->property("opened").toBool());
                QVERIFY2(menu->property("x").toReal() >= 60, qPrintable(menu->property("x").toString()));
                QVERIFY(menu->property("x").toReal() + menu->property("width").toReal() <= 1280);
                // As wide as its labels from its first opening: none cut short.
                int labels = 0;
                for (int i = 0; i < menu->property("count").toInt(); ++i) {
                    QQuickItem* entry = nullptr;
                    QVERIFY(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, entry), Q_ARG(int, i)));
                    if (!entry || !entry->isVisible())
                        continue;
                    forEachItem(entry, [&](QQuickItem* item) {
                        if (!item->property("truncated").isValid())
                            return;
                        ++labels;
                        QVERIFY2(!item->property("truncated").toBool(), qPrintable(item->property("text").toString()));
                    });
                }
                QVERIFY(labels > 0);
                QVERIFY(QMetaObject::invokeMethod(menu, "close"));
                QTRY_VERIFY(!menu->property("visible").toBool());
                QVERIFY(theme->setProperty("insetLeft", 0));
            }

            auto* trackSheet = window->findChild<QObject*>("trackSheet");
            QVERIFY(trackSheet);
            auto* handle = trackSheet->findChild<QQuickItem*>("sheetHandle");
            auto* snapshot = trackSheet->findChild<QObject*>("sheetSnapshot");
            QVERIFY(handle && snapshot);
            QVERIFY(QMetaObject::invokeMethod(trackSheet, "open"));
            QTRY_VERIFY(trackSheet->property("opened").toBool());
            QVERIFY(handle->isVisible());
            QCOMPARE(snapshot->property("live").toBool(), true);
            QVERIFY(handle->height() > handle->width());
            // Taken by the grip, the panel goes with the finger.
            std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
            const auto dragGrip = [&](QPoint by) {
                const QPoint from = handle->mapToScene(QPointF(handle->width() / 2, handle->height() / 2)).toPoint();
                QTest::touchEvent(window, finger.get()).press(0, from, window);
                for (int i = 1; i <= 10; ++i) {
                    QTest::qWait(20);
                    QTest::touchEvent(window, finger.get()).move(0, from + by * i / 10, window);
                }
                QTest::qWait(20);
                const qreal slid = trackSheet->property("slide").toReal();
                QTest::touchEvent(window, finger.get()).release(0, from + by, window);
                return slid;
            };
            QVERIFY(dragGrip(QPoint(400, 0)) > 0.3);
            QTRY_VERIFY(!trackSheet->property("visible").toBool());
            // On a phone, where the sheet rises from the bottom, it lies across the top.
            window->resize(420, 860);
            QTRY_VERIFY(!trackSheet->property("wide").toBool());
            QVERIFY(QMetaObject::invokeMethod(trackSheet, "open"));
            QTRY_VERIFY(trackSheet->property("opened").toBool());
            QVERIFY(handle->isVisible());
            QVERIFY(handle->width() > handle->height());
            QTest::qWait(400);
            QVERIFY(dragGrip(QPoint(0, 400)) > 0.3);
            QTRY_VERIFY(!trackSheet->property("visible").toBool());
        }
        QSettings().remove(QStringLiteral("ui/screenExpanded"));
    }

    // Audio opened from another app: whatever is open closes, and its track
    // shows — Now Playing on a phone, the track's screen on a head unit.
    void openedAudioShowsItsTrack()
    {
        QSettings().remove(QStringLiteral("ui/screenExpanded"));
        // After the engine has gone: its Settings write the turned screen back
        // as they go, and the tests after this one would start on it.
        const auto unturn = qScopeGuard([] { QSettings().remove(QStringLiteral("ui/screenExpanded")); });
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        auto* sheet = window->findChild<QQuickItem*>("nowPlayingSheet");
        auto* trackSheet = window->findChild<QObject*>("trackSheet");
        auto* page = window->findChild<QQuickItem*>("playlist");
        QVERIFY(stack && sheet && trackSheet && page);
        QTRY_VERIFY(window->findChild<QQuickItem*>("nowPlaying") != nullptr);

        QVERIFY(QMetaObject::invokeMethod(page, "settingsRequested"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QVERIFY(QMetaObject::invokeMethod(trackSheet, "open"));
        QTRY_VERIFY(trackSheet->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(&platform, "audioOpened"));
        QTRY_VERIFY(!trackSheet->property("visible").toBool());
        QTRY_COMPARE(stack->property("depth").toInt(), 1);
        QTRY_COMPARE(sheet->property("progress").toReal(), 1.0);

        // A head unit: the track's screen, the hero grown beside the list.
        window->resize(1280, 720);
        QTRY_COMPARE(sheet->property("progress").toReal(), 0.0);
        QCOMPARE(page->property("screenProgress").toReal(), 0.0);
        QVERIFY(QMetaObject::invokeMethod(page, "libraryRequested"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QVERIFY(QMetaObject::invokeMethod(&platform, "audioOpened"));
        QTRY_COMPARE(stack->property("depth").toInt(), 1);
        QTRY_COMPARE(page->property("screenProgress").toReal(), 1.0);
    }

    // A source can take seconds to start the next track. Until then the cover
    // thrown in stays, rather than the old one coming back, and no animation of a
    // new cover plays once the track has come.
    // A swipe turned the other way, quickly, before the last has gone back: the
    // neighbor that looks out is the other one, never with the first one's
    // cover on it while its own comes.
    void aTurnedSwipeShowsOnlyItsOwnNeighbor()
    {
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Item {
                width: 400; height: 800
                property alias panel: thePanel
                QtObject {
                    id: now
                    property string title: "Now"
                    property string artist: ""
                    property string coverUrl: ""
                    property string backgroundSeed: "Now"
                    property bool hasTrack: true
                    property bool playing: true
                    property real positionMs: 0
                    property real durationMs: 1000
                    property real bufferedMs: -1
                    function next() {}
                    function previous() {}
                }
                QtObject {
                    id: around
                    objectName: "around"
                    property bool canGoNext: true
                    property bool canGoPrevious: true
                    property string nextCoverUrl: ""
                    property string nextSeed: "Next"
                    property string previousCoverUrl: ""
                    property string previousSeed: "Previous"
                }
                TrackPanel { id: thePanel; anchors.fill: parent; nowPlaying: now; neighbors: around }
            })", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* panel = root->property("panel").value<QObject*>();
        auto* neighbor = panel->findChild<QObject*>("trackCoverNeighbor");
        QVERIFY(neighbor);
        const auto shown = [&]() { return neighbor->property("shownSource").toString(); };
        const auto turn = [&](int to, const QString& own, const QString& other) {
            QVERIFY(panel->setProperty("_swipeTo", to));
            QVERIFY(panel->setProperty("_swipeX", -60.0 * to));
            QElapsedTimer watching;
            watching.start();
            while (!shown().endsWith(own) && watching.elapsed() < 3000) {
                QVERIFY2(!shown().endsWith(other), qPrintable(QStringLiteral("%1 in place of %2").arg(other, own)));
                QTest::qWait(5);
            }
            QVERIFY(shown().endsWith(own));
        };
        const QString next = QStringLiteral("/sNext");
        const QString previous = QStringLiteral("/sPrevious");
        // Left, then right; right, then left.
        turn(1, next, previous);
        turn(-1, previous, next);
        turn(1, next, previous);
        // Both ways one album: its cover comes back.
        auto* around = root->findChild<QObject*>(QStringLiteral("around"));
        QVERIFY(around);
        QVERIFY(around->setProperty("previousSeed", QStringLiteral("Next")));
        QVERIFY(panel->setProperty("_swipeTo", -1));
        QTRY_VERIFY(shown().endsWith(next));
    }

    void aThrownCoverWaitsForASlowTrack()
    {
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Item {
                id: root
                width: 400; height: 800
                property alias panel: thePanel
                QtObject {
                    id: now
                    property string title: "Old"
                    property string artist: ""
                    property string coverUrl: ""
                    property string backgroundSeed: "Old"
                    property bool hasTrack: true
                    property bool playing: true
                    property real positionMs: 0
                    property real durationMs: 1000
                    property real bufferedMs: -1
                    property int asked: 0
                    function next() { asked++ }
                    function previous() {}
                }
                property alias now: now
                QtObject {
                    id: around
                    property bool canGoNext: true
                    property bool canGoPrevious: false
                    property string nextCoverUrl: ""
                    property string nextSeed: "New"
                    property string previousCoverUrl: ""
                    property string previousSeed: ""
                }
                TrackPanel { id: thePanel; anchors.fill: parent; nowPlaying: now; neighbors: around }
            })", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* panel = root->property("panel").value<QObject*>();
        auto* now = root->property("now").value<QObject*>();
        QVERIFY(panel->setProperty("_swipeTo", 1));
        QVERIFY(panel->setProperty("_swipeX", -100.0));
        QVERIFY(QMetaObject::invokeMethod(panel, "_throw"));
        QTRY_VERIFY(panel->property("_handingOver").toBool());
        QCOMPARE(now->property("asked").toInt(), 1);

        // Longer than a cover ever gets: still waiting, not back on the old one.
        QTest::qWait(1800);
        QVERIFY(panel->property("_handingOver").toBool());
        QVERIFY(panel->property("_swipeX").toReal() != 0);

        QVERIFY(now->setProperty("title", QStringLiteral("New")));
        QVERIFY(now->setProperty("backgroundSeed", QStringLiteral("New")));
        QTRY_VERIFY_WITH_TIMEOUT(!panel->property("_handingOver").toBool(), 3000);
        QCOMPARE(panel->property("_swipeX").toReal(), 0.0);
    }

    // A cover's corners are the item's own radius whatever picture is under
    // them: also while one of the size before is stretched to the new one.
    void coverCornersAreTheItemsOwn()
    {
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 300; height: 300; visible: true; color: "lime"
                Cover { objectName: "cover"; width: 100; height: width; radius: 40; seed: "Road" }
            })", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* cover = window->findChild<QQuickItem*>("cover");
        QVERIFY(cover);
        const auto shown = [&](int side) {
            return cover->property("_showing").toBool() && !cover->property("changing").toBool()
                && cover->property("shownSide").toInt() == qRound(side * window->devicePixelRatio());
        };
        QTRY_VERIFY(shown(100));
        // How far down the diagonal from the corner the picture begins.
        const auto cut = [&] {
            const QImage grab = window->grabWindow();
            const qreal ratio = grab.devicePixelRatio();
            for (int i = 0; i < 100; ++i) {
                if (grab.pixelColor(qRound(i * ratio), qRound(i * ratio)) != QColor(0, 255, 0))
                    return i;
            }
            return 100;
        };
        if (window->rendererInterface()->graphicsApi() == QSGRendererInterface::Software) {
            QCOMPARE(cut(), 0); // there, and square
            return;
        }
        // 40 * (1 - 1 / sqrt(2)), about 12.
        const auto asRound40 = [](int at) { return at >= 10 && at <= 13; };
        QVERIFY2(asRound40(cut()), qPrintable(QString::number(cut())));
        cover->setWidth(200);
        const int stretched = cut();
        QCOMPARE(cover->property("shownSide").toInt(), qRound(100 * window->devicePixelRatio()));
        QVERIFY2(asRound40(stretched), qPrintable(QString::number(stretched)));
        QTRY_VERIFY(shown(200));
        QVERIFY2(asRound40(cut()), qPrintable(QString::number(cut())));
        // Another radius, the same picture.
        const QString source = cover->property("shownSource").toString();
        cover->setProperty("radius", 10);
        const int small = cut();
        QVERIFY2(small >= 2 && small <= 4, qPrintable(QString::number(small)));
        QCOMPARE(cover->property("shownSource").toString(), source);
    }

    // What's downloaded ahead, as on the desktop: a cell each, thinner if there
    // are more, one bar if there are many.
    void preloadCellsFitWhatsAhead()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            PreloadCells { width: implicitWidth; fractions: [] })", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* cells = qobject_cast<QQuickItem*>(root.get());
        const auto set = [&](int count, double fraction) {
            QVariantList list;
            for (int i = 0; i < count; ++i)
                list.append(fraction);
            QVERIFY(cells->setProperty("fractions", list));
        };
        QVERIFY(!cells->isVisible());
        QCOMPARE(cells->implicitWidth(), 0.0);
        set(3, 0.5);
        QCOMPARE(cells->property("shownCount").toInt(), 3);
        QVERIFY(cells->property("asCells").toBool());
        const qreal three = cells->implicitWidth();
        set(6, 0.5);
        const qreal most = cells->implicitWidth();
        QVERIFY(most > three);
        // However many, they take no more of the bar's width than this.
        set(7, 0.5);
        QVERIFY(cells->implicitWidth() <= most + 0.5);
        QVERIFY(cells->property("shownWidth").toReal() < cells->property("cellWidth").toReal());
        set(10, 0.5);
        QVERIFY(!cells->property("asCells").toBool());
        QVERIFY(!cells->property("asBar").toBool());
        QCOMPARE(cells->property("shownCount").toInt(), 10);
        QVERIFY(cells->implicitWidth() <= most + 0.5);
        set(50, 0.25);
        QVERIFY(cells->property("asBar").toBool());
        QCOMPARE(cells->property("shownCount").toInt(), 1);
        QVERIFY(cells->implicitWidth() <= most + 0.5);
        QVariant overall;
        QVERIFY(QMetaObject::invokeMethod(cells, "fractionOf", Q_RETURN_ARG(QVariant, overall), Q_ARG(QVariant, 0)));
        QCOMPARE(overall.toDouble(), 0.25);
    }

    // What plays is marked by bars that move, and they rest with the music.
    void thePlayingRowHasMovingBars()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Item {
                width: 100; height: 100
                property alias shown: bars.visible
                EqualizerBars { id: bars; objectName: "bars" }
            })", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* bars = root->findChild<QQuickItem*>("bars");
        QVERIFY(bars);
        auto* bar = bars->findChild<QQuickItem*>("bar2");
        QVERIFY(bar);
        const qreal first = bar->height();
        QVERIFY(first > 0);
        QTRY_VERIFY(!qFuzzyCompare(bar->height(), first));
        QVERIFY(bar->height() <= bars->height() + 0.5);
    }

    // The mini player in the light theme: its background comes in, and the
    // text on it can be read.
    void miniPlayerInTheLightTheme()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
        QVERIFY(theme->setProperty("dark", false));
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        // A bar over the bottom: the background goes under it, the rest not.
        QVERIFY(theme->setProperty("insetBottom", 40));
        QTRY_VERIFY(findItem(window->contentItem(), QStringLiteral("nowPlaying")) != nullptr);
        auto* mini = findItem(findItem(window->contentItem(), QStringLiteral("nowPlaying")), QStringLiteral("trackTitle"));
        QVERIFY(mini != nullptr);
        QTRY_VERIFY(mini->mapRectToScene(mini->boundingRect()).bottom() <= window->height() - 40);
        QTest::qWait(1500);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/mini-light.png"));
        {
            // The ripple sets out from where the bar was touched.
            auto* ripple = findItem(window->contentItem(), QStringLiteral("miniRipple"));
            QVERIFY(ripple);
            // The wave is the page's, the bar is what of it is uncovered.
            auto* surface = findItem(window->contentItem(), QStringLiteral("nowPlayingSurface"));
            QVERIFY(surface);
            const QRectF bar = surface->mapRectToScene(surface->boundingRect());
            const QPoint at(int(bar.left()) + 300, int(bar.top()) + 20);
            QTest::mousePress(window, Qt::LeftButton, { }, at);
            QTest::qWait(250);
            // Made with the touch.
            auto* shader = ripple->findChild<QQuickItem*>("rippleShader");
            QVERIFY(shader);
            const QPointF origin = shader->property("origin").toPointF();
            const QPointF expected = ripple->mapFromScene(QPointF(at));
            QVERIFY2(qAbs(origin.x() - expected.x()) < 2 && qAbs(origin.y() - expected.y()) < 2,
                qPrintable(QStringLiteral("origin %1,%2 not at the touch %3,%4")
                               .arg(origin.x()).arg(origin.y()).arg(expected.x()).arg(expected.y())));
            QTest::mouseRelease(window, Qt::LeftButton, { }, at);
        }
        QVERIFY(theme->setProperty("insetBottom", 0));
        QVERIFY(theme->setProperty("dark", true));
    }

    // On a phone the mini player stays over the other pages too, which keep
    // clear of it; set so, it's the main page's only.
    void miniPlayerOverEveryPage()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(theme && stack);
        QTRY_VERIFY(window->findChild<QQuickItem*>("nowPlaying") != nullptr);
        auto* mini = window->findChild<QQuickItem*>("nowPlaying");
        QTRY_VERIFY(mini->isVisible());

        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "settingsRequested"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QTRY_VERIFY(!stack->property("busy").toBool());
        auto* settings = window->findChild<QQuickItem*>("settings");
        QVERIFY(settings);
        QVERIFY(mini->isVisible());
        QCOMPARE(settings->property("bottomPadding").toReal(), theme->property("miniPlayerHeight").toReal());
        // Over the page, a tap on it still opens Now Playing.
        auto* sheet = window->findChild<QQuickItem*>("nowPlayingSheet");
        QVERIFY(sheet);
        QTest::mouseClick(window, Qt::LeftButton, { }, QPoint(200, 860 - 100));
        QTRY_COMPARE(sheet->property("progress").toReal(), 1.0);
        QVERIFY(QMetaObject::invokeMethod(sheet, "close"));
        QTRY_COMPARE(sheet->property("progress").toReal(), 0.0);

        // The setting is a page further.
        QVERIFY(QMetaObject::invokeMethod(findItem(settings, QStringLiteral("interfaceSettingsRow")), "clicked"));
        QTRY_COMPARE(stack->property("depth").toInt(), 3);
        QTRY_VERIFY(!stack->property("busy").toBool());
        auto* interfacePage = window->findChild<QQuickItem*>("interfaceSettings");
        QVERIFY(interfacePage);
        QCOMPARE(interfacePage->property("bottomPadding").toReal(), theme->property("miniPlayerHeight").toReal());

        // Off: gone from this page, the room with it, and back on the main one.
        auto* everywhere = window->findChild<QQuickItem*>("miniPlayerEverywhere");
        QVERIFY(everywhere);
        QVERIFY(QMetaObject::invokeMethod(everywhere, "toggled", Q_ARG(bool, false)));
        QTRY_VERIFY(!mini->isVisible());
        QCOMPARE(interfacePage->property("bottomPadding").toReal(), theme->property("insetBottom").toReal());
        QVERIFY(QMetaObject::invokeMethod(stack, "close"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QVERIFY(QMetaObject::invokeMethod(stack, "close"));
        QTRY_COMPARE(stack->property("depth").toInt(), 1);
        QTRY_VERIFY(mini->isVisible());
        // As it was, for the tests after.
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "settingsRequested"));
        QTRY_VERIFY(window->findChild<QQuickItem*>("settings") != nullptr);
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("settings")->findChild<QQuickItem*>("interfaceSettingsRow"), "clicked"));
        QTRY_VERIFY(window->findChild<QQuickItem*>("miniPlayerEverywhere") != nullptr);
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("miniPlayerEverywhere"), "toggled", Q_ARG(bool, true)));
    }

    // Every row of the settings list opens its page, and back is the list.
    void settingsRowsOpenTheirPages()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(360, 780);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(stack);
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "settingsRequested"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        auto* settings = window->findChild<QQuickItem*>("settings");
        QVERIFY(settings);

        const QStringList pages { "interface", "playback", "saving", "caching", "network", "battery", "privacy" };
        for (const QString& name : pages) {
            QTRY_VERIFY(!stack->property("busy").toBool());
            auto* row = findItem(settings, name + QStringLiteral("SettingsRow"));
            QVERIFY2(row != nullptr, qPrintable(name));
            QVERIFY(QMetaObject::invokeMethod(row, "clicked"));
            QTRY_COMPARE(stack->property("depth").toInt(), 3);
            QTRY_VERIFY2(window->findChild<QQuickItem*>(name + QStringLiteral("Settings")) != nullptr, qPrintable(name));
            // What a page is given: the groups read the backend and the platform.
            auto* page = window->findChild<QQuickItem*>(name + QStringLiteral("Settings"));
            QVERIFY2(page->property("backend").value<QObject*>() == &backend, qPrintable(name));
            QVERIFY2(page->property("platform").value<QObject*>() == &platform, qPrintable(name));
            QTRY_VERIFY(!stack->property("busy").toBool());
            QVERIFY(QMetaObject::invokeMethod(stack, "close"));
            QTRY_COMPARE(stack->property("depth").toInt(), 2);
            QTRY_VERIFY(window->findChild<QQuickItem*>(name + QStringLiteral("Settings")) == nullptr);
        }
    }

    // Scrolled down long content that then gets short (another source's
    // playlists): it's back in view, not scrolled past its end.
    void scrollAreaStaysWithinShorterContent()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            ScrollArea {
                width: 400; height: 600
                contentWidth: width
                contentHeight: 3000
            }
        )", QUrl());
        std::unique_ptr<QObject> area(component.create());
        QVERIFY2(area, qPrintable(component.errorString()));
        QVERIFY(area->setProperty("contentY", 2400));
        QVERIFY(area->setProperty("contentHeight", 400));
        QTRY_COMPARE(area->property("contentY").toReal(), 0.0);
        QVERIFY(area->setProperty("contentHeight", 3000));
        QVERIFY(area->setProperty("contentY", 2400));
        QVERIFY(area->setProperty("contentHeight", 1000));
        QTRY_COMPARE(area->property("contentY").toReal(), 400.0);
    }

    // The same seed gives the same picture, another seed another, opaque
    // edge to edge, at the size asked for.
    void auraDependsOnTheSeed()
    {
        Ui::AuraImageProvider provider;
        QSize size;
        const QImage first = provider.requestImage(QStringLiteral("sLiked"), &size, QSize(320, 180));
        QCOMPARE(size, QSize(320, 180));
        QCOMPARE(provider.requestImage(QStringLiteral("sLiked"), nullptr, QSize(320, 180)), first);
        QVERIFY(provider.requestImage(QStringLiteral("s%D0%92%D0%BE%D0%BB%D0%BD%D0%B0"), nullptr, QSize(320, 180)) != first);
        for (const QPoint corner : { QPoint(0, 0), QPoint(319, 0), QPoint(0, 179), QPoint(319, 179) })
            QCOMPARE(qAlpha(first.pixel(corner)), 255);
    }

    // A cover: the note until the picture is in, drawn at the size shown; a
    // change of size stretches what's there, and only once it's over is a new
    // picture asked for, with the old one on screen until that's in.
    void coverSwapsWithoutBlinking()
    {
        QTemporaryDir dir;
        QImage red(64, 64, QImage::Format_RGB32);
        red.fill(Qt::red);
        QVERIFY(red.save(dir.filePath("red.png")));
        QImage blue(64, 64, QImage::Format_RGB32);
        blue.fill(Qt::blue);
        QVERIFY(blue.save(dir.filePath("blue.png")));

        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 400; height: 400; visible: true
                Cover { objectName: "cover"; width: 100; height: width }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* cover = window->findChild<QQuickItem*>(QStringLiteral("cover"));
        QVERIFY(cover);
        QVERIFY(!cover->property("_showing").toBool());

        const QString redUrl = QUrl::fromLocalFile(dir.filePath("red.png")).toString();
        const QString blueUrl = QUrl::fromLocalFile(dir.filePath("blue.png")).toString();
        const auto shown = [&] { return QUrl::fromPercentEncoding(cover->property("shownSource").toString().toUtf8()); };

        cover->setProperty("source", redUrl);
        QTRY_VERIFY(shown().endsWith(redUrl));
        QTRY_VERIFY(cover->property("_showing").toBool());
        const QString first = shown();
        // Drawn at the size it's shown at, the radius for that.
        QCOMPARE(cover->property("_side").toInt(), 100);

        // Resizing: nothing new is asked for along the way.
        for (int width = 110; width <= 200; width += 10) {
            cover->setProperty("width", width);
            QTest::qWait(30);
            QCOMPARE(cover->property("_side").toInt(), 100);
            QVERIFY(cover->property("_showing").toBool());
        }
        QTRY_COMPARE(cover->property("_side").toInt(), 200);
        // Same picture, drawn anew at the new size, and it never left the screen.
        QTRY_COMPARE(cover->property("shownSide").toInt(), 200);
        for (int i = 0; i < 30; ++i) {
            QVERIFY(cover->property("_showing").toBool());
            QTest::qWait(20);
        }
        QCOMPARE(shown(), first);

        // Back to a size it has had, which the cache has at hand: it stays.
        cover->setProperty("width", 100);
        QTRY_COMPARE(cover->property("_side").toInt(), 100);
        QTRY_COMPARE(cover->property("shownSide").toInt(), 100);
        for (int i = 0; i < 30; ++i) {
            QVERIFY(cover->property("_showing").toBool());
            QTest::qWait(20);
        }
        cover->setProperty("width", 200);
        QTRY_COMPARE(cover->property("_side").toInt(), 200);
        for (int i = 0; i < 30; ++i) {
            QVERIFY(cover->property("_showing").toBool());
            QTest::qWait(20);
        }

        // Another cover: the old one stays until the new one has come.
        cover->setProperty("source", blueUrl);
        QVERIFY(cover->property("_showing").toBool());
        QTRY_VERIFY(shown().endsWith(blueUrl));
        QVERIFY(cover->property("_showing").toBool());
    }

    // A dialog comes up from lower and smaller, and leaves the same way before
    // it's gone.
    void confirmDialogAnimates()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import Cloudmus.Mobile
            ApplicationWindow {
                width: 400; height: 600; visible: true
                ConfirmDialog { objectName: "dialog" }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QObject* dialog = root->findChild<QObject*>(QStringLiteral("dialog"));
        QVERIFY(dialog);

        QMetaObject::invokeMethod(dialog, "ask", Q_ARG(QVariant, QStringLiteral("Delete?")),
            Q_ARG(QVariant, QString()), Q_ARG(QVariant, QStringLiteral("Delete")));
        QVERIFY(dialog->property("visible").toBool());
        QVERIFY(dialog->property("rise").toReal() > 0.5);
        QVERIFY(dialog->property("scale").toReal() < 1.0);
        QTRY_COMPARE(dialog->property("rise").toReal(), 0.0);
        QTRY_COMPARE(dialog->property("scale").toReal(), 1.0);
        QTRY_COMPARE(dialog->property("opacity").toReal(), 1.0);

        QMetaObject::invokeMethod(dialog, "close");
        // Still there, on its way out.
        QVERIFY(dialog->property("visible").toBool());
        QTRY_VERIFY(dialog->property("rise").toReal() > 0.0);
        QTRY_COMPARE(dialog->property("visible").toBool(), false);
    }

    // The hero's cover changes as on the desktop: the new one settling in from
    // larger, the old one on its way out; a new size of the same one just fades.
    void heroCoverZoomsOnChangeOnly()
    {
        QTemporaryDir dir;
        for (const char* name : { "red", "blue" }) {
            QImage image(64, 64, QImage::Format_RGB32);
            image.fill(QColor(QString::fromLatin1(name)));
            QVERIFY(image.save(dir.filePath(QStringLiteral("%1.png").arg(QString::fromLatin1(name)))));
        }
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 400; height: 400; visible: true
                Cover { objectName: "cover"; width: 100; height: width; zoomOnChange: true }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* cover = window->findChild<QQuickItem*>(QStringLiteral("cover"));
        QVERIFY(cover);
        const auto url = [&](const char* name) {
            return QUrl::fromLocalFile(dir.filePath(QStringLiteral("%1.png").arg(QString::fromLatin1(name)))).toString();
        };

        cover->setProperty("source", url("red"));
        QTRY_VERIFY(cover->property("_showing").toBool());
        QTRY_VERIFY(!cover->property("changing").toBool());

        // Another cover: it comes in larger, and settles.
        cover->setProperty("source", url("blue"));
        QTRY_VERIFY(cover->property("changing").toBool());
        QVERIFY(cover->property("enteringScale").toReal() > 1.0);
        QVERIFY(cover->property("_showing").toBool());
        QTRY_VERIFY(!cover->property("changing").toBool());
        QCOMPARE(cover->property("enteringScale").toReal(), 1.0);

        // The same cover at a new size: no zoom along the way.
        cover->setProperty("width", 180);
        QTRY_VERIFY_WITH_TIMEOUT(cover->property("changing").toBool(), 2000);
        while (cover->property("changing").toBool()) {
            QCOMPARE(cover->property("enteringScale").toReal(), 1.0);
            QTest::qWait(10);
        }
        QVERIFY(cover->property("_showing").toBool());
        QCOMPARE(cover->property("shownSide").toInt(), 180);
    }

    // However little a line has moved, the edge it has moved past shows no cut:
    // right at the edge there's nothing of it, and the fade is as wide as the move.
    void marqueeEdgeNeverShowsACut()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 240; height: 80; visible: true; color: "black"
                MarqueeText {
                    objectName: "line"; x: 20; y: 20; width: 200; color: "white"; font.pixelSize: 28
                    text: "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW"
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* line = window->findChild<QQuickItem*>(QStringLiteral("line"));
        QVERIFY(line);
        const qreal max = line->property("maxOffset").toReal();
        QVERIFY(max > 100);

        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        for (const qreal offset : { 0.0, 4.0, 60.0 }) {
            line->setProperty("phase", offset / max);
            QTest::qWait(100);
            QCOMPARE(line->property("leftFadeWidth").toReal(), qMin(offset, line->property("_fade").toReal()));
            const QImage image = window->grabWindow();
            if (!shots.isEmpty()) {
                QDir().mkpath(shots);
                image.scaled(image.size() * 3, Qt::KeepAspectRatio, Qt::FastTransformation)
                    .save(QStringLiteral("%1/edge-%2.png").arg(shots).arg(int(offset)));
            }
            // Where a mask can do it: the last column before the edge has nothing
            // of the line that has moved past it.
            if (offset > 0 && window->rendererInterface()->graphicsApi() != QSGRendererInterface::Software) {
                int brightest = 0;
                for (int y = 0; y < image.height(); ++y)
                    brightest = qMax(brightest, qGray(image.pixel(qRound(line->x() * image.devicePixelRatio()), y)));
                QVERIFY2(brightest < 64, qPrintable(QStringLiteral("%1 at the edge").arg(brightest)));
                // ...and well inside the fade, some of it is there: it fades, it
                // isn't cut further in.
                const qreal fade = line->property("leftFadeWidth").toReal();
                if (fade >= 20) {
                    const int inside = qRound((line->x() + fade * 0.85) * image.devicePixelRatio());
                    int seen = 0;
                    for (int x = inside - 3; x <= inside + 3; ++x) {
                        for (int y = 0; y < image.height(); ++y)
                            seen = qMax(seen, qGray(image.pixel(x, y)));
                    }
                    QVERIFY2(seen > 100, qPrintable(QStringLiteral("%1 inside the fade").arg(seen)));
                }
            }
        }
    }

    // Lines that don't fit go back and forth as one, however different their
    // lengths: at the same point of the way all the time, there and back; each
    // dissolving only at an edge with more cut off there. One that fits stays put.
    void longLinesMoveTogether()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 300; height: 120; visible: true; color: "midnightblue"
                TrackTitleBlock {
                    objectName: "block"; x: 20; y: 30; width: 200
                    titleColor: "white"; artistColor: "white"; pauseMs: 100; speed: 400; duration: 50
                    title: "Short"; artist: "Short too"
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* block = window->findChild<QQuickItem*>(QStringLiteral("block"));
        QVERIFY(block);
        // Children by the visual tree's way of finding: they're in a layer's item.
        const auto lineNamed = [&](const QString& name) {
            QQuickItem* found = nullptr;
            const std::function<void(QQuickItem*)> look = [&](QQuickItem* item) {
                if (item->objectName() == name)
                    found = item;
                for (QQuickItem* child : item->childItems())
                    look(child);
            };
            look(block);
            return found;
        };
        auto* title = lineNamed(QStringLiteral("incomingTitle"));
        auto* artist = lineNamed(QStringLiteral("incomingArtist"));
        QVERIFY(title && artist);
        const auto real = [](QQuickItem* item, const char* name) { return item->property(name).toReal(); };

        QVERIFY(!title->property("overflowing").toBool());
        QTest::qWait(300);
        QCOMPARE(block->property("scrollPhase").toReal(), 0.0);
        QCOMPARE(real(title, "leftFade"), 0.0);
        QCOMPARE(real(title, "rightFade"), 0.0);

        // Lengths far apart.
        block->setProperty("title", QStringLiteral("A very long title that certainly does not fit here at all, by a good way"));
        block->setProperty("artist", QStringLiteral("An artist whose name is rather too long to fit in here"));
        QTRY_VERIFY(title->property("overflowing").toBool());
        QTRY_VERIFY(artist->property("overflowing").toBool());
        QVERIFY(real(title, "maxOffset") > real(artist, "maxOffset") * 1.5);
        // At the start: only the right edges are cut off.
        QCOMPARE(real(title, "leftFade"), 0.0);
        QCOMPARE(real(title, "rightFade"), 1.0);

        // A little way along: already dissolving right down to nothing at the
        // edge, over as much as has gone past it.
        QTRY_VERIFY(real(title, "_offset") > 0);
        {
            const qreal offset = real(title, "_offset");
            QCOMPARE(real(title, "leftFadeWidth"), qMin(real(title, "_fade"), offset));
        }

        // Several rounds: never apart, with both reaching both ends together.
        int ends = 0, starts = 0;
        qreal last = 0;
        QElapsedTimer clock;
        clock.start();
        while ((ends < 3 || starts < 3) && clock.elapsed() < 20000) {
            const qreal phaseTitle = real(title, "_offset") / real(title, "maxOffset");
            const qreal phaseArtist = real(artist, "_offset") / real(artist, "maxOffset");
            QVERIFY2(qAbs(phaseTitle - phaseArtist) < 0.001,
                qPrintable(QStringLiteral("%1 and %2").arg(phaseTitle).arg(phaseArtist)));
            const qreal phase = block->property("scrollPhase").toReal();
            if (phase == 1.0 && last != 1.0) {
                ++ends;
                QCOMPARE(real(title, "rightFade"), 0.0);
                QCOMPARE(real(artist, "rightFade"), 0.0);
                QCOMPARE(real(title, "leftFade"), 1.0);
                QCOMPARE(real(artist, "leftFade"), 1.0);
            }
            if (phase == 0.0 && last != 0.0)
                ++starts;
            last = phase;
            QTest::qWait(5);
        }
        QVERIFY(ends >= 3 && starts >= 3);

        // Another track starts from the beginning; lines that fit stop it.
        block->setProperty("title", QStringLiteral("Another very long title that does not fit in here either, not at all"));
        QTRY_COMPARE(title->property("text").toString(), QStringLiteral("Another very long title that does not fit in here either, not at all"));
        block->setProperty("title", QStringLiteral("Short"));
        block->setProperty("artist", QStringLiteral("Short too"));
        QTRY_VERIFY(!title->property("overflowing").toBool());
        QTRY_COMPARE(block->property("scrollPhase").toReal(), 0.0);
    }

    // The title and artist as a block: nothing to wipe to the first time, then one
    // wipe for the two together, ending in the new text; a change along the way
    // goes straight on to the latest. The new text doesn't show before the front.
    void titleBlockWipes()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 500; height: 120; visible: true; color: "midnightblue"
                TrackTitleBlock {
                    objectName: "block"; x: 20; y: 30; width: 440
                    titleColor: "white"; artistColor: "white"
                    title: "First title"; artist: "First artist"
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* block = window->findChild<QQuickItem*>(QStringLiteral("block"));
        QVERIFY(block);
        QCOMPARE(block->property("currentTitle").toString(), QStringLiteral("First title"));
        QVERIFY(!block->property("wiping").toBool());
        // Long or short, the width is the layout's to give.
        QCOMPARE(block->implicitWidth(), 0.0);
        QTest::qWait(100);
        const QImage before = window->grabWindow();

        // The two change one after the other: one wipe, and at its first frame
        // the screen is still as it was.
        QSignalSpy wipingChanged(block, SIGNAL(wipingChanged()));
        block->setProperty("title", QStringLiteral("Second title"));
        block->setProperty("artist", QStringLiteral("Second artist"));
        QVERIFY(wipingChanged.wait(1000));
        const QImage first = window->grabWindow();
        if (const QString dir = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !dir.isEmpty()) {
            before.save(dir + QStringLiteral("/wipe-before.png"));
            first.save(dir + QStringLiteral("/wipe-first.png"));
        }
        int differ = 0;
        for (int y = 0; y < before.height(); ++y) {
            for (int x = 0; x < before.width(); ++x) {
                const QRgb a = before.pixel(x, y);
                const QRgb b = first.pixel(x, y);
                if (qAbs(qGray(a) - qGray(b)) > 48)
                    ++differ;
            }
        }
        QVERIFY2(differ < 20, qPrintable(QStringLiteral("%1 pixels changed").arg(differ)));
        QCOMPARE(block->property("currentTitle").toString(), QStringLiteral("Second title"));
        QCOMPARE(block->property("currentArtist").toString(), QStringLiteral("Second artist"));
        QTRY_VERIFY(!block->property("wiping").toBool());
        QCOMPARE(wipingChanged.count(), 2); // on and off: one wipe

        // A frame halfway, each way, to look at: the mask needs a GPU to show.
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty()) {
            QDir().mkpath(shots);
            block->setProperty("duration", 4000);
            for (const int direction : { 1, -1 }) {
                block->setProperty("direction", direction);
                block->setProperty("title", direction > 0 ? QStringLiteral("Forward going title") : QStringLiteral("Backward going title"));
                block->setProperty("artist", direction > 0 ? QStringLiteral("Forward artist") : QStringLiteral("Backward artist"));
                QTest::qWait(1600);
                window->grabWindow().save(QStringLiteral("%1/wipe-block-%2.png").arg(shots).arg(direction));
                QTRY_VERIFY_WITH_TIMEOUT(!block->property("wiping").toBool(), 6000);
            }
            block->setProperty("duration", 600);
            block->setProperty("direction", 1);
        }

        // A change along the way ends in the latest.
        block->setProperty("title", QStringLiteral("Third"));
        QTRY_VERIFY(block->property("wiping").toBool());
        block->setProperty("title", QStringLiteral("Fourth"));
        QTRY_COMPARE(block->property("currentTitle").toString(), QStringLiteral("Fourth"));
        QTRY_VERIFY(!block->property("wiping").toBool());

        // The same text again: nothing.
        block->setProperty("title", QStringLiteral("Fourth"));
        QTest::qWait(80);
        QVERIFY(!block->property("wiping").toBool());
    }

    // The hero's: its edges dissolve into the color given, its center is dark.
    void auraHeroHasEdgesAndAVignette()
    {
        Ui::AuraImageProvider provider;
        const QSize size(400, 400);
        const QImage plain = provider.requestImage(QStringLiteral("sLiked"), nullptr, size);
        const QImage hero = provider.requestImage(QStringLiteral("h102030/40/Liked"), nullptr, size);
        QCOMPARE(hero.size(), size);
        const auto brightness = [](const QImage& image, const QPoint& at) {
            return qGray(image.pixel(at));
        };
        QVERIFY(brightness(hero, QPoint(200, 200)) < brightness(plain, QPoint(200, 200)));
        // At the very edge about half of the fade's color, in the corner most of it.
        const QColor corner = hero.pixelColor(0, 0);
        QVERIFY(qAbs(corner.green() - 0x20) < 24);
        QCOMPARE(qAlpha(hero.pixel(200, 200)), 255);
    }

    // Square to the corners, for a real file and for generated art, whatever
    // shape the file is: rounding them is the item's business.
    void coversAreSquare()
    {
        Ui::CoverImageProvider provider;
        QTemporaryDir dir;
        QImage wide(200, 100, QImage::Format_RGB32);
        wide.fill(Qt::red);
        QVERIFY(wide.save(dir.filePath("wide.png")));
        const QString file = QString::fromLatin1(QUrl::toPercentEncoding(QUrl::fromLocalFile(dir.filePath("wide.png")).toString()));
        for (const QString& id : { QStringLiteral("f") + file, QStringLiteral("sLiked") }) {
            QSize size;
            const QImage image = provider.requestImage(id, &size, QSize(64, 64));
            QCOMPARE(size, QSize(64, 64));
            QCOMPARE(image.size(), QSize(64, 64));
            for (const QPoint at : { QPoint(0, 0), QPoint(63, 0), QPoint(0, 63), QPoint(63, 63), QPoint(32, 32) })
                QCOMPARE(qAlpha(image.pixel(at)), 255);
        }
        QVERIFY(provider.requestImage(QStringLiteral("ffile%3A%2F%2F%2Fnone.png"), nullptr, QSize(64, 64)).isNull());
    }

    // What the source says and what the user does reach the row's roles, and
    // through a replica: the fake's liked list comes with `liked` set.
    void likesReachTheRows()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        playFake(core);
        QAbstractItemModel* tracks = backend.tracks();
        QTRY_COMPARE(tracks->rowCount(), 2);
        const auto role = [&](int row, const QByteArray& name) {
            return tracks->data(tracks->index(row, 0), roleOf(*tracks, name));
        };
        QTRY_COMPARE(role(0, "trackId").toString(), QStringLiteral("t1"));
        QTRY_COMPARE(role(1, "trackId").toString(), QStringLiteral("t2"));
        // The restored playlist can carry feedback from an earlier test.
        const auto firstState = core.core().trackStates().state(QStringLiteral("fake"), QStringLiteral("t1"));
        Tests::await(core.nowPlaying().setTrackLiked(
            QStringLiteral("fake"), QStringLiteral("t2"), true, /*announce=*/false));
        QTRY_COMPARE(role(1, "liked").toBool(), true);
        QTRY_COMPARE(role(0, "liked").toBool(), firstState.liked.value_or(false));
        Tests::await(core.nowPlaying().setTrackDisliked(
            QStringLiteral("fake"), QStringLiteral("t1"), true, /*announce=*/false));
        QTRY_COMPARE(role(0, "disliked").toBool(), true);
        // Undone, for what the other tests start from.
        Tests::await(core.nowPlaying().setTrackLiked(
            QStringLiteral("fake"), QStringLiteral("t2"), false, /*announce=*/false));
        Tests::await(core.nowPlaying().setTrackDisliked(
            QStringLiteral("fake"), QStringLiteral("t1"), false, /*announce=*/false));
    }

    void searchScreen_data()
    {
        QTest::addColumn<bool>("split");
        QTest::newRow("local") << false;
        QTest::newRow("split") << true;
    }

    void searchScreen()
    {
        QFETCH(bool, split);
        const QString fast = QStringLiteral("search-fast");
        const QString slow = QStringLiteral("search-slow");
        Tests::installFakeBackendManifests({ { fast, QStringLiteral("Fast Search") },
            { slow, QStringLiteral("Slow Search"), 1400 } });
        Config::Settings settings;
        const QStringList disabled = settings.disabledSearchSources();
        settings.setDisabledSearchSources({});
        const auto restore = qScopeGuard([&] {
            settings.setDisabledSearchSources(disabled);
            Tests::installFakeBackendManifest();
        });
        QTemporaryDir dir;
        QImage icon(1, 1, QImage::Format_RGB32);
        icon.fill(Qt::black);
        const QString iconPath = dir.filePath("source.png");
        QVERIFY(icon.save(iconPath));
        const QString manifestPath = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
            + QStringLiteral("/cloudmus/backends.d/") + slow + QStringLiteral(".json");
        QFile manifest(manifestPath);
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        QJsonObject source = QJsonDocument::fromJson(manifest.readAll()).object();
        manifest.close();
        source.insert(QStringLiteral("icon"), iconPath);
        QVERIFY(manifest.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(manifest.write(QJsonDocument(source).toJson()) > 0);
        manifest.close();

        App::MobileCore core({ dir.filePath("core.ini") });
        std::unique_ptr<Remote::Host> host;
        std::unique_ptr<Ui::Backend> backend;
        if (split) {
            host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
            QVERIFY(host->listening());
            backend = std::make_unique<Ui::Backend>(dir.filePath("core.sock"));
        } else {
            backend = std::make_unique<Ui::Backend>(core);
        }
        QTRY_VERIFY(backend->ready());
        QObject* screen = backend->searchScreen();
        auto* sources = backend->searchSources();
        auto* artists = backend->searchArtists();
        auto* albums = backend->searchAlbums();
        auto* tracks = backend->searchTracks();
        QVERIFY(screen && sources && artists && albums && tracks);
        QTRY_COMPARE(sources->rowCount(), 2);
        QTRY_COMPARE(screen->property("showSources").toBool(), true);
        QCOMPARE(screen->property("state").toString(), QStringLiteral("noQuery"));
        QVERIFY(roleOf(*sources, "iconUrl") >= 0);
        QVERIFY(roleOf(*artists, "sourceIconUrl") >= 0);
        QVERIFY(roleOf(*albums, "sourceIconUrl") >= 0);

        QSignalSpy queryChanged(screen, SIGNAL(queryChanged()));
        QSignalSpy trackCountChanged(screen, SIGNAL(trackCountChanged()));
        QSignalSpy showSourcesChanged(screen, SIGNAL(showSourcesChanged()));
        QSignalSpy resets(tracks, &QAbstractItemModel::modelReset);
        QVERIFY(queryChanged.isValid() && trackCountChanged.isValid() && showSourcesChanged.isValid());
        QVERIFY(QMetaObject::invokeMethod(screen, "setQuery", Q_ARG(QString, QStringLiteral("  sea  "))));
        QTRY_COMPARE(screen->property("query").toString(), QStringLiteral("sea"));
        QTRY_COMPARE(screen->property("state").toString(), QStringLiteral("searching"));
        QTRY_COMPARE(tracks->rowCount(), 3);
        QTRY_COMPARE(screen->property("state").toString(), QStringLiteral("results"));
        QCOMPARE(screen->property("searching").toBool(), true);
        QTRY_COMPARE(tracks->index(0, 0).data(roleOf(*tracks, "sourceId")).toString(), fast);
        const int firstBatchResets = resets.size();
        QTRY_COMPARE(tracks->rowCount(), 6);
        QTRY_COMPARE(artists->rowCount(), 4);
        QTRY_COMPARE(albums->rowCount(), 2);
        QTRY_COMPARE(screen->property("searching").toBool(), false);
        QCOMPARE(resets.size(), firstBatchResets);
        QCOMPARE(screen->property("trackCount").toInt(), 6);
        QCOMPARE(screen->property("artistCount").toInt(), 4);
        QCOMPARE(screen->property("albumCount").toInt(), 2);
        QCOMPARE(trackCountChanged.size(), 2);
        QCOMPARE(queryChanged.size(), 1);
        QCOMPARE(showSourcesChanged.size(), 0);
        const auto role = [](const QAbstractItemModel& model, int row, const QByteArray& name) {
            return model.index(row, 0).data(roleOf(model, name));
        };
        QTRY_COMPARE(role(*artists, 0, "artistId").toString(), QStringLiteral("artist-1"));
        QTRY_COMPARE(role(*albums, 0, "playlistId").toString(), QStringLiteral("album-1"));
        QTRY_COMPARE(role(*albums, 0, "subtitle").toString(), QStringLiteral("The Artist · 2024"));
        QTRY_COMPARE(role(*artists, 2, "sourceIconUrl").toString(), QUrl::fromLocalFile(iconPath).toString());
        QTRY_COMPARE(role(*albums, 1, "sourceIconUrl").toString(), QUrl::fromLocalFile(iconPath).toString());
        QTRY_COMPARE(role(*tracks, 3, "sourceIconPath").toString(), iconPath);
        QTRY_COMPARE(role(*tracks, 3, "sourceId").toString(), slow);
        QVERIFY(QMetaObject::invokeMethod(screen, "setQuery", Q_ARG(QString, QStringLiteral("sea "))));
        QVERIFY(QMetaObject::invokeMethod(screen, "submit"));

        QVERIFY(QMetaObject::invokeMethod(screen, "openArtist", Q_ARG(int, 0), Q_ARG(int, 1)));
        QTRY_VERIFY(backend->artistScreenAt(1));
        QTRY_COMPARE(backend->artistScreenAt(1)->property("name").toString(), QStringLiteral("The Artist"));
        QVERIFY(QMetaObject::invokeMethod(screen, "openAlbum", Q_ARG(int, 0), Q_ARG(int, 2)));
        QTRY_VERIFY(backend->playlistScreenAt(2));
        QTRY_COMPARE(backend->playlistScreenAt(2)->property("title").toString(), QStringLiteral("The Album"));

        QCOMPARE(core.playlistScreens().artistAt(1).open().sourceId(), fast);
        QCOMPARE(core.playlistScreens().at(2).open().context().sourceId, fast);

        const auto context = core.activePlaylist().context();
        const int queueSize = core.activePlaylist().count();
        QTRY_VERIFY(!role(*tracks, 0, "trackId").toString().isEmpty());
        const QString chosen = role(*tracks, 0, "trackId").toString();
        QVERIFY(QMetaObject::invokeMethod(screen, "playRow", Q_ARG(int, 0)));
        QTRY_VERIFY(core.core().playback().hasCurrentTrack());
        QTRY_COMPARE(core.core().playback().currentTrack().id, chosen);
        QCOMPARE(core.core().playback().currentSourceId(), fast);
        QVERIFY(core.activePlaylist().context().sameAs(context));
        auto* activeTracks = backend->tracks();
        QVERIFY(activeTracks);
        QTRY_COMPARE(activeTracks->rowCount(), queueSize + 1);
        const int current = core.activePlaylist().currentRow();
        const auto& playback = core.core().playback();
        QTRY_COMPARE(role(*activeTracks, current, "uid").toULongLong(), playback.queue()[playback.currentIndex()].uid);
        QTRY_COMPARE(role(*activeTracks, current, "editable"), QVariant(false));
        QTRY_COMPARE(role(*activeTracks, current, "played"), QVariant(false));

        auto* track = backend->trackScreen();
        QVERIFY(QMetaObject::invokeMethod(track, "showSearchRow", Q_ARG(int, 4)));
        QTRY_COMPARE(track->property("title").toString(), QStringLiteral("search-slow-sea-2"));
        QVERIFY(QMetaObject::invokeMethod(screen, "setSourceEnabled", Q_ARG(QString, fast), Q_ARG(bool, false)));
        QTRY_COMPARE(tracks->rowCount(), 3);
        QTRY_COMPARE(screen->property("showSources").toBool(), false);
        QCOMPARE(showSourcesChanged.size(), 1);
        QTRY_COMPARE(artists->rowCount(), 2);
        QTRY_COMPARE(albums->rowCount(), 1);
        QTRY_COMPARE(role(*tracks, 1, "trackId").toString(), QStringLiteral("search-slow-sea-2"));
        QTRY_COMPARE(role(*artists, 0, "sourceIconUrl").toString(), QString());
        QTRY_COMPARE(role(*albums, 0, "sourceIconUrl").toString(), QString());
        QTRY_COMPARE(role(*tracks, 0, "sourceIconPath").toString(), QString());
        QVERIFY(QMetaObject::invokeMethod(track, "play"));
        QTRY_COMPARE(core.core().playback().currentSourceId(), slow);
        QCOMPARE(core.core().playback().currentTrack().id, QStringLiteral("search-slow-sea-2"));
        QVERIFY(core.activePlaylist().context().sameAs(context));
        QCOMPARE(core.core().playback().queue().size(), queueSize + 2);
        QCOMPARE(queryChanged.size(), 1);
        QCOMPARE(trackCountChanged.size(), 3);

        QVERIFY(QMetaObject::invokeMethod(screen, "setQuery", Q_ARG(QString, QStringLiteral("fail"))));
        QVERIFY(QMetaObject::invokeMethod(screen, "submit"));
        QTRY_COMPARE(screen->property("state").toString(), QStringLiteral("failed"));
        QCOMPARE(screen->property("failures").toStringList(), QStringList { QStringLiteral("Slow Search") });
        QVERIFY(QMetaObject::invokeMethod(screen, "setSourceEnabled", Q_ARG(QString, slow), Q_ARG(bool, false)));
        QVERIFY(QMetaObject::invokeMethod(screen, "retry"));
        QTRY_COMPARE(screen->property("state").toString(), QStringLiteral("searching"));
        QTRY_COMPARE(screen->property("state").toString(), QStringLiteral("failed"));
        QCOMPARE(screen->property("failures").toStringList(), QStringList { QStringLiteral("Slow Search") });

        QVERIFY(QMetaObject::invokeMethod(screen, "setQuery", Q_ARG(QString, QStringLiteral("nothing"))));
        QVERIFY(QMetaObject::invokeMethod(screen, "submit"));
        QTRY_COMPARE(screen->property("state").toString(), QStringLiteral("empty"));
        QCOMPARE(screen->property("trackCount").toInt(), 0);
        QVERIFY(screen->property("failures").toStringList().isEmpty());
        core.core().sourceManager().setEnabled(fast, false);
        core.core().sourceManager().setEnabled(slow, false);
        QTRY_COMPARE(screen->property("state").toString(), QStringLiteral("noSources"));
        QVERIFY(QMetaObject::invokeMethod(screen, "setQuery", Q_ARG(QString, QStringLiteral(" "))));
        QTRY_COMPARE(screen->property("state").toString(), QStringLiteral("noQuery"));
    }

    void artistAndAlbumScreensOverRemoteObjects()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY(backend.ready());
        const QString fake = QStringLiteral("fake");
        QTRY_COMPARE(core.core().sources().playlists(fake).size(), 2);

        QSignalSpy levels(&backend, &Ui::Backend::levelsRevisionChanged);
        QVERIFY(!backend.artistScreenAt(0));
        QTRY_VERIFY(backend.artistScreenAt(0));
        QVERIFY(levels.count() > 0);
        auto* artist = backend.artistScreenAt(0);
        // As the page has it, bound: read when its signal comes.
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQml
            QtObject {
                required property QtObject artist
                readonly property string caption: artist.captionLines.length > 0 ? artist.captionLines[0].text : ""
            }
        )", QUrl());
        std::unique_ptr<QObject> view(component.createWithInitialProperties(
            { { QStringLiteral("artist"), QVariant::fromValue(artist) } }));
        QVERIFY2(view, qPrintable(component.errorString()));
        QVERIFY(QMetaObject::invokeMethod(backend.playlistScreens(), "openArtist", Q_ARG(int, 0),
            Q_ARG(QString, fake), Q_ARG(QString, QStringLiteral("artist-1")),
            Q_ARG(QString, QStringLiteral("Track Artist"))));
        QTRY_COMPARE(artist->property("name").toString(), QStringLiteral("The Artist"));
        QTRY_COMPARE(view->property("caption").toString(), QStringLiteral("The Artist"));
        QTRY_COMPARE(artist->property("facts").toString(), QStringLiteral("Electronic · Norway · 100 listeners"));
        QTRY_COMPARE(artist->property("albumCount").toInt(), 1);
        QTRY_COMPARE(backend.artistAlbumsAt(0)->rowCount(), 1);
        QTRY_COMPARE(backend.artistSimilarAt(0)->rowCount(), 1);
        QTRY_COMPARE(backend.artistLinksAt(0)->rowCount(), 1);
        QTRY_COMPARE(backend.openTracksAt(0)->rowCount(), 2);

        backend.prepareLevel(1);
        QTRY_VERIFY(backend.playlistScreenAt(1));
        QVERIFY(QMetaObject::invokeMethod(backend.playlistScreens(), "openArtistAlbum", Q_ARG(int, 0),
            Q_ARG(QString, QStringLiteral("album-1")), Q_ARG(int, 1)));
        auto* album = backend.playlistScreenAt(1);
        QTRY_COMPARE(album->property("subtitle").toString(), QStringLiteral("The Artist · 2024"));
        QVERIFY(!album->property("isListed").toBool());
        QVERIFY(album->property("description").toString().isEmpty());
        QVERIFY(album->property("links").toList().isEmpty());
        QTRY_COMPARE(album->property("count").toInt(), 2);
        QTRY_COMPARE(backend.openTracksAt(1)->rowCount(), 2);
        auto* track = backend.trackScreen();
        QVERIFY(QMetaObject::invokeMethod(track, "showOpenRowAt", Q_ARG(int, 1), Q_ARG(int, 0)));
        QTRY_COMPARE(track->property("artistChoices").toList().size(), 1);
        QVERIFY(track->property("canOpenAlbum").toBool());
        QVERIFY(QMetaObject::invokeMethod(track, "openArtist", Q_ARG(int, 2),
            Q_ARG(QString, QStringLiteral("artist-1"))));
        QTRY_VERIFY(backend.artistScreenAt(2));
        QTRY_COMPARE(backend.artistScreenAt(2)->property("name").toString(), QStringLiteral("The Artist"));
        QCOMPARE(artist->property("name").toString(), QStringLiteral("The Artist"));
        QCOMPARE(album->property("title").toString(), QStringLiteral("The Album"));

        const int maxDepth = ViewModel::PlaylistScreens::kLevels;
        QVERIFY(backend.canOpen(maxDepth - 1));
        QVERIFY(!backend.canOpen(maxDepth));
        auto& screens = core.playlistScreens();
        screens.openSimilar(0, QStringLiteral("artist-2"), maxDepth - 1);
        QTRY_COMPARE(screens.artistAt(maxDepth - 1).name(), QStringLiteral("artist-2"));
        screens.openArtist(maxDepth, fake, QStringLiteral("artist-1"), QStringLiteral("Replaced"));
        screens.openArtistAlbum(0, QStringLiteral("album-1"), maxDepth);
        screens.close(maxDepth);
        QCOMPARE(screens.artistAt(maxDepth - 1).name(), QStringLiteral("artist-2"));
        QVERIFY(!backend.artistScreenAt(maxDepth));
        screens.close(maxDepth - 1);
        QVERIFY(screens.artistAt(maxDepth - 1).name().isEmpty());
    }

    // A playlist opened to look at, through a replica: its rows, the filter,
    // playing a filtered row plays the right track and makes it active; the
    // sheet picks a row, tells of it, and lists the user's playlists.
    void playlistAndTrackScreens()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(QStringLiteral("fake")) != nullptr
                && core.core().sources().playlists(QStringLiteral("fake")).size() == 2,
            10000);

        QObject* screen = backend.playlistScreen();
        QAbstractItemModel* rows = backend.openTracks();
        QMetaObject::invokeMethod(screen, "openPlaylist", Q_ARG(QString, QStringLiteral("fake")),
            Q_ARG(QString, QStringLiteral("p1")));
        QTRY_COMPARE(screen->property("title").toString(), QStringLiteral("First"));
        QTRY_COMPARE(rows->rowCount(), 2);

        QMetaObject::invokeMethod(screen, "setFilter", Q_ARG(QString, QStringLiteral("t2")));
        QTRY_COMPARE(rows->rowCount(), 1);
        QTRY_COMPARE(rows->data(rows->index(0, 0), roleOf(*rows, "trackId")).toString(), QStringLiteral("t2"));

        QObject* track = backend.trackScreen();
        QMetaObject::invokeMethod(track, "showOpenRow", Q_ARG(int, 0));
        QTRY_COMPARE(track->property("title").toString(), QStringLiteral("Track t2"));
        QTRY_COMPARE(track->property("sourceName").toString(), QStringLiteral("Fake Source"));
        QTRY_COMPARE(track->property("canPlay").toBool(), true);
        QMetaObject::invokeMethod(track, "loadPlaylists");
        QTRY_VERIFY(backend.trackPlaylists()->rowCount() > 0);

        QMetaObject::invokeMethod(screen, "playRow", Q_ARG(int, 0));
        QTRY_VERIFY(core.core().playback().hasCurrentTrack());
        QTRY_COMPARE(core.nowPlaying().track().id, QStringLiteral("t2"));
        QTRY_COMPARE(core.activePlaylist().context().playlist.id, QStringLiteral("p1"));
    }

    // A list's items dissolve at an edge only with more beyond it, and that
    // comes and goes with scrolling; a list that fits has none.
    void listsDissolveAtEdgesWithMoreBeyond()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 300; height: 400; visible: true; color: Theme.surface0
                ScrollList {
                    objectName: "long"
                    x: 0; width: 150; height: 400
                    model: 50
                    delegate: Rectangle { width: 150; height: 40; color: "red" }
                }
                ScrollList {
                    objectName: "short"
                    x: 150; width: 150; height: 400
                    model: 2
                    delegate: Rectangle { width: 150; height: 40; color: "red" }
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const auto opacity = [&](const char* list, const char* edge) {
            auto* view = window->findChild<QQuickItem*>(QString::fromLatin1(list));
            const QList<QQuickItem*> found = view->findChildren<QQuickItem*>(QString::fromLatin1(edge));
            return found.isEmpty() ? -1.0 : found.first()->opacity();
        };
        QTRY_COMPARE(opacity("long", "fadeBottom"), 1.0);
        QTRY_COMPARE(opacity("long", "fadeTop"), 0.0);
        QTRY_COMPARE(opacity("short", "fadeBottom"), 0.0);
        QTRY_COMPARE(opacity("short", "fadeTop"), 0.0);

        auto* view = window->findChild<QQuickItem*>(QStringLiteral("long"));
        view->setProperty("contentY", 200);
        QTRY_COMPARE(opacity("long", "fadeTop"), 1.0);
        QCOMPARE(opacity("long", "fadeBottom"), 1.0);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/edge-fades.png"));

        // Scrolled to the very end: nothing below any more.
        QMetaObject::invokeMethod(view, "positionViewAtEnd");
        QTRY_COMPARE(opacity("long", "fadeBottom"), 0.0);
        QCOMPARE(opacity("long", "fadeTop"), 1.0);
    }

    // Messages reach the views, in plain types; the Downloads screen through a
    // replica: off until asked for, a job's row while it's under way, cancelling it.
    // What's under a toast (the mini player's seek, the player's and the
    // cover's swipes) is offered the same press: none of them gets the finger.
    void aSwipeOnAToastStaysOnIt()
    {
        for (const bool full : { false, true }) {
            QueueScreen screen;
            screen.open(1);
            auto* window = screen.window;
            auto* page = findItem(window->contentItem(), QStringLiteral("nowPlaying"));
            auto* panel = findItem(window->contentItem(), QStringLiteral("trackPanel"));
            auto* sheet = window->findChild<QObject*>("nowPlayingSheet");
            auto* seek = window->findChild<QObject*>("miniSeekSwipe");
            auto* toasts = window->findChild<QQuickItem*>("appToast");
            QVERIFY(page && panel && sheet && seek && toasts);
            if (full) {
                QMetaObject::invokeMethod(page, "openRequested");
                QTRY_COMPARE(sheet->property("progress").toReal(), 1.0);
            }
            const qreal progress = sheet->property("progress").toReal();
            for (const QPoint by : { QPoint(0, -200), QPoint(0, 80), QPoint(200, 0) }) {
                // A new one each time: the last one's time runs on.
                screen.core.core().messages().error(QStringLiteral("Swipe me away"));
                QTRY_VERIFY(findItem(toasts, QStringLiteral("toastCard")) != nullptr);
                QPointer<QQuickItem> card = findItem(toasts, QStringLiteral("toastCard"));
                QTRY_COMPARE(card->parentItem()->opacity(), 1.0);
                const QPoint from
                    = card->mapToScene(QPointF(card->width() / 3, card->height() / 2)).toPoint();
                screen.press(from);
                // Step by step: a swipe beneath taking the finger over shows
                // only while it has it.
                for (int i = 1; i <= 5; ++i) {
                    screen.move(from + by * (i - 1) / 5, from + by * i / 5);
                    QCOMPARE(seek->property("axis").toInt(), 0);
                    QCOMPARE(panel->property("_swipeX").toReal(), 0.0);
                    QCOMPARE(sheet->property("progress").toReal(), progress);
                }
                // Still under the finger, however far it went.
                QVERIFY(card);
                screen.release(from + by);
                if (by.x() != 0)
                    QTRY_COMPARE(toasts->property("count").toInt(), 0);
                else
                    QTRY_COMPARE_WITH_TIMEOUT(toasts->property("count").toInt(), 0, 6000); // its time
            }
        }
    }
    void messagesAndDownloads()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        QSignalSpy messages(&backend, &Ui::Backend::message);
        QVERIFY(messages.isValid());
        core.core().messages().error(QStringLiteral("It broke"));
        // The fake source may have a word of its own in ahead of it.
        const auto ourMessage = [&messages]() {
            return std::find_if(messages.cbegin(), messages.cend(),
                [](const QList<QVariant>& message) { return message.at(1).toString() == QStringLiteral("It broke"); });
        };
        QTRY_VERIFY(ourMessage() != messages.cend());
        QCOMPARE(ourMessage()->at(0).toInt(), int(ViewModel::Messages::Kind::Error));

        QObject* screen = backend.downloadsScreen();
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(QStringLiteral("fake")) != nullptr
                && core.core().sourceManager().client(QStringLiteral("fake"))->available(),
            10000);
        QMetaObject::invokeMethod(screen, "setEnabled", Q_ARG(bool, false));
        QTRY_COMPARE(screen->property("enabled").toBool(), false);
        QMetaObject::invokeMethod(screen, "setEnabled", Q_ARG(bool, true));
        QTRY_COMPARE(screen->property("enabled").toBool(), true);
        QVERIFY(!screen->property("directory").toString().isEmpty());

        // The subfolders, as on the desktop: the shared setting.
        using Layout = Config::Settings::DownloadLayout;
        QMetaObject::invokeMethod(screen, "setLayout", Q_ARG(int, int(Layout::ByArtistAlbum)));
        QTRY_COMPARE(screen->property("layout").toInt(), int(Layout::ByArtistAlbum));
        QCOMPARE(core.core().settings().downloadLayout(), Layout::ByArtistAlbum);
        QMetaObject::invokeMethod(screen, "setLayout", Q_ARG(int, 42));
        QCOMPARE(core.core().settings().downloadLayout(), Layout::ByArtistAlbum);
        QMetaObject::invokeMethod(screen, "setLayout", Q_ARG(int, int(Layout::Flat)));
        QTRY_COMPARE(screen->property("layout").toInt(), int(Layout::Flat));

        // A job's row, with what's under way in a line and in the notice.
        // Never ends by itself, in the fake: see FakeBackend.
        QAbstractItemModel* rows = backend.downloads();
        Track slow;
        slow.id = QStringLiteral("slow");
        slow.title = QStringLiteral("Slow one");
        slow.durationMs = 1000;
        core.core().downloads().downloadTrack(QStringLiteral("fake"), slow);
        QTRY_COMPARE(rows->rowCount(), 1);
        QTRY_COMPARE(rows->data(rows->index(0, 0), roleOf(*rows, "title")).toString(), QStringLiteral("Slow one"));
        // (A replica's row is empty until fetched: wait for the real id.)
        QTRY_VERIFY(rows->data(rows->index(0, 0), roleOf(*rows, "jobId")).toInt() > 0);
        QCOMPARE(rows->data(rows->index(0, 0), roleOf(*rows, "isOver")).toBool(), false);
        QTRY_COMPARE(screen->property("active").toBool(), true);
        QTRY_COMPARE(screen->property("jobCount").toInt(), 1);
        QTRY_VERIFY(screen->property("summary").toString().contains(QStringLiteral("Slow one")));
        const ViewModel::DownloadsScreen::Notice notice = core.downloadsScreen().notice();
        QVERIFY(notice.shown && notice.ongoing);
        QCOMPARE(notice.title, QStringLiteral("Slow one"));

        // The open playlist, waiting behind it: the header says so, and asking
        // again doesn't queue it twice; its row on the Downloads page stops it.
        QObject* playlist = backend.playlistScreen();
        QTRY_COMPARE(core.core().sources().playlists(QStringLiteral("fake")).size(), 2);
        QMetaObject::invokeMethod(
            playlist, "openPlaylist", Q_ARG(QString, QStringLiteral("fake")), Q_ARG(QString, QStringLiteral("p1")));
        QTRY_COMPARE(playlist->property("canDownload").toBool(), true);
        QCOMPARE(playlist->property("downloading").toBool(), false);
        QMetaObject::invokeMethod(playlist, "downloadAll");
        QTRY_COMPARE(playlist->property("downloading").toBool(), true);
        QMetaObject::invokeMethod(playlist, "downloadAll");
        QTRY_COMPARE(rows->rowCount(), 2);
        QTRY_VERIFY(screen->property("summary").toString().contains(QStringLiteral("1 more waiting")));
        QTRY_VERIFY(rows->data(rows->index(1, 0), roleOf(*rows, "jobId")).toInt() > 0);
        QMetaObject::invokeMethod(
            screen, "cancel", Q_ARG(int, rows->data(rows->index(1, 0), roleOf(*rows, "jobId")).toInt()));
        QTRY_COMPARE(playlist->property("downloading").toBool(), false);
        QCOMPARE(core.core().downloads().jobs().size(), 2);
        QCOMPARE(core.core().downloads().jobs().last().state, ViewModel::Downloads::State::Cancelled);

        // The main screen's button is the playing playlist's.
        QObject* main = backend.mainScreen();
        QMetaObject::invokeMethod(playlist, "playAll");
        QTRY_COMPARE(core.activePlaylist().context().playlist.id, QStringLiteral("p1"));
        QTRY_COMPARE(main->property("canDownloadPlaylist").toBool(), true);
        QCOMPARE(main->property("playlistDownloading").toBool(), false);
        QMetaObject::invokeMethod(main, "downloadPlaylist");
        QTRY_COMPARE(main->property("playlistDownloading").toBool(), true);
        QTRY_COMPARE(rows->rowCount(), 3);

        // Cancelling the rest from the page, and clearing it.
        QMetaObject::invokeMethod(screen, "cancelAll");
        QTRY_COMPARE(screen->property("active").toBool(), false);
        QTRY_COMPARE(rows->data(rows->index(0, 0), roleOf(*rows, "isCancelled")).toBool(), true);
        QTRY_COMPARE(screen->property("canClear").toBool(), true);
        // All cancelled: nothing for the notification to tell.
        QVERIFY(!core.downloadsScreen().notice().shown);
        QMetaObject::invokeMethod(screen, "clearFinished");
        QTRY_COMPARE(rows->rowCount(), 0);
        QTRY_COMPARE(screen->property("jobCount").toInt(), 0);
        QMetaObject::invokeMethod(screen, "setEnabled", Q_ARG(bool, false));
        QTRY_COMPARE(core.core().downloads().isEnabled(), false);
    }

    // The main list's filter, through a replica: a filtered row plays and shows
    // the right track. And the queue's modes from the buttons' slots.
    void mainFilterAndPlayModes()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        playFake(core);
        QAbstractItemModel* tracks = backend.tracks();
        QTRY_COMPARE(tracks->rowCount(), 2);

        QMetaObject::invokeMethod(backend.mainScreen(), "setFilter", Q_ARG(QString, QStringLiteral("t2")));
        QTRY_COMPARE(tracks->rowCount(), 1);
        QTRY_COMPARE(tracks->data(tracks->index(0, 0), roleOf(*tracks, "trackId")).toString(), QStringLiteral("t2"));

        QObject* track = backend.trackScreen();
        QMetaObject::invokeMethod(track, "showActiveRow", Q_ARG(int, 0));
        QTRY_COMPARE(track->property("title").toString(), QStringLiteral("Track t2"));

        QMetaObject::invokeMethod(backend.mainScreen(), "playRow", Q_ARG(int, 0));
        QTRY_COMPARE(core.core().playback().currentIndex(), 1);
        QTRY_COMPARE(core.nowPlaying().track().id, QStringLiteral("t2"));

        QMetaObject::invokeMethod(backend.mainScreen(), "setFilter", Q_ARG(QString, QString()));
        QTRY_COMPARE(tracks->rowCount(), 2);

        QObject* now = backend.nowPlaying();
        const bool shuffle = core.nowPlaying().shuffle();
        QMetaObject::invokeMethod(now, "toggleShuffle");
        QTRY_COMPARE(core.nowPlaying().shuffle(), !shuffle);
        QTRY_COMPARE(now->property("shuffle").toBool(), !shuffle);
        QMetaObject::invokeMethod(now, "toggleShuffle");
        QTRY_COMPARE(core.nowPlaying().shuffle(), shuffle);

        const int repeat = core.nowPlaying().repeat();
        QMetaObject::invokeMethod(now, "cycleRepeat");
        QTRY_VERIFY(core.nowPlaying().repeat() != repeat);
        QTRY_COMPARE(now->property("repeat").toInt(), core.nowPlaying().repeat());
        core.nowPlaying().setRepeatMode(Playback::RepeatMode(repeat));
    }

    // A row tells a track on disk and a download under way, not otherwise.
    void trackRowShowsTheCache()
    {
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 420; height: 300; visible: true; color: Theme.surface0
                ListView {
                    anchors.fill: parent
                    model: ListModel {
                        ListElement { title: "Cached"; artist: "A"; durationMs: 1000; coverUrl: ""; isCurrent: false
                                      cached: true; downloadProgress: -1; liked: true; disliked: false; unavailable: false; playedAt: "" }
                        ListElement { title: "Fetching"; artist: "A"; durationMs: 1000; coverUrl: ""; isCurrent: false
                                      cached: false; downloadProgress: 0.4; liked: false; disliked: true; unavailable: false; playedAt: "" }
                        ListElement { title: "Neither"; artist: "A"; durationMs: 1000; coverUrl: ""; isCurrent: false
                                      cached: false; downloadProgress: -1; liked: false; disliked: false; unavailable: true; playedAt: "" }
                    }
                    delegate: TrackRow {}
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QTest::qWait(100);
        // By the visual tree: a delegate's QObject parent isn't the window.
        QList<QQuickItem*> marks;
        const std::function<void(QQuickItem*)> collect = [&](QQuickItem* item) {
            if (item->objectName() == QStringLiteral("cachedMark"))
                marks.append(item);
            for (QQuickItem* child : item->childItems())
                collect(child);
        };
        collect(window->contentItem());
        QCOMPARE(marks.size(), 3);
        const auto shown = [](const QList<QQuickItem*>& items) {
            return std::count_if(items.cbegin(), items.cend(), [](QQuickItem* item) { return item->isVisible(); });
        };
        QCOMPARE(shown(marks), 1);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty()) {
            QDir().mkpath(shots);
            window->grabWindow().save(shots + QStringLiteral("/track-row.png"));
        }
    }

    // A row taken by its grip goes where it's let go: up, down and across the
    // playing one. The list stays put, and no long press opens anything.
    void queueRowsAreDraggedByTheirGrips()
    {
        QueueScreen screen;
        screen.open(5);
        if (QTest::currentTestFailed())
            return;
        const QString current = screen.core.nowPlaying().track().id;
        QCOMPARE(screen.ids(), QStringList({ "t1", "t2", "a1", "a2", "a3", "a4", "a5" }));
        // The playing row has none: it can't be moved.
        QCOMPARE(screen.row(0)->property("grip").toBool(), false);
        QCOMPARE(screen.row(1)->property("grip").toBool(), true);

        // Up, held for longer than a long press on the way.
        QPoint from = screen.grip(4);
        const int step = int(screen.row(4)->height());
        screen.press(from);
        QTest::qWait(1000);
        QVERIFY(screen.dragging());
        screen.move(from, from - QPoint(0, 3 * step));
        QCOMPARE(screen.list->property("contentY").toReal(), 0.0);
        QVERIFY(!screen.window->findChild<QObject*>("trackSheet")->property("visible").toBool());
        auto* lifted = findItem(screen.window->contentItem(), QStringLiteral("draggedRow"));
        QVERIFY(lifted);
        // The others have parted for it.
        QTRY_COMPARE(screen.row(1)->mapToScene(QPointF()).y(), screen.row(0)->mapToScene(QPointF()).y() + 2 * step);
        screen.shot("queue-phone-dragging-dark");
        screen.release(from - QPoint(0, 3 * step));
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "a3", "t2", "a1", "a2", "a4", "a5" }));
        QTRY_VERIFY(!findItem(screen.window->contentItem(), QStringLiteral("draggedRow")));
        QTRY_COMPARE(screen.row(1)->property("title").toString(), QStringLiteral("Added 3"));
        QCOMPARE(screen.row(1)->opacity(), 1.0);

        // Down.
        screen.dragRow(1, 4);
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "t2", "a1", "a2", "a4", "a3", "a5" }));
        // To the very end, past the last row.
        QTRY_VERIFY(!screen.busy());
        screen.dragRow(2, 8);
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "t2", "a2", "a4", "a3", "a5", "a1" }));

        // Across the playing row: it has played then, and is faded.
        QTRY_VERIFY(!screen.busy());
        QCOMPARE(screen.row(3)->property("title").toString(), QStringLiteral("Added 4"));
        screen.dragRow(3, -3);
        QTRY_COMPARE(screen.ids(), QStringList({ "a4", "t1", "t2", "a2", "a3", "a5", "a1" }));
        QTRY_COMPARE(screen.row(0)->property("dimmed").toBool(), true);
        QCOMPARE(findItem(screen.row(0), QStringLiteral("rowTexts"))->opacity(), 0.5);
        QCOMPARE(findItem(screen.row(0), QStringLiteral("rowGrip"))->opacity(), 1.0);
        QCOMPARE(screen.row(1)->property("dimmed").toBool(), false);
        QCOMPARE(screen.core.nowPlaying().track().id, current);

        // The playing row's place at the right end is the row itself.
        const QPoint playing = screen.grip(1);
        screen.drag(playing, playing + QPoint(0, 2 * step));
        QTest::qWait(300);
        QCOMPARE(screen.ids().at(1), QStringLiteral("t1"));
        QVERIFY(!screen.dragging());
    }

    // Escape, and a list that changes under the finger.
    void aDragIsCancelledOrOutlivesTheListChanging()
    {
        QueueScreen screen;
        screen.open(5);
        if (QTest::currentTestFailed())
            return;
        const QStringList before = screen.ids();
        const int step = int(screen.row(1)->height());

        QPoint from = screen.grip(4);
        screen.press(from);
        screen.move(from, from - QPoint(0, 2 * step));
        QVERIFY(screen.dragging());
        QTest::keyClick(screen.window, Qt::Key_Escape);
        QVERIFY(!screen.dragging());
        screen.release(from - QPoint(0, 2 * step));
        QTRY_VERIFY(!findItem(screen.window->contentItem(), QStringLiteral("draggedRow")));
        QCOMPARE(screen.ids(), before);
        QCOMPARE(screen.row(4)->opacity(), 1.0);

        // Tracks come and go above and below: the same one is still held.
        from = screen.grip(4); // a3
        screen.press(from);
        screen.move(from, from + QPoint(0, step));
        screen.core.core().activePlaylist().removeFromQueue(screen.uid(1)); // t2
        Track late;
        late.id = QStringLiteral("late");
        late.title = QStringLiteral("Late");
        screen.core.core().activePlaylist().addToQueue(QStringLiteral("fake"), late);
        QTRY_COMPARE(screen.list->property("count").toInt(), 7);
        QTest::qWait(300);
        QVERIFY(screen.dragging());
        screen.move(from + QPoint(0, step), from - QPoint(0, 3 * step));
        screen.release(from - QPoint(0, 3 * step));
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "a3", "a1", "a2", "a4", "a5", "late" }));
        QTest::qWait(300);

        // It's removed meanwhile: nothing left to hold.
        from = screen.grip(3);
        screen.press(from);
        screen.move(from, from - QPoint(0, step));
        screen.core.core().activePlaylist().removeFromQueue(screen.uid(3));
        QTRY_VERIFY(!screen.dragging());
        screen.release(from - QPoint(0, step));
        QCOMPARE(screen.ids(), QStringList({ "t1", "a3", "a1", "a4", "a5", "late" }));
        QTest::qWait(300);

        // It starts playing: put back.
        from = screen.grip(3); // a4
        screen.press(from);
        screen.move(from, from + QPoint(0, step));
        screen.core.core().activePlaylist().playRow(3);
        QTRY_VERIFY(!screen.dragging());
        screen.release(from + QPoint(0, step));
        QTest::qWait(300);
        QCOMPARE(screen.ids(), QStringList({ "t1", "a3", "a1", "a4", "a5", "late" }));
    }

    // Near an edge the list scrolls by itself, the track playing meanwhile
    // doesn't take it away, and the row goes where it's got to.
    void aDragScrollsTheListAtItsEdges()
    {
        QueueScreen screen;
        screen.open(30);
        if (QTest::currentTestFailed())
            return;
        const QPoint from = screen.grip(2);
        const QPoint edge(from.x(), int(screen.list->mapToScene(QPointF(0, screen.list->height())).y()) - 8);
        screen.press(from);
        screen.move(from, edge);
        QTRY_VERIFY_WITH_TIMEOUT(screen.list->property("contentY").toReal() > 600, 5000);
        const QPoint middle(from.x(), 430);
        screen.move(edge, middle);
        const qreal at = screen.list->property("contentY").toReal();
        screen.core.core().activePlaylist().playRow(1);
        QTest::qWait(700);
        QCOMPARE(screen.list->property("contentY").toReal(), at);
        screen.release(middle);
        QTRY_VERIFY(screen.ids().indexOf(QStringLiteral("a1")) > 10);
        // The replica's news of it come later: the list stays where it is.
        QTRY_VERIFY(!screen.busy());
        QTest::qWait(300);
        QCOMPARE(screen.list->property("contentY").toReal(), at);
        const int row = int(screen.ids().indexOf(QStringLiteral("a1")));
        QVERIFY(screen.row(row));
        QTRY_COMPARE(screen.row(row)->property("title").toString(), QStringLiteral("Added 1"));
        QCOMPARE(screen.row(row)->opacity(), 1.0);
        // Nor do the rows it passed show one another's.
        for (int i = row - 3; i <= row + 3; ++i) {
            if (screen.row(i))
                QTRY_COMPARE(screen.row(i)->property("title").toString(),
                    screen.core.core().activePlaylist().entries().at(i).track.title);
        }
    }

    // What the view shows while it waits for the core, and what's done when no
    // answer comes, or a refusal.
    void aMoveNotAnsweredGoesBack()
    {
        QStandardItemModel model;
        model.setItemRoleNames({ { Qt::UserRole, "uid" }, { Qt::UserRole + 1, "editable" } });
        for (int i = 1; i <= 4; ++i) {
            auto* item = new QStandardItem;
            item->setData(i, Qt::UserRole);
            item->setData(i != 1, Qt::UserRole + 1);
            model.appendRow(item);
        }
        Ui::QueueDrag drag;
        drag.setModel(&model);
        QSignalSpy asked(&drag, &Ui::QueueDrag::moveRequested);
        QVERIFY(!drag.start(0)); // not to be moved
        QVERIFY(drag.start(3));
        drag.setTo(1);
        drag.release();
        QCOMPARE(asked.size(), 1);
        QCOMPARE(asked.last().at(0).toULongLong(), 4ULL);
        QCOMPARE(asked.last().at(1).toULongLong(), 2ULL);
        QCOMPARE(drag.state(), Ui::QueueDrag::Waiting);
        QCOMPARE(drag.to(), 1);
        QElapsedTimer waited;
        waited.start();
        QTRY_COMPARE_WITH_TIMEOUT(drag.state(), Ui::QueueDrag::Returning, 2000);
        QVERIFY(waited.elapsed() >= 900);
        QCOMPARE(drag.to(), 3);
        QTRY_COMPARE(drag.state(), Ui::QueueDrag::Idle);

        // Past the last row is the end of the queue.
        QVERIFY(drag.start(1));
        drag.setTo(10);
        drag.release();
        QCOMPARE(asked.last().at(1).toULongLong(), 0ULL);
        drag.refuse(2);
        QCOMPARE(drag.state(), Ui::QueueDrag::Returning);
        // Taken anew while it goes back.
        QVERIFY(drag.start(1));
        // Let go where it was: nothing asked.
        drag.release();
        QCOMPARE(asked.size(), 2);

        // The list made anew under the finger.
        QTRY_COMPARE(drag.state(), Ui::QueueDrag::Idle);
        QVERIFY(drag.start(2));
        model.clear();
        QCOMPARE(drag.state(), Ui::QueueDrag::Idle);
    }

    // The track's sheet from the main list moves and removes the entry itself.
    void theTrackSheetEditsTheQueue()
    {
        QueueScreen screen;
        screen.open(3);
        if (QTest::currentTestFailed())
            return;
        QObject* track = screen.backend.trackScreen();
        const auto show = [&](int row, const char* title) {
            QMetaObject::invokeMethod(track, "showActiveRow", Q_ARG(int, row));
            QTRY_COMPARE(track->property("title").toString(), QString::fromLatin1(title));
        };
        const auto can = [&](const char* name) { return track->property(name).toBool(); };

        // The playing one: it stays.
        show(0, "Track t1");
        QTRY_VERIFY(!can("canPlayNext") && !can("canAddToEnd") && !can("canRemoveFromQueue"));
        // The next one already.
        show(1, "Track t2");
        QTRY_VERIFY(!can("canPlayNext") && can("canAddToEnd") && can("canRemoveFromQueue"));

        // In the sheet itself.
        auto* sheet = screen.window->findChild<QObject*>("trackSheet");
        show(3, "Added 2");
        QVERIFY(QMetaObject::invokeMethod(sheet, "open"));
        QTRY_VERIFY(sheet->property("opened").toBool());
        auto* next = sheet->findChild<QQuickItem*>("playNext");
        auto* remove = sheet->findChild<QQuickItem*>("removeFromQueue");
        auto* last = sheet->findChild<QQuickItem*>("addToEnd");
        QVERIFY(next && remove && last);
        QTRY_VERIFY(next->isVisible() && remove->isVisible() && last->isVisible());
        QCOMPARE(last->property("text").toString(), QStringLiteral("Add to the end"));
        screen.shot("queue-phone-sheet-dark");
        QVERIFY(QMetaObject::invokeMethod(next, "clicked"));
        // Moved, not added again.
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "a2", "t2", "a1", "a3" }));
        QTRY_VERIFY(!sheet->property("visible").toBool());

        show(1, "Added 2");
        QMetaObject::invokeMethod(track, "addToQueue");
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "t2", "a1", "a3", "a2" }));
        show(2, "Added 1");
        QMetaObject::invokeMethod(track, "removeFromQueue");
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "t2", "a3", "a2" }));

        // Shown, and the list changes before it's asked: by the entry, not the row.
        show(2, "Added 3");
        screen.core.core().activePlaylist().moveInQueue(screen.uid(3), screen.uid(1));
        QMetaObject::invokeMethod(track, "removeFromQueue");
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "a2", "t2" }));
        // Gone: nothing to remove, and it can be queued as any track.
        QTRY_VERIFY(!can("canRemoveFromQueue") && can("canPlayNext") && can("canAddToEnd"));
        QMetaObject::invokeMethod(track, "playNext");
        QTRY_COMPARE(screen.ids(), QStringList({ "t1", "a3", "a2", "t2" }));
    }

    // Away from the playing row a button takes back to it; a filter takes the
    // grips and, hiding the row, the button.
    void theRoundButtonGoesToTheCurrentTrack()
    {
        QueueScreen screen;
        screen.open(30);
        if (QTest::currentTestFailed())
            return;
        auto* button = screen.button();
        QVERIFY(button);
        QVERIFY(!button->isVisible());
        const qreal step = screen.row(0)->height();
        const auto contentY = [&] { return screen.list->property("contentY").toReal(); };

        // Half of the row is enough to be seen; less isn't.
        screen.list->setProperty("contentY", step * 0.4);
        QTest::qWait(250);
        QVERIFY(!button->isVisible());
        screen.list->setProperty("contentY", step * 8);
        QTRY_COMPARE(button->opacity(), 1.0);
        auto* arrow = findItem(button, QStringLiteral("arrow"));
        QVERIFY(arrow);
        QCOMPARE(arrow->property("name").toString(), QStringLiteral("arrow_upward"));
        // In the corner, above the mini player.
        const QRectF at = button->mapRectToScene(button->boundingRect());
        const qreal bottom = screen.list->mapToScene(QPointF(0, screen.list->height())).y();
        QCOMPARE(at.right(), 420.0 - 16);
        QCOMPARE(at.bottom(), bottom - 16);
        QVERIFY(bottom < 860 - 100);
        screen.shot("queue-phone-button-dark");

        // The list goes on past the button at its end.
        // As far as a finger scrolls it.
        screen.list->setProperty("contentY", screen.list->property("originY").toReal()
                + screen.list->property("contentHeight").toReal() + screen.list->property("bottomMargin").toReal()
                - screen.list->height());
        QTRY_VERIFY(screen.row(31));
        QTRY_VERIFY(screen.row(31)->mapRectToScene(screen.row(31)->boundingRect()).bottom() <= at.top() + 1);

        // Pressed, by a finger: the row comes to the middle, and the button goes.
        const QPoint middle = button->mapRectToScene(button->boundingRect()).center().toPoint();
        screen.press(middle);
        screen.release(middle);
        QTRY_COMPARE(contentY(), 0.0);
        QTRY_VERIFY(!button->isVisible());

        // Below what's in view.
        screen.core.core().activePlaylist().playRow(20);
        QTRY_VERIFY(screen.row(20) && screen.row(20)->property("isCurrent").toBool());
        QTest::qWait(700);
        screen.list->setProperty("contentY", 0.0);
        QTRY_COMPARE(button->opacity(), 1.0);
        QCOMPARE(arrow->property("name").toString(), QStringLiteral("arrow_downward"));
        screen.shot("queue-phone-played-dark");

        // Not while a row is held.
        const QPoint grip = screen.grip(2);
        screen.press(grip);
        screen.move(grip, grip + QPoint(0, 30));
        QTRY_VERIFY(!button->isVisible());
        QTest::keyClick(screen.window, Qt::Key_Escape);
        screen.release(grip + QPoint(0, 30));
        QTRY_VERIFY(button->isVisible());

        // Filtered: no grips; the row not matching, no button either.
        QMetaObject::invokeMethod(findItem(screen.window->contentItem(), QStringLiteral("filterButton")), "clicked");
        auto* filter = screen.window->findChild<QQuickItem*>("mainFilter");
        filter->setProperty("text", QStringLiteral("Added 2")); // the playing one is a19
        QTRY_COMPARE(screen.list->property("count").toInt(), 11);
        QTRY_VERIFY(screen.row(0) && !screen.row(0)->property("grip").toBool());
        QVERIFY(!findItem(screen.row(0), QStringLiteral("rowGrip"))->isVisible());
        QTRY_VERIFY(!button->isVisible());
        filter->setProperty("text", QString());
        QTRY_VERIFY(button->isVisible());
    }

    // The app is closed with a filter typed, and the core plays on: the next
    // window has no filter, so its list is whole.
    void aNewWindowDropsTheLastOnesFilter()
    {
        QueueScreen screen;
        screen.core.mainScreen().setFilter(QStringLiteral("Added 2"));
        screen.open(10); // waits for all the rows
        if (QTest::currentTestFailed())
            return;
        QVERIFY(!screen.window->findChild<QQuickItem*>("mainFilter")->isVisible());
    }

    // A head unit: the button over the list's right side, and over the covers
    // when the list is narrowed to them, where there are no grips.
    void theHeadUnitsListIsEditedAndNarrowed()
    {
        QueueScreen screen;
        QSettings().setValue(QStringLiteral("ui/screenExpanded"), false);
        const auto restore = qScopeGuard([] { QSettings().remove(QStringLiteral("ui/screenExpanded")); });
        screen.open(30, QSize(1280, 600));
        if (QTest::currentTestFailed())
            return;
        screen.core.core().activePlaylist().playRow(3);
        QTRY_VERIFY(screen.row(3) && screen.row(3)->property("isCurrent").toBool());
        QTest::qWait(700);
        QTRY_VERIFY(screen.row(5)->property("grip").toBool());
        const qreal step = screen.row(0)->height();
        screen.list->setProperty("contentY", step * 12);
        auto* button = screen.button();
        QTRY_COMPARE(button->opacity(), 1.0);
        screen.shot("queue-headunit-button-dark");
        const QPoint grip = screen.grip(14);
        screen.press(grip);
        screen.move(grip, grip + QPoint(0, int(step * 2)));
        screen.shot("queue-headunit-dragging-dark");
        screen.release(grip + QPoint(0, int(step * 2)));
        QTRY_COMPARE(screen.ids().indexOf(QStringLiteral("a13")), 16);

        QTest::qWait(300);
        QMetaObject::invokeMethod(screen.window->findChild<QQuickItem*>("screenModeToggle"), "clicked");
        auto* page = screen.window->findChild<QQuickItem*>("playlist");
        QTRY_COMPARE(page->property("screenProgress").toReal(), 1.0);
        // (Playback going on may have brought the list to its row meanwhile.)
        screen.list->setProperty("contentY", step * 12);
        QTest::qWait(300);
        QTRY_VERIFY(screen.row(14) && !screen.row(14)->property("grip").toBool());
        QTRY_VERIFY(button->isVisible());
        // In the middle of the covers, within them.
        auto* covers = screen.list->parentItem();
        const QRectF column = covers->mapRectToScene(covers->boundingRect());
        const QRectF at = button->mapRectToScene(button->boundingRect());
        QVERIFY2(qAbs(at.center().x() - column.center().x()) <= 1,
            qPrintable(QStringLiteral("%1 %2").arg(at.center().x()).arg(column.center().x())));
        QVERIFY(at.left() >= column.left() && at.right() <= column.right());
        screen.shot("queue-headunit-covers-dark");
    }

    // The same pages in the light theme, for a look (CLOUDMUS_MOBILE_SHOTS).
    void queueEditingShotsInTheLightTheme()
    {
        if (qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS").isEmpty())
            QSKIP("screenshots only");
        for (const QSize size : { QSize(420, 860), QSize(1280, 600) }) {
            QueueScreen screen;
            QSettings().setValue(QStringLiteral("ui/colorScheme"), QStringLiteral("light"));
            const auto restore = qScopeGuard([] { QSettings().remove(QStringLiteral("ui/colorScheme")); });
            screen.open(30, size);
            if (QTest::currentTestFailed())
                return;
            const bool phone = size.width() < size.height();
            screen.core.core().activePlaylist().playRow(14);
            QTRY_VERIFY(screen.row(14) && screen.row(14)->property("isCurrent").toBool());
            QTest::qWait(900);
            // Played rows in view, the playing one below them.
            const qreal step = screen.row(14)->height();
            screen.list->setProperty("contentY", step * 3);
            QTRY_VERIFY(screen.row(5) && screen.row(5)->property("grip").toBool());
            screen.shot(phone ? "queue-phone-button-light" : "queue-headunit-button-light");
            const QPoint grip = screen.grip(4);
            const QPoint to = grip + QPoint(0, int(step * 1.6));
            screen.press(grip);
            screen.move(grip, to);
            screen.shot(phone ? "queue-phone-dragging-light" : "queue-headunit-dragging-light");
            screen.release(to);
        }
    }

    void logModelReadsAndFilters()
    {
        QTemporaryDir dir;
        writeLog(dir.filePath("playback-1.log"),
            "2026-10-31 12:00:00.100 [   10.000] playback/main I Startup: core ready\n"
            "2026-10-31 12:00:00.300 [   10.200] playback/main E Engine: failed\n"
            "    at line one\n");
        writeLog(dir.filePath("ui-1.log"), "2026-10-31 12:00:00.200 [   10.100] ui/main D qt: hello\n");

        Ui::LogModel model;
        model.setDirectory(dir.path());
        QTRY_COMPARE(model.rowCount(), 3); // read on a worker thread
        // Merged by time across the two files.
        QCOMPARE(model.data(model.index(1), Ui::LogModel::ProcessRole).toString(), QStringLiteral("ui"));
        QCOMPARE(
            model.data(model.index(2), Ui::LogModel::MessageRole).toString(), QStringLiteral("failed\nat line one"));

        model.setMinLevel("W");
        QCOMPARE(model.rowCount(), 1);
        model.setMinLevel("D");
        model.setProcess("playback");
        QCOMPARE(model.rowCount(), 2);
        model.setProcess("");
        model.setTag("Startup");
        QCOMPARE(model.rowCount(), 1);
        model.setTag("");

        // A new tail is picked up on the next poll.
        writeLog(dir.filePath("ui-1.log"), "2026-10-31 12:00:01.000 [   10.900] ui/main W qt: late\n");
        QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(), 4, 3000);
    }

    // The pages come up and switch over the real core;
    // CLOUDMUS_MOBILE_SHOTS=<dir> also saves each, at a phone's and a head
    // unit's size, to look at.
    // A phone turned on its side and back, with a track playing, the way the
    // sizes come on a real one.
    void turningThePhoneKeepsTheScreenAlive()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(411, 838);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        QTest::qWait(300);
        auto* page = window->findChild<QQuickItem*>("playlist");
        QVERIFY(page);
        for (int turn = 0; turn < 4; ++turn) {
            window->resize(914, 387);
            QTest::qWait(500);
            QVERIFY(page->property("wide").toBool());
            window->resize(411, 838);
            QTest::qWait(500);
            QVERIFY(!page->property("wide").toBool());
        }
    }

    // Turned back to a phone's portrait after the track changed on its side: Now
    // Playing's cover is made anew, and comes at its full size.
    void aCoverAfterTurningIsSharp()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(411, 838);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        const auto sharp = [&] {
            auto* nowPlaying = window->findChild<QQuickItem*>("nowPlaying");
            auto* picture = nowPlaying ? findItem(nowPlaying, QStringLiteral("trackCoverPicture")) : nullptr;
            if (!picture || !picture->property("_showing").toBool())
                return false;
            const int wanted = qRound(picture->width() * window->effectiveDevicePixelRatio());
            const int shown = picture->property("shownSide").toInt();
            qInfo() << "cover" << picture->width() << "shown at" << shown << "wanted" << wanted;
            return qAbs(shown - wanted) <= 3 && picture->width() > 200;
        };
        QTRY_VERIFY(sharp());
        window->resize(914, 387);
        QTest::qWait(500);
        const QString before = core.nowPlaying().title();
        core.activePlaylist().playRow(core.core().playback().currentIndex() == 0 ? 1 : 0);
        QTRY_VERIFY(core.nowPlaying().title() != before);
        QTest::qWait(500);
        window->resize(411, 838);
        QTest::qWait(1500);
        QVERIFY(sharp());
    }

    // A source that asked for a sign-in isn't started the next time: it shows,
    // asking for it, and comes up when opened. Once signed in, it starts again.
    void aSourceToSignInToWaitsUntilOpened()
    {
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        QTemporaryDir dir;
        const QString fake = QStringLiteral("fake");
        const QString settings = dir.filePath("core.ini");
        QSettings(settings, QSettings::IniFormat).setValue(QStringLiteral("unstartedSources"), QStringList { fake });
        {
            App::MobileCore core({ settings });
            QTest::qWait(300);
            QVERIFY(core.core().sourceManager().client(fake) == nullptr);
            QTRY_VERIFY(core.library().sourceRows().rowCount() >= 1);
            // Not running, and still called what it's called.
            QTRY_COMPARE(core.library().currentSourceName(), QStringLiteral("Fake Source"));
            QVERIFY(core.library().authNeeded());
            core.library().selectSource(fake);
            QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr
                    && core.core().sourceManager().client(fake)->available(),
                10000);
            QVERIFY(!core.core().sourceManager().isDeferred(fake));
            core.core().authStates().setAuthenticated(fake);
            QTRY_VERIFY(!QSettings(settings, QSettings::IniFormat)
                    .value(QStringLiteral("unstartedSources")).toStringList().contains(fake));
        }
        {
            App::MobileCore core({ settings });
            QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr, 10000);
        }
        qunsetenv("CLOUDMUS_FAKE_AUTH");
    }

    // The app was unloaded while the code a source showed was being confirmed
    // in a browser: while that code is good, the source starts at once to go
    // on with it. Once it's expired, the source waits as before.
    void aSourceSigningInStartsWhileItsCodeIsGood()
    {
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        QTemporaryDir dir;
        const QString fake = QStringLiteral("fake");
        const QString settings = dir.filePath("core.ini");
        const QString pendingKey = QStringLiteral("signInPendingUntil/") + fake;
        {
            QSettings store(settings, QSettings::IniFormat);
            store.setValue(QStringLiteral("unstartedSources"), QStringList { fake });
            store.setValue(pendingKey, QDateTime::currentDateTimeUtc().addSecs(300));
        }
        {
            App::MobileCore core({ settings });
            QVERIFY(!core.core().sourceManager().isDeferred(fake));
            QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr
                    && core.core().sourceManager().client(fake)->available(),
                10000);
            // Its code again: the Library is on it.
            core.core().authStates().setPrompt(fake, { codeMethod(QStringLiteral("AB"), 200) });
            QTRY_COMPARE(core.library().currentSourceId(), fake);
            // Kept alive while it waits (Android's SignInService) only with its
            // sign-in on screen, until it's over.
            QVERIFY(core.signInNotice().title.isEmpty());
            core.library().watchSignIn(fake);
            QVERIFY(!core.signInNotice().title.isEmpty());
            core.library().watchSignIn(QString());
            QVERIFY(core.signInNotice().title.isEmpty());
            core.library().watchSignIn(fake);
            QVERIFY2(core.signInNotice().title.contains(QStringLiteral("Fake Source")), qPrintable(core.signInNotice().title));
            QVERIFY(core.signInNotice().text.contains(QStringLiteral("AB")));
            QSignalSpy over(&core, &App::MobileCore::signInNoticeChanged);
            core.core().authStates().setAuthenticated(fake);
            QCOMPARE(over.count(), 1);
            QVERIFY(core.signInNotice().title.isEmpty());
        }
        {
            QSettings store(settings, QSettings::IniFormat);
            store.setValue(QStringLiteral("unstartedSources"), QStringList { fake });
            store.setValue(pendingKey, QDateTime::currentDateTimeUtc().addSecs(-1));
        }
        {
            App::MobileCore core({ settings });
            QVERIFY(core.core().sourceManager().isDeferred(fake));
            QTRY_VERIFY(!QSettings(settings, QSettings::IniFormat).contains(pendingKey));
        }
        qunsetenv("CLOUDMUS_FAKE_AUTH");
    }

    // The processes wait; what's known of them doesn't.
    void backendsStartAfterTheirAnnouncement()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini"), 300, 0 });
        const QString fake = QStringLiteral("fake");
        QVERIFY(core.core().sourceManager().client(fake) == nullptr);
        QTRY_VERIFY(core.library().sourceRows().rowCount() >= 1);
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr, 5000);
    }

    // Turning the screen over moves things and scales them, a GPU's work and
    // next to nothing. What must not happen on the way is what costs on a head
    // unit: text and its shadow laid out and drawn anew, textures of masks made
    // anew, a picture decoded or generated.
    void turningTheScreenOverRedrawsNothingHeavy_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::newRow("headunit") << QSize(1920, 1080);
        QTest::newRow("phone-landscape") << QSize(820, 362);
    }

    void turningTheScreenOverRedrawsNothingHeavy()
    {
        QFETCH(QSize, size);
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(size);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        QTest::qWait(1200); // the first size settled, on everything

        auto* toggle = window->findChild<QQuickItem*>("screenModeToggle");
        auto* panel = window->findChild<QQuickItem*>("trackPanel");
        auto* title = window->findChild<QQuickItem*>("trackTitle");
        auto* picture = window->findChild<QQuickItem*>("trackCoverPicture");
        if (picture == nullptr)
            picture = window->findChild<QQuickItem*>("trackCover");
        auto* aura = window->findChild<QQuickItem*>("heroAura");
        auto* list = window->findChild<QQuickItem*>("mainList");
        QVERIFY(toggle && panel && title && picture && aura && list);

        QSignalSpy titleWidth(title, SIGNAL(widthChanged()));
        int titleWidthMidway = 0;
        connect(title, &QQuickItem::widthChanged, panel, [&] {
            const qreal p = panel->property("progress").toReal();
            if (p > 0.0 && p < 1.0)
                ++titleWidthMidway;
        });
        QSignalSpy titleFont(title, SIGNAL(titleSizeChanged()));
        QSignalSpy coverSize(picture, SIGNAL(widthChanged()));
        QSignalSpy coverPixels(picture, SIGNAL(_sideChanged()));
        QSignalSpy auraPixels(aura, SIGNAL(_pixelsChanged()));
        QSignalSpy listWidth(list, SIGNAL(widthChanged()));
        // The cover a swipe brings in: hidden, and its note's a picture to load anew
        // at each size.
        auto* neighbor = findItem(panel, QStringLiteral("trackCoverNeighbor"));
        QVERIFY(neighbor);
        QSignalSpy neighborWidth(neighbor, SIGNAL(widthChanged()));

        for (const qreal end : { 1.0, 0.0 }) {
            QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
            QTRY_COMPARE(panel->property("progress").toReal(), end);
            QTest::qWait(800); // what used to follow the end of the animation
        }
        qInfo().noquote() << QStringLiteral(
            "there and back: title width %1, title font %2, cover size %3, cover pixels %4, background pixels %5, "
            "list width %6").arg(titleWidth.size()).arg(titleFont.size()).arg(coverSize.size())
            .arg(coverPixels.size()).arg(auraPixels.size()).arg(listWidth.size());
        // Only at the ends for the title, which is laid out for where it arrives.
        QCOMPARE(titleWidthMidway, 0);
        QVERIFY(titleWidth.size() <= 6);
        QCOMPARE(titleFont.size(), 0); // it jumps otherwise, at the end of the way
        QCOMPARE(coverSize.size(), 0);
        QCOMPARE(coverPixels.size(), 0);
        QCOMPARE(auraPixels.size(), 0);
        QCOMPARE(listWidth.size(), 0);
        // At the ends as well: it was hundreds, one for each frame.
        QVERIFY(neighborWidth.size() <= 12);
    }

    // No network is a state to see, not an error.
    void offlineIsShownNotComplainedAbout()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1280, 720);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* badge = window->findChild<QQuickItem*>("offlineBadge");
        QVERIFY(badge);
        core.core().connectivity().reportReached(QStringLiteral("fake"));
        QVERIFY(!badge->isVisible());

        core.viewSession().show(1);
        QSignalSpy messages(&core.viewSession(), &ViewModel::ViewSession::message);
        core.core().connectivity().reportOffline(QStringLiteral("fake"));
        core.core().messages().offline(QStringLiteral("no network"));
        QTRY_VERIFY(badge->isVisible());
        QCOMPARE(messages.size(), 0);

        core.core().connectivity().reportReached(QStringLiteral("fake"));
        QTRY_VERIFY(!badge->isVisible());
    }

    // On the track's screen the bar has only the covers' width: what fades out
    // there (the offline badge, the update's and space's buttons) must narrow
    // away too, or it pushes the arrow back out past the edge and takes its taps.
    void theScreensArrowStaysWithTheBarsIcons()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1280, 720);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));

        core.core().connectivity().reportOffline(QStringLiteral("fake"));
        core.core().messages().offline(QStringLiteral("no network"));
        auto* badge = window->findChild<QQuickItem*>("offlineBadge");
        auto* toggle = window->findChild<QQuickItem*>("screenModeToggle");
        auto* panel = window->findChild<QQuickItem*>("trackPanel");
        QVERIFY(badge && toggle && panel);
        QTRY_VERIFY(badge->isVisible());

        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QTRY_COMPARE(panel->property("progress").toReal(), 1.0);
        const QRectF arrow = toggle->mapRectToScene(QRectF(0, 0, toggle->width(), toggle->height()));
        QVERIFY2(arrow.right() <= window->width() + 0.5,
                 qPrintable(QStringLiteral("arrow at %1..%2 of %3").arg(arrow.left()).arg(arrow.right())
                            .arg(window->width())));
        QVERIFY(!badge->isVisible());

        // A tap where it's drawn turns the screen back.
        QTest::mouseClick(window, Qt::LeftButton, {}, arrow.center().toPoint());
        QTRY_COMPARE(panel->property("progress").toReal(), 0.0);
    }

    // The holidays: the hat on the start screen drops onto the logo and is
    // tossed by its beats. For a look: CLOUDMUS_MOBILE_SHOTS.
    void theStartScreensHatHops_data()
    {
        QTest::addColumn<bool>("season");
        QTest::addColumn<bool>("dark");
        QTest::newRow("dark") << true << true;
        QTest::newRow("light") << true << false;
        QTest::newRow("out of season") << false << true;
    }
    void theStartScreensHatHops()
    {
        QFETCH(bool, season);
        QFETCH(bool, dark);
        qputenv("CLOUDMUS_HOLIDAY", season ? "1" : "0");
        const auto restore = qScopeGuard([]() { qputenv("CLOUDMUS_HOLIDAY", "0"); });
        QTemporaryDir dir;
        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        engine.setInitialProperties({ { "platform", QVariant::fromValue<QObject*>(&platform) }, { "dark", dark } });
        engine.loadData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                id: root
                property QtObject platform
                property bool dark
                width: 420; height: 700; visible: true
                Binding { target: Theme; property: "holidayMood"; value: true }
                Binding { target: Theme; property: "dark"; value: root.dark }
                StartSplash { objectName: "splash"; platform: root.platform }
            }
        )");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* splash = window->findChild<QQuickItem*>("splash");
        auto* hat = findItem(window->contentItem(), QStringLiteral("splashHat"));
        QVERIFY(splash && hat);
        QTRY_COMPARE(splash->property("_phase").toString(), QStringLiteral("pulse"));
        QCOMPARE(hat->isVisible(), season);
        if (!season)
            return;
        QTRY_COMPARE(splash->property("_hatHop").toReal(), 0.0); // it has landed
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        const auto shot = [&](const char* name) {
            if (!shots.isEmpty())
                window->grabWindow().save(
                    QStringLiteral("%1/%2-%3.png").arg(shots, QLatin1String(name), QLatin1String(QTest::currentDataTag())));
        };
        shot("hat-down");
        QTRY_VERIFY(splash->property("_hatHop").toReal() > 1);
        shot("hat-up");
        QTRY_COMPARE(splash->property("_hatHop").toReal(), 0.0);
    }

    // The holidays: a tap on the snow lying on the cover brings it down and
    // doesn't open the picture; the music is listened to only while it falls.
    void aTapOnTheSnowBringsItDown()
    {
        qputenv("CLOUDMUS_HOLIDAY", "1");
        auto& saver = Power::PowerSaver::instance();
        const auto restore = qScopeGuard([&]() {
            qputenv("CLOUDMUS_HOLIDAY", "0");
            saver.setMode(Power::PowerSaver::Mode::Auto);
        });
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate(); // it falls only in front
        QVERIFY(startScreenGone(window));
        QTRY_VERIFY(window->findChild<QQuickItem*>("nowPlaying") != nullptr);
        auto* page = window->findChild<QQuickItem*>("nowPlaying");
        auto* snow = page->findChild<Holiday::Snow*>("snow");
        QVERIFY(snow);
        // Not in the mini player.
        QVERIFY(!snow->shown());
        QVERIFY(!core.pulseScreen().watching());
        QVERIFY(QMetaObject::invokeMethod(page, "openRequested"));
        QTRY_COMPARE(page->property("progress").toReal(), 1.0);
        // The fake backend's track doesn't really play.
        snow->setPlaying(true);
        QTRY_VERIFY(snow->wantsBeats());
        QTRY_VERIFY(core.pulseScreen().watching());

        // Saving power there's a drift at once; back out of it, it stays.
        saver.setMode(Power::PowerSaver::Mode::On);
        QTRY_VERIFY(!core.pulseScreen().watching());
        saver.setMode(Power::PowerSaver::Mode::Off);
        QTRY_VERIFY(!snow->snowfall().drift().isEmpty());
        auto* layer = findItem(page, QStringLiteral("snowInFront"));
        auto* cover = findItem(page, QStringLiteral("trackCover"));
        QVERIFY(layer && cover);
        QTest::qWait(500); // the cover's breath
        const auto drift = snow->snowfall().drift();
        const auto& middle = drift.at(drift.size() / 2);
        const QPointF at = layer->mapToScene(QPointF(middle.x, middle.edge - 4));
        const QRectF coverAt = cover->mapRectToScene(cover->boundingRect());
        QVERIFY2(qAbs(at.y() - coverAt.top()) < 40, qPrintable(QStringLiteral("%1 %2").arg(at.y()).arg(coverAt.top())));
        // For a look: CLOUDMUS_MOBILE_SHOTS (with a GPU, or nothing is drawn).
        const auto shot = [&](const char* name, int waitMs) {
            if (const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !shots.isEmpty()) {
                QTest::qWait(waitMs);
                window->grabWindow().save(QStringLiteral("%1/%2.png").arg(shots, QLatin1String(name)));
            }
        };
        shot("snow", 2500);
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, at.toPoint());
        shot("snow-avalanche", 350);
        QTRY_VERIFY(!snow->hitsDrift(QPointF(middle.x, middle.edge - 4), 0));
        auto* viewer = page->findChild<QObject*>("trackCoverViewer");
        QVERIFY(viewer);
        QTest::qWait(300);
        QVERIFY(!viewer->property("opened").toBool());
    }

    // A phone on its side has no height for a cover above the title: it goes
    // beside it, clear of the source's button and of the text.
    void aLowPanelPutsTheCoverBesideTheTitle()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(720, 330);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        QTest::qWait(500);

        auto* panel = window->findChild<QQuickItem*>("trackPanel");
        auto* cover = window->findChild<QQuickItem*>("trackCover");
        auto* title = window->findChild<QQuickItem*>("trackTitle");
        auto* bar = window->findChild<QQuickItem*>("sourceBar");
        QVERIFY(panel && cover && title && bar);
        QVERIFY(panel->property("compact").toBool());
        const auto scene = [](QQuickItem* item) { return item->mapRectToScene(item->boundingRect()); };
        QVERIFY(cover->width() >= 60);
        QVERIFY2(!scene(cover).intersects(scene(bar)), "the cover runs into the source's button");
        QVERIFY2(!scene(cover).intersects(scene(title)), "the cover runs into the title");
        QVERIFY(scene(cover).bottom() <= scene(panel).bottom() + 1);
        // Shuffle and repeat are up in the source's row, and the title has their room.
        auto* shuffle = window->findChild<QQuickItem*>("shuffleButton");
        QVERIFY(shuffle && shuffle->isVisible());
        QVERIFY(!scene(shuffle).intersects(scene(bar)));
        QVERIFY(qAbs(scene(shuffle).center().y() - scene(bar).center().y()) <= 1);
        // The track's menu went up with them, to their right.
        auto* menu = window->findChild<QQuickItem*>("trackMenuButton");
        auto* repeat = window->findChild<QQuickItem*>("repeatButton");
        QVERIFY(menu && menu->isVisible() && repeat);
        QVERIFY(!scene(menu).intersects(scene(bar)));
        QVERIFY(!scene(menu).intersects(scene(title)));
        QVERIFY(qAbs(scene(menu).center().y() - scene(bar).center().y()) <= 1);
        QVERIFY(scene(menu).left() >= scene(repeat).right() - 1);
        QVERIFY(scene(title).width() >= 120);
        // The count went up to the list's title.
        QVERIFY(window->findChild<QQuickItem*>("playlistCount")->isVisible());
        QTRY_COMPARE(window->findChild<QQuickItem*>("playlistCount")->property("text").toString(), QStringLiteral("2"));
        auto* details = window->findChild<QQuickItem*>("trackDetails");
        QVERIFY(details);
        QVERIFY2(details->implicitWidth() <= panel->width(),
            qPrintable(QStringLiteral("the panel's content takes %1 of %2").arg(details->implicitWidth()).arg(panel->width())));
        // It didn't get here by itself: the mode changing sizes that decide the
        // mode froze the screen. To the track's screen and back, to the end.
        auto* toggle = window->findChild<QQuickItem*>("screenModeToggle");
        QVERIFY(toggle);
        const qreal normalSide = cover->width();
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QTRY_VERIFY(cover->width() > normalSide * 1.3);
        QTRY_COMPARE(panel->property("progress").toReal(), 1.0);
        QVERIFY(window->findChild<QQuickItem*>("shuffleButton")->isVisible());
        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QTRY_COMPARE(panel->property("progress").toReal(), 0.0);
        QTRY_COMPARE(cover->width(), normalSide);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/phone-landscape.png"));
    }

    // A source offering its browser first and a form: with no built-in browser
    // (not Android) it's the form, which keeps what's typed as the page
    // repaints, and submits it.
    void signingInByAFormKeepsWhatsTypedAndSubmitsIt()
    {
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        const QString fake = QStringLiteral("fake");
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr
                && core.core().sourceManager().client(fake)->available(),
            10000);
        qunsetenv("CLOUDMUS_FAKE_AUTH");

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(360, 780);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));

        AuthMethod browser;
        browser.kind = QStringLiteral("browser");
        browser.url = QStringLiteral("https://example.com/sign-in");
        browser.cookieUrls = QList<QString> { QStringLiteral("https://example.com") };
        browser.doneCookies = QList<QString> { QStringLiteral("session") };
        AuthMethod form;
        form.kind = QStringLiteral("form");
        form.message = QStringLiteral("Paste the <code>headers</code>");
        form.fields = QList<AuthField> { AuthField { QStringLiteral("password"), std::nullopt, true, std::nullopt } };

        core.library().selectSource(fake);
        core.core().authStates().setPrompt(fake, { browser, form });
        QCOMPARE(core.library().authKinds(), (QStringList { QStringLiteral("browser"), QStringLiteral("form") }));
        QCOMPARE(core.library().authFormMessage(), QStringLiteral("Paste the headers"));
        QVERIFY(core.library().authBrowser().contains(QStringLiteral("https://example.com/sign-in")));
        // The browser connects as the source does.
        const auto connection = [&core] {
            return QJsonDocument::fromJson(core.library().authBrowser().toUtf8())
                .object()
                .value(QStringLiteral("connection"))
                .toObject();
        };
        QCOMPARE(connection().value(QStringLiteral("mode")).toString(), QStringLiteral("system"));
        QVERIFY(!core.library().authBrowserNeedsProxy());
        // The config file outlives a test, and a run.
        const auto forget = qScopeGuard([&core, &fake] {
            core.core().settings().setProxies({ });
            core.core().settings().setSourceConnection(fake, QLatin1String(Config::Settings::kSystemConnection));
        });
        core.core().settings().setProxies({ { QStringLiteral("home"), QStringLiteral("Home"),
            Config::ProxyConfig::Type::Socks5, QStringLiteral("10.0.0.2"), 1080, QStringLiteral("me"),
            QStringLiteral("secret") } });
        core.core().settings().setSourceConnection(fake, QStringLiteral("home"));
        QVERIFY(core.library().authBrowserNeedsProxy());
        QCOMPARE(connection(),
            (QJsonObject { { QStringLiteral("mode"), QStringLiteral("proxy") },
                { QStringLiteral("type"), QStringLiteral("socks5") }, { QStringLiteral("host"), QStringLiteral("10.0.0.2") },
                { QStringLiteral("port"), 1080 }, { QStringLiteral("username"), QStringLiteral("me") },
                { QStringLiteral("password"), QStringLiteral("secret") } }));
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested"));
        // The form's inputs are a Repeater's: in the item tree, not the objects'.
        const auto input = [window] {
            QQuickItem* found = nullptr;
            forEachItem(window->contentItem(), [&found](QQuickItem* item) {
                if (item->objectName() == QStringLiteral("authField_password"))
                    found = item;
            });
            return found;
        };
        QTRY_VERIFY(input() != nullptr);
        auto* field = input();
        QTRY_VERIFY(field->isVisible());
        QVERIFY(!window->findChild<QQuickItem*>("signIn")->isVisible());
        // Only one way here: nothing to choose.
        QVERIFY(!window->findChild<QQuickItem*>("authRecommended")->isVisible());

        field->setProperty("text", QStringLiteral("nope"));
        // The page repainting (a cover arriving) leaves the input alone.
        core.core().authStates().setPrompt(fake, { browser, form });
        QTest::qWait(100);
        QCOMPARE(input(), field);
        QCOMPARE(field->property("text").toString(), QStringLiteral("nope"));
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/phone-signin-form.png"));

        QSignalSpy refused(&core.core().sourcePage(), &ViewModel::SourcePage::submitFailed);
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("authSubmit"), "clicked"));
        QTRY_COMPARE(refused.count(), 1);
        QCOMPARE(refused.first().at(1).toString(), QStringLiteral("wrong password"));
    }

    // With no way to sign in yet, the card asks for them by itself and shows
    // no button meanwhile; if asking brings none, it can be asked again.
    void signingInAsksForTheWaysByItself()
    {
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        const QString fake = QStringLiteral("fake");
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr
                && core.core().sourceManager().client(fake)->available(),
            10000);
        qunsetenv("CLOUDMUS_FAKE_AUTH");

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(360, 780);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));

        core.library().selectSource(fake);
        QVERIFY(!core.library().sourceStarting());
        core.core().authStates().setSignedOut(fake);
        QVERIFY(core.library().authPreparing());
        QVERIFY(core.library().watchedSignIn().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested"));
        // On screen while the Library is, and no longer.
        QTRY_COMPARE(core.library().watchedSignIn(), fake);
        // The fake says it's signed in, and sends no ways: nothing more is
        // coming.
        QTRY_VERIFY(!core.library().authPreparing());
        auto* button = window->findChild<QQuickItem*>("signIn");
        QTRY_VERIFY(button->isVisible());
        QCOMPARE(button->property("text").toString(), QStringLiteral("Try again"));
        QVERIFY(!window->findChild<QQuickItem*>("authPreparing")->isVisible());

        core.core().authStates().setPrompt(fake, { codeMethod(QStringLiteral("abc123")) });
        QTRY_VERIFY(!button->isVisible());
        QVERIFY(!window->findChild<QQuickItem*>("authPreparing")->isVisible());
        // Run out while on screen, it isn't asked again until come back to.
        QSignalSpy asking(&core.core().sourcePage(), &ViewModel::SourcePage::busyChanged);
        core.core().authStates().setExpired(fake);
        QTRY_VERIFY(button->isVisible());
        QTest::qWait(100);
        QCOMPARE(asking.count(), 0);
        // And nothing to refresh.
        QCOMPARE(window->findChild<QObject*>("refreshEntry")->property("available").toBool(), false);
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("library"), "closeRequested"));
        QTRY_VERIFY(core.library().watchedSignIn().isEmpty());
        QCOMPARE(asking.count(), 0);
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested"));
        QTRY_VERIFY(asking.count() > 0);
    }

    // With more than one way to carry out, they're offered, the source's
    // first one chosen; another can be picked.
    void signingInOffersTheWaysThereAre()
    {
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        const QString fake = QStringLiteral("fake");
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr
                && core.core().sourceManager().client(fake)->available(),
            10000);
        qunsetenv("CLOUDMUS_FAKE_AUTH");

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(360, 780);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));

        AuthMethod form;
        form.kind = QStringLiteral("form");
        form.fields = QList<AuthField> { AuthField { QStringLiteral("token"), std::nullopt, false, std::nullopt } };

        core.library().selectSource(fake);
        core.core().authStates().setPrompt(fake, { codeMethod(QStringLiteral("abc123")), form });
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested"));
        const auto find = [window](const QString& name) {
            QQuickItem* found = nullptr;
            forEachItem(window->contentItem(), [&](QQuickItem* item) {
                if (item->objectName() == name)
                    found = item;
            });
            return found;
        };
        QTRY_VERIFY(find(QStringLiteral("authWay_form")) != nullptr);
        QTRY_VERIFY(find(QStringLiteral("authWay_code"))->isVisible());
        QVERIFY(find(QStringLiteral("authWay_code"))->property("checked").toBool());
        QVERIFY(find(QStringLiteral("authWay_code"))->property("text").toString().startsWith(QChar(0x2605)));
        QVERIFY(find(QStringLiteral("authCode"))->isVisible());
        QVERIFY(!find(QStringLiteral("authSubmit"))->isVisible());

        QVERIFY(QMetaObject::invokeMethod(find(QStringLiteral("authWay_form")), "clicked"));
        QTRY_VERIFY(find(QStringLiteral("authSubmit"))->isVisible());
        QVERIFY(find(QStringLiteral("authField_token"))->isVisible());
        QVERIFY(!find(QStringLiteral("authCode"))->isVisible());
        QVERIFY(!find(QStringLiteral("authQr"))->isVisible());
        QTest::qWait(400);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/phone-signin-choice.png"));
    }

    // Signing in on a narrow screen: all of it fits, the code copies, and once
    // signed in there's a way out.
    void signingInFitsAPhoneAndCanBeUndone()
    {
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        const QString fake = QStringLiteral("fake");
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sourceManager().client(fake) != nullptr
                && core.core().sourceManager().client(fake)->available(),
            10000);
        qunsetenv("CLOUDMUS_FAKE_AUTH");

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        CountingQrProvider::draws = 0;
        CountingQrProvider::drawsOnUiThread = 0;
        engine.addImageProvider(QStringLiteral("qr"), new CountingQrProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(360, 780);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));

        core.library().selectSource(fake);
        core.core().authStates().setPrompt(fake, { codeMethod(QStringLiteral("abc123")) });
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested"));
        QTest::qWait(600);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/phone-signin.png"));

        for (const char* name : { "authLink", "authCode", "copyAuthCode", "authQr" }) {
            auto* item = window->findChild<QQuickItem*>(name);
            QVERIFY2(item != nullptr, name);
            QVERIFY2(item->isVisible(), name);
            const QRectF rect = item->mapRectToScene(item->boundingRect());
            QVERIFY2(rect.left() >= 0 && rect.right() <= window->width(), name);
        }
        QVERIFY(window->findChild<QQuickItem*>("authLink")->property("text").toString().contains(
            QStringLiteral("<a href=\"https://ya.ru/device\">")));
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("copyAuthCode"), "clicked"));
        QCOMPARE(QGuiApplication::clipboard()->text(), QStringLiteral("abc123"));
        QVERIFY(window->findChild<QQuickItem*>("copyAuthCode")->property("copied").toBool());

        // A tap takes the QR code over the whole screen, and another back.
        auto* qr = window->findChild<QQuickItem*>("authQr");
        auto* full = qr->findChild<QObject*>("qrFullScreen");
        QVERIFY(full);
        const QPoint onQr = qr->mapToScene(QPointF(qr->width() / 2, qr->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, { }, onQr);
        QTRY_VERIFY(full->property("opened").toBool());
        auto* large = full->findChild<QQuickItem*>("fullScreenImage");
        QVERIFY(large);
        QTRY_COMPARE(large->width(), window->width() - 32.0);
        QVERIFY(large->width() > qr->width());
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/phone-signin-qr.png"));
        QTest::mouseClick(window, Qt::LeftButton, { }, QPoint(10, 10));
        QTRY_VERIFY(!full->property("visible").toBool());
        // Drawn once for the page and the screen, never holding the UI up.
        QCOMPARE(CountingQrProvider::draws.load(), 1);
        QCOMPARE(CountingQrProvider::drawsOnUiThread.load(), 0);
        // Open again: signing in takes it away.
        QTest::mouseClick(window, Qt::LeftButton, { }, onQr);
        QTRY_VERIFY(full->property("opened").toBool());

        // Signing out is an entry of the menu in the title, there once signed in.
        auto* signOut = window->findChild<QQuickItem*>("signOut");
        QVERIFY(signOut);
        QVERIFY(!signOut->property("available").toBool());
        // Not signed in: what the source can do is listed; signed in, it isn't.
        QVERIFY(window->findChild<QQuickItem*>("capabilities")->isVisible());
        core.core().authStates().setAuthenticated(fake);
        QTRY_VERIFY(signOut->property("available").toBool());
        QTRY_VERIFY(!window->findChild<QQuickItem*>("capabilities")->isVisible());
        QTRY_VERIFY(!full->property("visible").toBool());
        // The menu: a tap beside it closes it and lands nowhere else.
        auto* menu = window->findChild<QObject*>("sourceMenu");
        QVERIFY(menu);
        {
            // Held as a finger holds it: the button shrinks, then grows back as the menu opens.
            const QPoint at = window->findChild<QQuickItem*>("sourceMenuButton")->mapToScene(QPointF(10, 10)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, { }, at);
            QTest::qWait(200);
            QTest::mouseRelease(window, Qt::LeftButton, { }, at);
        }
        // Its size is known from the first frame: a menu growing as it opens
        // shows as a jump. Signing out came while it was closed.
        QTRY_VERIFY(menu->property("visible").toBool());
        const qreal firstHeight = menu->property("height").toReal();
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(menu->property("height").toReal(), firstHeight);
        QCOMPARE(firstHeight, 3 * window->findChild<QQuickItem*>("signOut")->height()
                + menu->property("topPadding").toReal() + menu->property("bottomPadding").toReal());
        for (int frame = 0; frame < 6; ++frame) {
            if (!shots.isEmpty())
                window->grabWindow().save(shots + QStringLiteral("/menu-%1.png").arg(frame));
            QTest::qWait(60);
        }
        auto* refreshEntry = window->findChild<QQuickItem*>("refreshEntry");
        QVERIFY(refreshEntry->isVisible());
        QCOMPARE(refreshEntry->opacity(), 1.0);
        // Beside it, on the button under the overlay: it doesn't get the tap.
        QSignalSpy outside(window->findChild<QObject*>("sourceMenuButton"), SIGNAL(clicked()));
        QTest::mouseClick(window, Qt::LeftButton, { }, window->findChild<QQuickItem*>("sourceMenuButton")
            ->mapToScene(QPointF(10, 10)).toPoint());
        QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(outside.count(), 0);
        QTest::mouseClick(window, Qt::LeftButton, { }, window->findChild<QQuickItem*>("sourceMenuButton")
            ->mapToScene(QPointF(10, 10)).toPoint());
        QTRY_VERIFY(menu->property("opened").toBool());
        if (!shots.isEmpty()) {
            // The ripple, held: a finger down on an entry, then off it to cancel.
            const QPoint at = refreshEntry->mapToScene(QPointF(refreshEntry->width() * 0.3, refreshEntry->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, { }, at);
            int waited = 0;
            for (const int ms : { 120, 300, 700 }) {
                QTest::qWait(ms - waited);
                waited = ms;
                window->grabWindow().save(shots + QStringLiteral("/ripple-%1.png").arg(ms));
            }
            QTest::mouseRelease(window, Qt::LeftButton, { }, QPoint(5, window->height() - 5));
            QTRY_VERIFY(menu->property("opened").toBool());
        }
        {
            // The ripple's sizes follow the interface scale: at 1.5 the soft
            // edge and the grain are half again as large, and the menu still
            // lines up with its button.
            auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
            QVERIFY(theme);
            theme->setProperty("scale", 1.5);
            QTest::qWait(300);
            auto* button = window->findChild<QQuickItem*>("sourceMenuButton");
            auto* entry = window->findChild<QQuickItem*>("sourceSettingsEntry");
            QVERIFY(menu->property("opened").toBool());
            const QPoint at = entry->mapToScene(QPointF(entry->width() * 0.3, entry->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, { }, at);
            QTest::qWait(400);
            auto* shader = entry->findChild<QQuickItem*>("rippleShader");
            QVERIFY(shader);
            QCOMPARE(shader->property("dp").toReal(), 1.5);
            if (!shots.isEmpty())
                window->grabWindow().save(shots + QStringLiteral("/ripple-scale15.png"));
            QTest::mouseRelease(window, Qt::LeftButton, { }, QPoint(5, window->height() - 5));
            QTRY_VERIFY(menu->property("opened").toBool());
            Q_UNUSED(button)
            theme->setProperty("scale", 1.0);
            QTest::qWait(300);
        }
        QVERIFY(QMetaObject::invokeMethod(signOut, "triggered"));
        QTRY_VERIFY(core.library().authNeeded());
        QTRY_VERIFY(!signOut->property("available").toBool());
    }

    // A folder's subfolder opens as a page of its own over the folder's, which
    // keeps what it showed; Back takes it off again. Through a replica, as on
    // Android, where a deeper level's screen is asked for on the way.
    void aSubfolderOpensAsAPage()
    {
        qputenv("CLOUDMUS_FAKE_SUBFOLDER", "1");
        const auto unset = qScopeGuard([] { qunsetenv("CLOUDMUS_FAKE_SUBFOLDER"); });
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        Ui::Platform platform(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sources().playlists(QStringLiteral("fake")).size() == 3, 10000);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(stack);

        // The folder, opened as the Library does.
        QMetaObject::invokeMethod(backend.playlistScreen(), "openPlaylist", Q_ARG(QString, QStringLiteral("fake")),
            Q_ARG(QString, QStringLiteral("p1")));
        QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QMetaObject::invokeMethod(window->findChild<QQuickItem*>("library"), "playlistRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 3);
        auto* parentPage = window->findChild<QQuickItem*>("playlistScreen");
        QVERIFY(parentPage);
        QTRY_COMPARE(backend.openTracks()->rowCount(), 2);
        QQuickItem* folder = nullptr;
        QTRY_COMPARE(backend.openFolders()->rowCount(), 1);
        QTRY_VERIFY((folder = findItem(parentPage, QStringLiteral("folder_p3"))) != nullptr);

        // A filter matching neither a subfolder nor a track says so.
        auto* filter = findItem(parentPage, QStringLiteral("filter"));
        auto* nothingFound = findItem(parentPage, QStringLiteral("nothingFound"));
        QVERIFY(filter && nothingFound && !nothingFound->isVisible());
        filter->setProperty("text", QStringLiteral("no such track"));
        QTRY_COMPARE(nothingFound->opacity(), 1.0);
        QVERIFY(nothingFound->isVisible());
        filter->setProperty("text", QString());
        QTRY_VERIFY(!nothingFound->isVisible());
        QTRY_VERIFY((folder = findItem(parentPage, QStringLiteral("folder_p3"))) != nullptr);

        QMetaObject::invokeMethod(folder, "clicked");
        QTRY_COMPARE(stack->property("depth").toInt(), 4);
        QQuickItem* childPage = nullptr;
        QTRY_VERIFY((childPage = window->findChild<QQuickItem*>("playlistScreen1")) != nullptr);
        QTRY_VERIFY(childPage->property("screen").value<QObject*>() != nullptr);
        QTRY_COMPARE(childPage->property("screen").value<QObject*>()->property("title").toString(),
            QStringLiteral("Inside"));
        // The one under it shows what it did.
        QCOMPARE(parentPage->property("screen").value<QObject*>()->property("title").toString(),
            QStringLiteral("First"));
        QCOMPARE(core.playlistScreens().at(0).title(), QStringLiteral("First"));
        QCOMPARE(backend.openTracks()->rowCount(), 2);

        // Back: the subfolder's level lets go once its page is off the stack.
        QMetaObject::invokeMethod(stack, "close");
        QTRY_COMPARE(stack->property("depth").toInt(), 3);
        QTRY_VERIFY(core.playlistScreens().at(1).title().isEmpty());
        QCOMPARE(core.playlistScreens().at(0).title(), QStringLiteral("First"));
    }

    // The filter of a list page is out of the way until the search button asks
    // for it.
    void aPlaylistsFilterComesWithItsButton()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        Ui::Platform platform(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QTRY_COMPARE(core.core().sources().playlists(QStringLiteral("fake")).size(), 2);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(stack);

        QMetaObject::invokeMethod(backend.playlistScreen(), "openPlaylist", Q_ARG(QString, QStringLiteral("fake")),
            Q_ARG(QString, QStringLiteral("p1")));
        QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QMetaObject::invokeMethod(window->findChild<QQuickItem*>("library"), "playlistRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 3);
        auto* page = window->findChild<QQuickItem*>("playlistScreen");
        QVERIFY(page);
        QTRY_COMPARE(backend.openTracks()->rowCount(), 2);
        checkHeaderFilter(window, stack, page, QStringLiteral("filter"), QStringLiteral("nothingFound"));
    }

    // From a track to its artist, their album, and to the artist again: each a
    // page over the last, and back through them.
    void artistAndAlbumPages()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        Ui::Platform platform(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QTRY_COMPARE(core.core().sources().playlists(QStringLiteral("fake")).size(), 2);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        auto* sheet = window->findChild<QObject*>("trackSheet");
        const auto depth = [stack] { return stack->property("depth").toInt(); };

        // An album's track plays: its artist is a tap away.
        Playlist album {};
        album.id = QStringLiteral("album-1");
        album.kind = QStringLiteral("album");
        core.core().activePlaylist().activateAndPlay(QStringLiteral("fake"), album).detach();
        QTRY_COMPARE(backend.mainScreen()->property("playingArtists").toList().size(), 1);
        QMetaObject::invokeMethod(window, "openPlayingArtist");
        QTRY_COMPARE(depth(), 2);
        auto* page = window->findChild<QQuickItem*>("artistPage0");
        QVERIFY(page);
        QTRY_COMPARE(page->property("name").toString(), QStringLiteral("The Artist"));
        auto* tracks = findItem(page, QStringLiteral("artistTracks"));
        QVERIFY(tracks);
        QTRY_COMPARE(tracks->property("count").toInt(), 2);
        // What comes in above the tracks leaves the page at its top.
        QTRY_VERIFY(tracks->property("headerItem").value<QQuickItem*>()->height() > 100);
        QTest::qWait(600);
        QVERIFY(tracks->property("atYBeginning").toBool());

        // The filter comes with the header's button.
        checkHeaderFilter(window, stack, page, QStringLiteral("artistFilter"), QStringLiteral("artistNothingFound"));
        if (QTest::currentTestFailed())
            return;
        // What's typed is for all of the page.
        auto* filter = findItem(page, QStringLiteral("artistFilter"));
        auto* artist0 = page->property("artist").value<QObject*>();
        filter->setProperty("text", QStringLiteral("album"));
        QTRY_COMPARE(artist0->property("similarCount").toInt(), 0);
        QCOMPARE(artist0->property("albumCount").toInt(), 1);
        filter->setProperty("text", QStringLiteral("nothing like it"));
        auto* nothing = findItem(page, QStringLiteral("artistNothingFound"));
        QTRY_VERIFY(nothing->isVisible());
        // Emptied with its cross.
        auto* clear = findItem(filter, QStringLiteral("clearFilter"));
        QVERIFY(clear->isVisible());
        QMetaObject::invokeMethod(clear, "clicked");
        QCOMPARE(filter->property("text").toString(), QString());
        QVERIFY(!clear->isVisible());
        QTRY_COMPARE(artist0->property("similarCount").toInt(), 1);
        // A text's selection goes with a press anywhere else.
        filter->setProperty("text", QStringLiteral("selected"));
        QMetaObject::invokeMethod(filter, "forceActiveFocus");
        QMetaObject::invokeMethod(filter, "selectAll");
        QCOMPARE(filter->property("selectedText").toString(), QStringLiteral("selected"));
        QTest::mouseClick(window, Qt::LeftButton, { }, QPoint(5, window->height() / 2));
        QTRY_COMPARE(filter->property("selectedText").toString(), QString());
        // ...and with copying it.
        QMetaObject::invokeMethod(filter, "forceActiveFocus");
        QMetaObject::invokeMethod(filter, "selectAll");
        QMetaObject::invokeMethod(filter, "copy");
        QTRY_COMPARE(filter->property("selectedText").toString(), QString());
        filter->setProperty("text", QString());
        QTRY_COMPARE(artist0->property("similarCount").toInt(), 1);
        // Its star saves it, for the Library to list.
        auto* star = findItem(page, QStringLiteral("artistStar"));
        QVERIFY(star->isVisible());
        const bool saved = artist0->property("isSaved").toBool();
        QMetaObject::invokeMethod(star, "clicked");
        QTRY_COMPARE(artist0->property("isSaved").toBool(), !saved);
        QMetaObject::invokeMethod(star, "clicked");
        QTRY_COMPARE(artist0->property("isSaved").toBool(), saved);

        // A photo over the screen: two taps go in and out, one goes back.
        auto* picture = page->findChild<QObject*>("headerPicture");
        QVERIFY(picture);
        QMetaObject::invokeMethod(picture, "open");
        QTRY_VERIFY(picture->property("opened").toBool());
        const QPoint middle(window->width() / 2, window->height() / 2);
        // Two taps of a finger, which lands a little off the second time.
        static QPointingDevice* finger = QTest::createTouchDevice();
        // What it is of, over it: a tap on a line says which, and goes back; a
        // tap on the plate's edge is no tap beside the picture. (Then it opens again.)
        {
            auto* content = picture->property("contentItem").value<QQuickItem*>();
            // The page's own: the artist's name, shown as it opens.
            QVERIFY(findItem(content, QStringLiteral("pictureCaption"))->isVisible());
            picture->setProperty("captionLines",
                QVariantList { QVariantMap { { QStringLiteral("target"), QStringLiteral("artist") },
                    { QStringLiteral("icon"), QStringLiteral("person") },
                    { QStringLiteral("text"), QStringLiteral("Someone") } } });
            QQuickItem* plate = findItem(content, QStringLiteral("pictureCaption"));
            QTRY_VERIFY(plate->isVisible());
            QSignalSpy asked(picture, SIGNAL(captionClicked(QString)));
            QQuickItem* line = findItem(plate, QStringLiteral("pictureCaptionTap"));
            QVERIFY(line);
            const QPointF at = line->mapToScene(QPointF(line->width() / 2, line->height() / 2));
            QTest::mouseClick(window, Qt::LeftButton, { }, at.toPoint());
            QTRY_COMPARE(asked.size(), 1);
            QCOMPARE(asked.first().first().toString(), QStringLiteral("artist"));
            QTRY_VERIFY(!picture->property("visible").toBool());
            picture->setProperty("captionLines", QVariantList());
            QMetaObject::invokeMethod(picture, "open");
            QTRY_VERIFY(picture->property("opened").toBool());
        }
        const auto tap = [window](const QPoint& at) {
            QTest::touchEvent(window, finger).press(0, at);
            QTest::qWait(40);
            QTest::touchEvent(window, finger).release(0, at);
        };
        for (const qreal zoom : { 2.5, 1.0, 2.5, 1.0 }) {
            tap(middle);
            QTest::qWait(110);
            tap(middle + QPoint(24, 18));
            QTRY_COMPARE(picture->property("zoom").toReal(), zoom);
            QTest::qWait(450);
            QVERIFY(picture->property("opened").toBool());
        }
        // It goes in about the finger: what was under it stays under it.
        {
            auto* shown = findItem(picture->property("contentItem").value<QQuickItem*>(), QStringLiteral("fullScreenImage"));
            const auto sceneRect = [shown] { return shown->mapRectToScene(shown->boundingRect()); };
            const QRectF before = sceneRect();
            const QPoint at(int(before.left() + before.width() * 0.25), int(before.top() + before.height() * 0.4));
            tap(at);
            QTest::qWait(110);
            tap(at);
            // On the way too, not only once it's there.
            QTRY_VERIFY(picture->property("zoom").toReal() > 1.05);
            const auto under = [&] {
                const QRectF now = sceneRect();
                return QPointF((at.x() - now.left()) / now.width(), (at.y() - now.top()) / now.height());
            };
            for (int i = 0; i < 6; ++i) {
                QVERIFY2(std::abs(under().x() - 0.25) < 0.02, qPrintable(QString::number(under().x())));
                QTest::qWait(40);
            }
            QTRY_COMPARE(picture->property("zoom").toReal(), 2.5);
            QTest::qWait(450);
            // Moved about and let go on the move, it goes on; a finger down stops
            // it, and one that stopped first leaves it where it is.
            const auto panX = [picture] { return picture->property("pan").toPointF().x(); };
            const auto drag = [&](int step, int holdMs) {
                QPoint spot = middle;
                QTest::touchEvent(window, finger).press(0, spot);
                for (int i = 0; i < 8; ++i) {
                    QTest::qWait(10);
                    spot += QPoint(step, 0);
                    QTest::touchEvent(window, finger).move(0, spot);
                }
                QTest::qWait(holdMs);
                const qreal left = panX();
                QTest::touchEvent(window, finger).release(0, spot);
                return left;
            };
            const qreal thrownLeftAt = drag(-8, 0);
            QTRY_VERIFY(panX() < thrownLeftAt - 10);
            QTest::touchEvent(window, finger).press(0, middle);
            const qreal caughtAt = panX();
            QTest::qWait(150);
            QCOMPARE(panX(), caughtAt);
            QTest::touchEvent(window, finger).release(0, middle);
            QTest::qWait(450);
            const qreal heldAt = drag(8, 200);
            QTest::qWait(150);
            QCOMPARE(panX(), heldAt);
            QVERIFY(picture->property("opened").toBool());
            QTest::qWait(450);
            tap(at);
            QTest::qWait(110);
            tap(at);
            QTRY_COMPARE(picture->property("zoom").toReal(), 1.0);
            QTest::qWait(450);
        }

        // Nothing under it answers: a tap on it where the page has its albums and
        // its buttons closes it, and goes no further.
        const int pages = depth();
        const auto onPage = [](QQuickItem* item) {
            return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
        };
        const bool wasSaved = artist0->property("isSaved").toBool();
        // (Made anew by the filtering above: waited for.)
        QQuickItem* underTile = nullptr;
        QTRY_VERIFY((underTile = findItem(page, QStringLiteral("albumTile"))) != nullptr);
        // Not at once: a second tap may follow.
        tap(onPage(underTile));
        QTest::qWait(100);
        QVERIFY(picture->property("opened").toBool());
        QTRY_VERIFY(!picture->property("visible").toBool());
        QTest::qWait(300);
        QCOMPARE(depth(), pages);
        QCOMPARE(artist0->property("isSaved").toBool(), wasSaved);
        QMetaObject::invokeMethod(picture, "open");
        QTRY_VERIFY(picture->property("opened").toBool());
        tap(onPage(findItem(page, QStringLiteral("headerBack"))));
        QTRY_VERIFY(!picture->property("visible").toBool());
        QTest::qWait(300);
        QCOMPARE(depth(), pages);
        QCOMPARE(artist0->property("isSaved").toBool(), wasSaved);
        // Nor the mini player under it, tapped or swept, nor the page scrolled.
        auto* sheetState = window->findChild<QObject*>("nowPlayingSheet");
        auto* list = findItem(page, QStringLiteral("artistTracks"));
        QMetaObject::invokeMethod(picture, "open");
        QTRY_VERIFY(picture->property("opened").toBool());
        const qreal scrolled = list->property("contentY").toReal();
        QCOMPARE(sheetState->property("progress").toReal(), 0.0);
        const auto sweep = [window](const QPoint& from, const QPoint& to) {
            QTest::touchEvent(window, finger).press(0, from);
            for (int i = 1; i <= 8; ++i) {
                QTest::qWait(16);
                QTest::touchEvent(window, finger).move(0, from + (to - from) * i / 8);
            }
            QTest::touchEvent(window, finger).release(0, to);
            QTest::qWait(400);
        };
        sweep(QPoint(window->width() / 2, 500), QPoint(window->width() / 2, 200));
        QCOMPARE(list->property("contentY").toReal(), scrolled);
        sweep(QPoint(window->width() / 2, window->height() - 60), QPoint(window->width() / 2, 100));
        QCOMPARE(sheetState->property("progress").toReal(), 0.0);
        if (!picture->property("opened").toBool()) {
            QMetaObject::invokeMethod(picture, "open");
            QTRY_VERIFY(picture->property("opened").toBool());
        }
        tap(QPoint(window->width() / 2, window->height() - 100));
        QTRY_VERIFY(!picture->property("visible").toBool());
        QTest::qWait(600);
        QCOMPARE(sheetState->property("progress").toReal(), 0.0);
        QCOMPARE(depth(), pages);
        QMetaObject::invokeMethod(picture, "open");
        QTRY_VERIFY(picture->property("opened").toBool());

        // There's no cross: a tap on the picture closes it.
        QVERIFY(!findItem(picture->property("contentItem").value<QQuickItem*>(), QStringLiteral("closePicture")));
        tap(middle);
        QTRY_VERIFY(!picture->property("visible").toBool());

        // To the album, its track's sheet, and from there the artist again.
        // By its tile: a replica's row has only what the view has read of it.
        QQuickItem* tile = nullptr;
        QTRY_VERIFY((tile = findItem(page, QStringLiteral("albumTile"))) != nullptr);
        QTRY_COMPARE(tile->property("text").toString(), QStringLiteral("The Album"));
        QMetaObject::invokeMethod(tile, "clicked");
        QTRY_COMPARE(depth(), 3);
        QTRY_VERIFY(window->findChild<QQuickItem*>("playlistScreen1"));
        QTRY_COMPARE(core.playlistScreens().at(1).title(), QStringLiteral("The Album"));
        QTRY_COMPARE(core.playlistScreens().at(1).count(), 2);
        // ...and on the page, not just in the core.
        auto* albumPage = window->findChild<QQuickItem*>("playlistScreen1");
        QTRY_VERIFY(albumPage->property("screen").value<QObject*>() != nullptr);
        QTRY_COMPARE(albumPage->property("screen").value<QObject*>()->property("title").toString(),
            QStringLiteral("The Album"));
        auto* albumTracks = findItem(albumPage, QStringLiteral("playlistTracks"));
        QTRY_COMPARE(albumTracks->property("count").toInt(), 2);
        QMetaObject::invokeMethod(backend.trackScreen(), "showOpenRowAt", Q_ARG(int, 1), Q_ARG(int, 0));
        QTRY_COMPARE(backend.trackScreen()->property("artistChoices").toList().size(), 1);
        QMetaObject::invokeMethod(sheet, "open");
        QTRY_VERIFY(sheet->property("opened").toBool());
        QMetaObject::invokeMethod(sheet, "artistRequested", Q_ARG(QString, QStringLiteral("artist-1")));
        QTRY_COMPARE(depth(), 4);
        QTRY_VERIFY(!sheet->property("visible").toBool());
        QTRY_VERIFY(window->findChild<QQuickItem*>("artistPage2"));
        QTRY_COMPARE(core.playlistScreens().artistAt(2).name(), QStringLiteral("The Artist"));
        auto* again = window->findChild<QQuickItem*>("artistPage2");
        QTRY_COMPARE(again->property("name").toString(), QStringLiteral("The Artist"));
        QTRY_COMPARE(findItem(again, QStringLiteral("artistTracks"))->property("count").toInt(), 2);

        QMetaObject::invokeMethod(stack, "close");
        QTRY_VERIFY(core.playlistScreens().artistAt(2).name().isEmpty());
        QMetaObject::invokeMethod(stack, "close");
        QTRY_VERIFY(core.playlistScreens().at(1).title().isEmpty());
        QCOMPARE(depth(), 2);
        QCOMPARE(page->property("name").toString(), QStringLiteral("The Artist"));
        QCOMPARE(tracks->property("count").toInt(), 2);
    }

    // What there is to read about an album is over its tracks, and goes with it.
    void albumPageTellsOfTheAlbum()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        Ui::Platform platform(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        const QString fake = QStringLiteral("fake");
        QTRY_COMPARE(core.core().sources().playlists(fake).size(), 2);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        const auto shot = [&](const char* name) {
            if (!shots.isEmpty()) {
                QTest::qWait(600);
                window->grabWindow().save(shots + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
            }
        };

        auto* stack = window->findChild<QQuickItem*>("stack");
        Playlist playing {};
        playing.id = QStringLiteral("album-1");
        playing.kind = QStringLiteral("album");
        core.core().activePlaylist().activateAndPlay(fake, playing).detach();
        QTRY_COMPARE(backend.mainScreen()->property("playingArtists").toList().size(), 1);
        QMetaObject::invokeMethod(backend.trackScreen(), "showPlaying");
        QTRY_VERIFY(backend.trackScreen()->property("canOpenAlbum").toBool());
        QMetaObject::invokeMethod(window, "openPlayingAlbum");
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        auto* page = stack->property("currentItem").value<QQuickItem*>();
        auto* tracks = findItem(page, QStringLiteral("playlistTracks"));
        QVERIFY(tracks);
        const auto open = [&](const QString& id) {
            Playlist album {};
            album.id = id;
            album.title = id;
            album.kind = QStringLiteral("album");
            core.playlistScreens().openAlbum(0, fake, album);
            QTRY_COMPARE(backend.playlistScreen()->property("title").toString(),
                id == QStringLiteral("album-1") ? QStringLiteral("The Album") : id);
            QTRY_COMPARE(backend.playlistScreen()->property("loading").toBool(), false);
            QTRY_COMPARE(tracks->property("count").toInt(), 2);
        };
        const auto headerHeight = [&] { return tracks->property("headerItem").value<QQuickItem*>()->height(); };
        const auto part = [&](const char* name) { return findItem(page, QLatin1String(name)); };

        open(QStringLiteral("album-1"));
        QTRY_COMPARE(headerHeight(), 0.0);
        shot("album-plain");

        open(QStringLiteral("about-long"));
        QTRY_VERIFY(part("aboutMore")->isVisible() && part("aboutLinks")->isVisible());
        QTRY_VERIFY(tracks->property("atYBeginning").toBool());
        QTest::qWait(600);
        const qreal folded = headerHeight();
        QVERIFY(folded > 0 && folded < tracks->height() / 2);
        shot("album-folded");
        QMetaObject::invokeMethod(part("aboutMore"), "clicked");
        QTRY_VERIFY(headerHeight() > folded * 2);
        QTest::qWait(600);
        // It opened down from where it was.
        QVERIFY(tracks->property("atYBeginning").toBool());
        shot("album-open");

        // Another album: its own text, folded.
        open(QStringLiteral("about-short"));
        QTRY_VERIFY(!part("aboutMore")->isVisible());
        QTRY_VERIFY(part("aboutDescriptionText")->property("text").toString().endsWith(QStringLiteral("From Wikipedia")));
        QVERIFY(!part("aboutDescription")->property("expanded").toBool());
        open(QStringLiteral("about-text"));
        QTRY_VERIFY(!part("aboutLinks")->isVisible());
        QVERIFY(part("aboutDescription")->isVisible());
        open(QStringLiteral("about-link"));
        QTRY_VERIFY(!part("aboutDescription")->isVisible());
        QVERIFY(part("aboutLinks")->isVisible());
        open(QStringLiteral("album-1"));
        QTRY_COMPARE(headerHeight(), 0.0);

        // It comes while the user is down in the tracks: those stay where they
        // are on the screen, and it's there to scroll back up to.
        Playlist late {};
        late.id = late.title = QStringLiteral("later-long");
        late.kind = QStringLiteral("album");
        core.playlistScreens().openAlbum(0, fake, late);
        QTRY_COMPARE(tracks->property("count").toInt(), 40);
        QTRY_COMPARE(backend.playlistScreen()->property("loading").toBool(), false);
        QTest::qWait(300);
        QPoint finger = tracks->mapToScene(QPointF(tracks->width() / 2, tracks->height() - 30)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, { }, finger);
        for (int i = 0; i < 20; ++i) {
            finger -= QPoint(0, 20);
            QTest::mouseMove(window, finger, 10);
        }
        QTest::qWait(200); // held still: it doesn't fly on
        QTest::mouseRelease(window, Qt::LeftButton, { }, finger);
        QTRY_VERIFY(!tracks->property("moving").toBool());
        const qreal place = tracks->property("contentY").toReal();
        QVERIFY(place > 200);
        QCOMPARE(headerHeight(), 0.0);
        QMetaObject::invokeMethod(backend.playlistScreen(), "refresh");
        QTRY_VERIFY(headerHeight() > 100);
        QTest::qWait(600);
        QCOMPARE(tracks->property("contentY").toReal(), place);
        QVERIFY(tracks->property("originY").toReal() < -100);
    }

    // The Search page: typing finds, a chip narrows (never to none), an artist
    // opens and comes back to the same page, a track plays.
    void searchPage()
    {
        const QString fast = QStringLiteral("search-fast");
        const QString slow = QStringLiteral("search-slow");
        Tests::installFakeBackendManifests({ { fast, QStringLiteral("Fast Search") },
            { slow, QStringLiteral("Slow Search"), 300 } });
        Config::Settings settings;
        const QStringList disabled = settings.disabledSearchSources();
        settings.setDisabledSearchSources({});
        const auto restore = qScopeGuard([&] {
            settings.setDisabledSearchSources(disabled);
            Tests::installFakeBackendManifest();
        });
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        Ui::Platform platform(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        const auto current = [stack] {
            return stack->property("currentItem").value<QQuickItem*>();
        };
        const auto currentName = [&] { return current() ? current()->objectName() : QString(); };

        QMetaObject::invokeMethod(window, "openLibrary");
        QTRY_VERIFY(window->findChild<QQuickItem*>("library"));
        auto* library = window->findChild<QQuickItem*>("library");
        auto* button = findItem(library, QStringLiteral("searchButton"));
        QVERIFY(button && button->isVisible());
        QMetaObject::invokeMethod(button, "clicked");
        QTRY_COMPARE(currentName(), QStringLiteral("searchPage"));
        // Once: asked again, it stays the one.
        const int depth = stack->property("depth").toInt();
        QMetaObject::invokeMethod(button, "clicked");
        QCOMPARE(stack->property("depth").toInt(), depth);

        auto* page = current();
        auto* field = findItem(page, QStringLiteral("searchField"));
        auto* results = findItem(page, QStringLiteral("searchResults"));
        auto* sources = findItem(page, QStringLiteral("searchSources"));
        QVERIFY(field && results && sources);
        QTRY_VERIFY(field->property("activeFocus").toBool());
        QTRY_COMPARE(sources->property("count").toInt(), 2);
        const auto chip = [&](int i) {
            QQuickItem* item = nullptr;
            QMetaObject::invokeMethod(sources, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, i));
            return item;
        };
        QTRY_VERIFY(chip(0) && chip(1));
        QTRY_VERIFY(chip(0)->property("checked").toBool());
        QTRY_VERIFY(chip(1)->property("checked").toBool());

        field->setProperty("text", QStringLiteral("sea"));
        QTRY_COMPARE(results->property("count").toInt(), 6);
        QTRY_COMPARE(page->property("searchState").toString(), QStringLiteral("results"));
        QTRY_VERIFY(!findItem(page, QStringLiteral("searchBusy"))->isVisible()
            || findItem(page, QStringLiteral("searchBusy"))->width() < 1);

        // A chip off narrows the results; the last one can't be switched off,
        // and shows it.
        QMetaObject::invokeMethod(chip(0), "clicked");
        QTRY_COMPARE(results->property("count").toInt(), 3);
        QTRY_VERIFY(!chip(0)->property("checked").toBool());
        QVERIFY(chip(1)->property("checked").toBool());
        // With one on, the chips stay: it is how the other comes back.
        QCOMPARE(backend.searchScreen()->property("showSources").toBool(), false);
        QTest::qWait(500);
        QVERIFY(findItem(page, QStringLiteral("searchChips"))->isVisible());
        QMetaObject::invokeMethod(chip(1), "clicked");
        QTest::qWait(300);
        QVERIFY(chip(1)->property("checked").toBool());
        QCOMPARE(results->property("count").toInt(), 3);
        QMetaObject::invokeMethod(chip(0), "clicked");
        QTRY_COMPARE(results->property("count").toInt(), 6);

        // An artist opens on top, and back comes to the same page and query.
        // (A tile comes before what it shows: the model is in another process.)
        QQuickItem* tile = nullptr;
        QTRY_VERIFY((tile = findItem(page, QStringLiteral("artistTile"))) && !tile->property("artistId").toString().isEmpty());
        QMetaObject::invokeMethod(tile, "clicked");
        QTRY_VERIFY(currentName().startsWith(QStringLiteral("artistPage")));
        QMetaObject::invokeMethod(stack, "close");
        QTRY_COMPARE(currentName(), QStringLiteral("searchPage"));
        QCOMPARE(current(), page);
        QCOMPARE(field->property("text").toString(), QStringLiteral("sea"));
        QVERIFY(!field->property("activeFocus").toBool());
        // An album too.
        QQuickItem* album = nullptr;
        QTRY_VERIFY((album = findItem(page, QStringLiteral("albumTile"))) && !album->property("playlistId").toString().isEmpty());
        QMetaObject::invokeMethod(album, "clicked");
        QTRY_VERIFY(currentName().startsWith(QStringLiteral("playlistScreen")));
        QTRY_VERIFY(backend.openEntries()->rowCount() > 0);
        const auto clickItem = [window](QQuickItem* item) {
            const QPointF center(item->width() / 2, item->height() / 2);
            QTest::mouseClick(window, Qt::LeftButton, {}, item->mapToScene(center).toPoint());
        };
        auto* playlistFilter = findItem(current(), QStringLiteral("filter"));
        QVERIFY(playlistFilter);
        auto* playlistGlobe = findItem(playlistFilter, QStringLiteral("searchEverywhere"));
        QVERIFY(playlistGlobe);
        QVERIFY(!playlistGlobe->isVisible());
        playlistFilter->setProperty("text", QStringLiteral("ocean"));
        QTRY_VERIFY(playlistGlobe->isVisible());
        QTRY_VERIFY(!stack->property("busy").toBool());
        clickItem(playlistGlobe);
        // Back to the search page already open, not a second one over the album.
        QTRY_COMPARE(current(), page);
        auto* carriedField = findItem(current(), QStringLiteral("searchField"));
        QVERIFY(carriedField);
        QCOMPARE(carriedField->property("text").toString(), QStringLiteral("ocean"));
        QCOMPARE(carriedField->property("cursorPosition").toInt(), 5);
        QVERIFY(!carriedField->property("activeFocus").toBool());
        QTRY_COMPARE(core.core().search().query(), QStringLiteral("ocean"));
        auto* carriedResults = findItem(current(), QStringLiteral("searchResults"));
        QVERIFY(carriedResults);
        QTRY_COMPARE(carriedResults->property("count").toInt(), 6);
        QTRY_VERIFY(!stack->property("busy").toBool());

        // Each state that has no results has its own place.
        field->setProperty("text", QStringLiteral("fail"));
        QTRY_COMPARE(backend.searchScreen()->property("state").toString(), QStringLiteral("failed"));
        QTRY_VERIFY(findItem(page, QStringLiteral("searchFailed"))->isVisible());
        QMetaObject::invokeMethod(findItem(page, QStringLiteral("searchFailed")), "retryRequested");
        QTRY_COMPARE(backend.searchScreen()->property("state").toString(), QStringLiteral("failed"));
        field->setProperty("text", QStringLiteral("nothing"));
        QTRY_COMPARE(backend.searchScreen()->property("state").toString(), QStringLiteral("empty"));
        QTRY_VERIFY(findItem(page, QStringLiteral("searchNothingFound"))->isVisible());
        field->setProperty("text", QString());
        QTRY_COMPARE(backend.searchScreen()->property("state").toString(), QStringLiteral("noQuery"));
        QTRY_VERIFY(findItem(page, QStringLiteral("searchNoQuery"))->isVisible());

        // A track's menu is that row's, and it plays from the results.
        field->setProperty("text", QStringLiteral("sea"));
        QTRY_COMPARE(results->property("count").toInt(), 6);
        QQuickItem* row = nullptr;
        QMetaObject::invokeMethod(results, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, 0));
        QVERIFY(row);
        QMetaObject::invokeMethod(row, "menuRequested");
        QTRY_VERIFY(!backend.trackScreen()->property("title").toString().isEmpty());
        const auto context = core.activePlaylist().context();
        const QString chosen = core.core().search().tracks().first().track.id;
        QMetaObject::invokeMethod(row, "clicked");
        QTRY_VERIFY(core.core().playback().hasCurrentTrack());
        QCOMPARE(core.core().playback().currentTrack().id, chosen);
        QVERIFY(core.activePlaylist().context().sameAs(context));

        auto* trackSheet = window->findChild<QObject*>(QStringLiteral("trackSheet"));
        QVERIFY(trackSheet);
        QMetaObject::invokeMethod(trackSheet, "close");
        QTRY_VERIFY(!trackSheet->property("visible").toBool());
        QTRY_VERIFY(!stack->property("busy").toBool());
        while (stack->property("depth").toInt() > 1) {
            const int before = stack->property("depth").toInt();
            QMetaObject::invokeMethod(stack, "close");
            QTRY_COMPARE(stack->property("depth").toInt(), before - 1);
            QTRY_VERIFY(!stack->property("busy").toBool());
        }
        auto* filterButton = findItem(current(), QStringLiteral("filterButton"));
        QVERIFY(filterButton && filterButton->isVisible());
        clickItem(filterButton);
        auto* mainFilter = findItem(current(), QStringLiteral("mainFilter"));
        QVERIFY(mainFilter);
        QTRY_VERIFY(mainFilter->isVisible());
        auto* mainGlobe = findItem(mainFilter, QStringLiteral("searchEverywhere"));
        QVERIFY(mainGlobe);
        QVERIFY(!mainGlobe->isVisible());
        mainFilter->setProperty("text", QStringLiteral("sea again"));
        QTRY_VERIFY(mainGlobe->isVisible());
        QTRY_VERIFY(mainFilter->y() >= 0);
        clickItem(mainGlobe);
        QTRY_COMPARE(currentName(), QStringLiteral("searchPage"));
        auto* mainSearchField = findItem(current(), QStringLiteral("searchField"));
        QVERIFY(mainSearchField);
        QCOMPARE(mainSearchField->property("text").toString(), QStringLiteral("sea again"));
        QVERIFY(!mainSearchField->property("activeFocus").toBool());
        QTRY_COMPARE(core.core().search().query(), QStringLiteral("sea again"));
        QTRY_VERIFY(!stack->property("busy").toBool());
        QMetaObject::invokeMethod(stack, "close");
        QTRY_COMPARE(currentName(), QStringLiteral("playlist"));
        // The filter went with its words.
        QCOMPARE(mainFilter->property("text").toString(), QString());
        QTRY_VERIFY(!mainFilter->isVisible());
        QTRY_COMPARE(core.mainScreen().rows().rowCount(), int(core.activePlaylist().entries().size()));
    }

    // A folder with hundreds of subfolders: they and its tracks are one lazy
    // list, so the page builds only the rows in view (a Repeater built every
    // one at once, and the page hitched as it opened).
    void manySubfoldersAreBuiltLazily()
    {
        qputenv("CLOUDMUS_FAKE_SUBFOLDER", "many");
        const auto unset = qScopeGuard([] { qunsetenv("CLOUDMUS_FAKE_SUBFOLDER"); });
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        Ui::Platform platform(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sources().playlists(QStringLiteral("fake")).size() == 302, 10000);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");

        QMetaObject::invokeMethod(backend.playlistScreen(), "openPlaylist", Q_ARG(QString, QStringLiteral("fake")),
            Q_ARG(QString, QStringLiteral("p1")));
        QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QMetaObject::invokeMethod(window->findChild<QQuickItem*>("library"), "playlistRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 3);
        auto* page = window->findChild<QQuickItem*>("playlistScreen");
        QVERIFY(page);
        auto* list = findItem(page, QStringLiteral("playlistTracks"));
        QVERIFY(list);
        // All of it in the list: 300 folders and 2 tracks.
        QTRY_COMPARE(list->property("count").toInt(), 302);
        QCOMPARE(page->property("folderCount").toInt(), 300);
        // A folder's row and a track's, by the roles of the one list.
        QAbstractItemModel* entries = backend.openEntries();
        QTRY_COMPARE(entries->data(entries->index(0, 0), roleOf(*entries, "isFolder")).toBool(), true);
        QTRY_COMPARE(entries->data(entries->index(0, 0), roleOf(*entries, "title")).toString(), QStringLiteral("Inside"));
        QTRY_COMPARE(entries->data(entries->index(300, 0), roleOf(*entries, "isFolder")).toBool(), false);
        QTRY_COMPARE(entries->data(entries->index(300, 0), roleOf(*entries, "title")).toString(), QStringLiteral("Track t1"));
        QTest::qWait(500);
        int built = 0;
        std::function<void(QQuickItem*)> count = [&](QQuickItem* item) {
            if (item->objectName().startsWith(QLatin1String("folder_")))
                ++built;
            for (QQuickItem* child : item->childItems())
                count(child);
        };
        count(list);
        QVERIFY2(built > 0 && built < 40, qPrintable(QStringLiteral("%1 folder rows built").arg(built)));

        // Scrolled to the end: the tracks, after the folders, play the right ones.
        QMetaObject::invokeMethod(list, "positionViewAtEnd");
        QTest::qWait(300);
        QMetaObject::invokeMethod(backend.playlistScreen(), "playRow", Q_ARG(int, 1));
        QTRY_VERIFY(core.core().playback().hasCurrentTrack());
        QTRY_COMPARE(core.nowPlaying().track().id, QStringLiteral("t2"));
    }

    // The Library is told of every cover that comes in and every change of
    // any source: none of that moves a list scrolled by hand.
    void theLibraryKeepsItsPlaceAsDataComesIn()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        Ui::Platform platform(dir.path());
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);
        const QString fake = QStringLiteral("fake");
        QTRY_VERIFY_WITH_TIMEOUT(core.core().sources().playlists(fake).size() == 2, 10000);
        core.library().selectSource(fake);
        if (!core.core().sources().isFavorite(fake, QStringLiteral("p2")))
            core.library().toggleFavorite(QStringLiteral("p2"));
        if (core.core().sources().isFavorite(fake, QStringLiteral("p1")))
            core.library().toggleFavorite(QStringLiteral("p1"));

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        // Too low for the playlists, so they scroll.
        window->resize(360, 260);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(stack);
        QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QQuickItem* content = nullptr;
        QTRY_VERIFY((content = findItem(window->contentItem(), QStringLiteral("sourceContent"))) != nullptr);
        const auto end = [content] { return content->property("contentHeight").toReal() - content->height(); };
        QTRY_COMPARE(backend.favorites()->rowCount(), 1);
        QTRY_COMPARE(backend.otherPlaylists()->rowCount(), 1);
        QTRY_VERIFY(end() > 20);
        QTest::qWait(500);
        QVERIFY(content->setProperty("contentY", 20));

        // A cover that came in: the same rows.
        emit core.core().coverArtCache().pixmapReady(QStringLiteral("https://example.com/cover.jpg"));
        QTest::qWait(500);
        QCOMPARE(content->property("contentY").toReal(), 20.0);

        // A star: both lists change their number of rows.
        core.library().toggleFavorite(QStringLiteral("p1"));
        QTRY_COMPARE(backend.favorites()->rowCount(), 2);
        QTRY_COMPARE(backend.otherPlaylists()->rowCount(), 0);
        QTest::qWait(500);
        QVERIFY(end() > 20);
        QCOMPARE(content->property("contentY").toReal(), 20.0);
    }

    // The pulse the views move with: the music is analyzed while any view
    // watches, saying so twice holds it once, and the level comes through.
    void pulseRunsWhileWatched()
    {
        QVector<bool> switches;
        double nextPts = 0;
        ViewModel::AudioPulse pulse({ [&switches](bool on) { switches.append(on); },
            [&nextPts]() {
                const QVector<Playback::LevelReading> due { { nextPts, -8, -30 } };
                nextPts += 0.023;
                return due;
            } });
        ViewModel::LogoSound logo({ []() { }, []() { return -1.0; } });
        ViewModel::PulseScreen screen(pulse, logo);
        QSignalSpy levels(&screen, &ViewModel::PulseScreen::levelChanged);
        screen.setWatching(true);
        screen.setWatching(true);
        QVERIFY(pulse.isActive());
        QTRY_VERIFY(screen.level() > 0.5f);
        // Every frame of analysis, but not as many to the views.
        QTest::qWait(500);
        QVERIFY2(levels.count() <= 20, qPrintable(QString::number(levels.count())));
        screen.setWatching(false);
        QVERIFY(!pulse.isActive());
        QCOMPARE(screen.level(), 0.0f);
        QCOMPARE(switches, (QVector<bool> { true, false }));
    }

    // Music made up where it can't be analyzed (Android): beats at a tempo the
    // detector finds, from playing only, and a level that's there.
    void imitatedMusicBeats()
    {
        // Paused: nothing to hear.
        bool playing = false;
        ViewModel::ImitatedMusic paused([&playing]() { return playing; }, 42);
        ViewModel::AudioPulse pulse(paused.source());
        pulse.acquire();
        QTest::qWait(100);
        pulse.poll(100);
        QCOMPARE(pulse.level(), 0.0f);
        pulse.release();

        // 20 s of it, stepped by hand.
        ViewModel::ImitatedMusic music([]() { return true; }, 42);
        Playback::BeatDetector detector;
        int beats = 0;
        float highest = 0;
        for (double t = 0; t < 20; t += 0.016) {
            for (const Playback::LevelReading& reading : music.advance(0.016)) {
                const auto result = detector.feed(reading);
                highest = std::max(highest, result.level);
                if (result.beat)
                    ++beats;
            }
        }
        // 96..132 BPM over 20 s, a break aside: some 25..45 beats.
        QVERIFY2(beats >= 20 && beats <= 50, qPrintable(QString::number(beats)));
        QVERIFY(highest > 0.5f);
    }

    // In another process: the views' holds come to the core as one, and its
    // beats come back.
    void pulseThroughAReplica()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Remote::Host host(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        backend.holdPulse();
        backend.holdPulse();
        QTRY_VERIFY(core.pulseScreen().watching());
        QVERIFY(core.core().audioPulse().isActive());
        QTRY_COMPARE(backend.pulse()->property("watching").toBool(), true);

        Receiver beat;
        QVERIFY(QObject::connect(backend.pulse(), SIGNAL(beat(float)), &beat, SLOT(run())));
        QSignalSpy beats(&beat, &Receiver::ran);
        emit core.pulseScreen().beat(0.8f);
        QTRY_COMPARE(beats.count(), 1);
        // The logo's sound's strikes come the same way. (Not played here: it
        // would sound on the machine running the tests.)
        Receiver strike;
        QVERIFY(QObject::connect(backend.pulse(), SIGNAL(logoHit(float)), &strike, SLOT(run())));
        QSignalSpy strikes(&strike, &Receiver::ran);
        emit core.core().logoSound().hit(1.0f);
        QTRY_COMPARE(strikes.count(), 1);

        backend.releasePulse();
        QTest::qWait(200);
        QVERIFY(core.pulseScreen().watching()); // another view holds it
        backend.releasePulse();
        QTRY_VERIFY(!core.pulseScreen().watching());
        QVERIFY(!core.core().audioPulse().isActive());
    }

    void onboardingOnTheFirstLaunch_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::newRow("phone") << QSize(420, 860);
        QTest::newRow("sideways") << QSize(915, 412);
        QTest::newRow("headunit") << QSize(1920, 1080);
    }

    // The first launch shows the slides once the start screen has gone; their
    // last one leads to the Library, and they don't come back.
    void onboardingOnTheFirstLaunch()
    {
        QFETCH(QSize, size);
        QSettings().remove(QStringLiteral("ui/onboardingSeen"));
        const auto restore = qScopeGuard([] {
            QSettings().setValue(QStringLiteral("ui/onboardingSeen"), true);
        });
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        QCOMPARE(engine.rootObjects().size(), 1);
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(size);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(stack);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        auto shot = [&](const QString& name) {
            if (!shots.isEmpty()) {
                QTest::qWait(900);
                QDir().mkpath(shots);
                window->grabWindow().save(QStringLiteral("%1/%2-%3.png").arg(shots, QTest::currentDataTag(), name));
            }
        };

        QTRY_VERIFY(window->findChild<QQuickItem*>("onboarding") != nullptr);
        auto* onboarding = window->findChild<QQuickItem*>("onboarding");
        QTRY_COMPARE(onboarding->opacity(), 1.0);
        auto* slides = findItem(onboarding, QStringLiteral("onboardingSlides"));
        auto* next = findItem(onboarding, QStringLiteral("onboardingNext"));
        QVERIFY(slides && next);
        const int count = slides->property("count").toInt();
        QCOMPARE(count, 5);
        for (int i = 0; i < count; ++i) {
            QTRY_COMPARE(onboarding->property("current").toInt(), i);
            auto* artLoader = findItem(onboarding, QStringLiteral("onboardingArt_%1").arg(i));
            QVERIFY(artLoader);
            QTRY_VERIFY(artLoader->property("item").value<QObject*>() != nullptr);
            QVERIFY(artLoader->property("item").value<QObject*>()->property("loaded").toBool());
            auto* settling = onboarding->findChild<QObject*>("onboardingSettling");
            QVERIFY(settling);
            QTRY_VERIFY(!settling->property("running").toBool());
            QCOMPARE(slides->property("contentX").toReal(), i * slides->width());
            // Every word within the screen.
            forEachItem(onboarding, [&](QQuickItem* item) {
                if (item->objectName() != QLatin1String("onboardingTitle") || !item->isVisible())
                    return;
                const QRectF rect = item->mapRectToScene(item->boundingRect());
                if (rect.right() < 0 || rect.left() > window->width())
                    return; // another slide's
                QVERIFY2(rect.left() >= 0 && rect.right() <= window->width() + 0.5, qPrintable(QString::number(i)));
                QVERIFY(rect.bottom() <= window->height());
            });
            shot(QStringLiteral("onboarding-%1").arg(i));
            if (i < count - 1)
                QVERIFY(QMetaObject::invokeMethod(next, "clicked"));
        }

        // A finger's swipe: the slides follow it, smoothly, and go one slide on.
        {
            std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
            const int y = window->height() / 2;
            // From x by dx, in steps; the view's positions on the way.
            const auto swipe = [&](int x, int dx) {
                QList<qreal> path;
                QTest::touchEvent(window, finger.get()).press(0, QPoint(x, y), window);
                for (int i = 1; i <= 12; ++i) {
                    QTest::qWait(16);
                    QTest::touchEvent(window, finger.get()).move(0, QPoint(x + dx * i / 12, y), window);
                    path.append(slides->property("contentX").toReal());
                }
                QTest::touchEvent(window, finger.get()).release(0, QPoint(x + dx, y), window);
                return path;
            };
            const auto settled = [&](int index) {
                QTRY_COMPARE(onboarding->property("current").toInt(), index);
                auto* settling = onboarding->findChild<QObject*>("onboardingSettling");
                QTRY_VERIFY(!settling->property("running").toBool());
                QCOMPARE(slides->property("contentX").toReal(), index * slides->width());
            };
            const int width = window->width();
            // Back from the last one: one slide back, the view only ever going back.
            QList<qreal> path = swipe(width / 5, width / 2);
            settled(count - 2);
            for (int i = 1; i < path.size(); ++i)
                QVERIFY2(path[i] <= path[i - 1], qPrintable(QStringLiteral("%1 then %2").arg(path[i - 1]).arg(path[i])));
            QVERIFY(path.last() < (count - 1) * slides->width());
            // Pulled past the first: it gives, only that way, and comes back.
            QVERIFY(QMetaObject::invokeMethod(onboarding, "goTo", Q_ARG(QVariant, 0)));
            settled(0);
            path = swipe(width / 5, width / 2);
            settled(0);
            for (int i = 1; i < path.size(); ++i)
                QVERIFY2(path[i] <= path[i - 1], qPrintable(QStringLiteral("%1 then %2").arg(path[i - 1]).arg(path[i])));
            QVERIFY(path.last() < 0);
            // And on, to the last again.
            QVERIFY(QMetaObject::invokeMethod(onboarding, "goTo", Q_ARG(QVariant, count - 1)));
            settled(count - 1);
        }

        // The screen turned: the slide in view stays in view, and going back
        // goes one slide back.
        window->resize(size.transposed());
        QTRY_COMPARE(slides->width(), qreal(size.height()));
        QTRY_COMPARE(slides->property("contentX").toReal(), (count - 1) * slides->width());
        QVERIFY(QMetaObject::invokeMethod(onboarding, "goTo", Q_ARG(QVariant, count - 2)));
        QTRY_COMPARE(slides->property("contentX").toReal(), (count - 2) * slides->width());
        window->resize(size);
        QTRY_COMPARE(slides->width(), qreal(size.width()));
        QTRY_COMPARE(slides->property("contentX").toReal(), (count - 2) * slides->width());
        QVERIFY(QMetaObject::invokeMethod(onboarding, "goTo", Q_ARG(QVariant, count - 1)));
        QTRY_COMPARE(onboarding->property("current").toInt(), count - 1);
        QTRY_COMPARE(slides->property("contentX").toReal(), (count - 1) * slides->width());

        // The last slide's button: the Library, under the slides as they go.
        QVERIFY(QMetaObject::invokeMethod(next, "clicked"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QTRY_VERIFY(window->findChild<QQuickItem*>("onboarding") == nullptr);
        // Settings writes it out a moment later.
        QTRY_VERIFY(QSettings().value(QStringLiteral("ui/onboardingSeen")).toBool());

        QVERIFY(QMetaObject::invokeMethod(stack, "close"));
        QTRY_COMPARE(stack->property("depth").toInt(), 1);
        QTRY_VERIFY(!stack->property("busy").toBool());

        // Asked for again from the About page: Skip closes them, back to it.
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "aboutRequested"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QTRY_VERIFY(!stack->property("busy").toBool());
        auto* introRow = findItem(window->findChild<QQuickItem*>("aboutPage"), QStringLiteral("aboutIntro"));
        QVERIFY(introRow && introRow->isVisible());
        QVERIFY(QMetaObject::invokeMethod(introRow, "clicked"));
        QTRY_VERIFY(window->findChild<QQuickItem*>("onboarding") != nullptr);
        onboarding = window->findChild<QQuickItem*>("onboarding");
        auto* skip = findItem(onboarding, QStringLiteral("onboardingSkip"));
        QVERIFY(skip);
        {
            // Held, it answers with the ripple as the other buttons do; let go
            // elsewhere, it isn't pressed.
            QTRY_COMPARE(onboarding->opacity(), 1.0);
            const QPoint at = skip->mapToScene(QPointF(skip->width() * 0.3, skip->height() / 2)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, { }, at);
            QTRY_VERIFY(skip->findChild<QQuickItem*>("rippleShader"));
            int waited = 0;
            for (const int ms : { 120, 300, 700 }) {
                QTest::qWait(ms - waited);
                waited = ms;
                if (!shots.isEmpty())
                    window->grabWindow().save(
                        QStringLiteral("%1/%2-skip-ripple-%3.png").arg(shots, QTest::currentDataTag()).arg(ms));
            }
            QTest::mouseRelease(window, Qt::LeftButton, { }, QPoint(5, window->height() - 5));
        }
        QVERIFY(QMetaObject::invokeMethod(skip, "clicked"));
        QTRY_VERIFY(window->findChild<QQuickItem*>("onboarding") == nullptr);
        QCOMPARE(stack->property("depth").toInt(), 2);
    }

    // The main page with nothing to play: the clouds fly, the music is watched
    // while it's seen, and its button leads to the Library.
    void welcomePanelLeadsToTheLibrary()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        QTRY_VERIFY(backend.ready());

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            WelcomePanel { width: 420; height: 700 }
        )",
            QUrl());
        std::unique_ptr<QObject> object(
            component.createWithInitialProperties({ { "backend", QVariant::fromValue<QObject*>(&backend) } }));
        QVERIFY2(object, qPrintable(component.errorString()));
        auto* panel = qobject_cast<QQuickItem*>(object.get());
        QVERIFY(panel);
        // It watches only in an app that's active, which takes a window.
        QQuickWindow window;
        window.resize(420, 700);
        panel->setParentItem(window.contentItem());
        window.show();
        window.requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(&window));
        QTRY_VERIFY(core.pulseScreen().watching());
        auto* backdrop = panel->findChild<QQuickItem*>("welcomeClouds");
        QVERIFY(backdrop);
        const qreal before = backdrop->property("_time").toReal();
        QTRY_VERIFY(backdrop->property("_time").toReal() > before + 0.1);

        QSignalSpy library(panel, SIGNAL(libraryRequested()));
        auto* button = panel->findChild<QQuickItem*>("welcomeLibraryButton");
        QVERIFY(button);
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QCOMPARE(library.count(), 1);

        // Out of sight, nothing watched.
        panel->setVisible(false);
        QTRY_VERIFY(!core.pulseScreen().watching());
    }

    void aboutPageFromTheLibrary_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::newRow("phone") << QSize(420, 860);
        QTest::newRow("headunit") << QSize(1920, 1080);
    }

    // The Library's column leads to About: the version, the license, the
    // clouds flying, and the music watched only while the page is up.
    void aboutPageFromTheLibrary()
    {
        QFETCH(QSize, size);
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        QCOMPARE(engine.rootObjects().size(), 1);
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(size);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(stack);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        auto shot = [&](const char* name) {
            QTRY_VERIFY(!stack->property("busy").toBool());
            if (!shots.isEmpty()) {
                QTest::qWait(700);
                QDir().mkpath(shots);
                window->grabWindow().save(QStringLiteral("%1/%2-%3.png").arg(shots, QTest::currentDataTag(), name));
            }
        };

        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "libraryRequested"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QTRY_VERIFY(!stack->property("busy").toBool());
        auto* aboutButton = window->findChild<QQuickItem*>("aboutButton");
        QVERIFY(aboutButton && aboutButton->isVisible());
        QVERIFY(QMetaObject::invokeMethod(aboutButton, "clicked"));
        QTRY_COMPARE(stack->property("depth").toInt(), 3);
        QTRY_VERIFY(!stack->property("busy").toBool());
        auto* page = window->findChild<QQuickItem*>("aboutPage");
        QVERIFY(page);
        QTRY_VERIFY(core.pulseScreen().watching());

        auto* version = page->findChild<QQuickItem*>("aboutVersion");
        QVERIFY(version);
        QVERIFY(!platform.version().isEmpty());
        QVERIFY(version->property("text").toString().contains(platform.version()));
        // The clouds fly.
        auto* backdrop = page->findChild<QQuickItem*>("cloudsBackdrop");
        QVERIFY(backdrop);
        const qreal before = backdrop->property("_time").toReal();
        QTRY_VERIFY(backdrop->property("_time").toReal() > before + 0.1);
        shot("about");

        auto* authors = page->findChild<QQuickItem*>("authors");
        auto* license = page->findChild<QQuickItem*>("license");
        QVERIFY(authors && license);
        QVERIFY(!license->isVisible());
        // The tabs are a Repeater's: in the item tree, not the object tree.
        const auto tabNamed = [page](const char* name) {
            QQuickItem* found = nullptr;
            forEachItem(page, [&found, name](QQuickItem* item) {
                if (item->objectName() == QLatin1String(name))
                    found = item;
            });
            return found;
        };
        // The overview first; then the authors, and who helped under them.
        auto* overview = page->findChild<QQuickItem*>("overview");
        auto* people = page->findChild<QQuickItem*>("people");
        auto* contributors = page->findChild<QQuickItem*>("contributors");
        QVERIFY(overview && people && contributors);
        QVERIFY(overview->isVisible() && !people->isVisible());
        QVERIFY(tabNamed("authorsTab"));
        QVERIFY(QMetaObject::invokeMethod(tabNamed("authorsTab"), "clicked"));
        // The one picked slides in as the one left slides out: both are there
        // for a moment, the one left alone at the end.
        QTRY_VERIFY(people->isVisible());
        QVERIFY(overview->isVisible());
        QTRY_VERIFY(people->isVisible() && !overview->isVisible());
        QTRY_COMPARE(people->opacity(), 1.0);
        QVERIFY(authors->isVisible() && contributors->isVisible());
        QVERIFY(contributors->y() >= authors->y() + authors->height());
        shot("about-people");

        // What it's made with, each by its logo, and the AI agents waving.
        auto* technologies = page->findChild<QQuickItem*>("technologies");
        QVERIFY(technologies && !technologies->isVisible());
        QVERIFY(QMetaObject::invokeMethod(tabNamed("technologiesTab"), "clicked"));
        QTRY_VERIFY(technologies->isVisible() && !contributors->isVisible());
        QList<QQuickItem*> mascots;
        int logos = 0;
        forEachItem(technologies, [&mascots, &logos](QQuickItem* item) {
            if (item->objectName() == QLatin1String("agentMascot") && item->isVisible())
                mascots.append(item);
            if (item->objectName() == QLatin1String("technologyLogo") && item->isVisible()) {
                ++logos;
                QTRY_COMPARE(item->property("status").toInt(), 1); // Image.Ready
            }
        });
        QCOMPARE(logos, 6);
        QCOMPARE(mascots.size(), 2);
        for (QQuickItem* mascot : mascots) {
            QVERIFY(mascot->property("running").toBool());
            QVERIFY(mascot->width() > 0 && mascot->height() > 0);
        }
        const int frame = mascots.first()->property("currentFrame").toInt();
        QTRY_VERIFY(mascots.first()->property("currentFrame").toInt() != frame);
        // The tabs on one line, scrolled to the one picked where they don't fit.
        auto* tabs = page->findChild<QQuickItem*>("aboutTabs");
        QVERIFY(tabs);
        const QQuickItem* picked = tabNamed("technologiesTab");
        QCOMPARE(picked->y(), tabNamed("authorsTab")->y());
        QTRY_VERIFY(picked->mapToItem(tabs, QPointF(0, 0)).x() >= 0
            && picked->mapToItem(tabs, QPointF(picked->width(), 0)).x() <= tabs->width());
        shot("about-technologies");

        QVERIFY(tabNamed("licenseTab"));
        QVERIFY(QMetaObject::invokeMethod(tabNamed("licenseTab"), "clicked"));
        QTRY_VERIFY(license->isVisible() && !authors->isVisible());
        // Reflowed: a paragraph is one line.
        QVERIFY(
            platform.licenseText().contains(QStringLiteral("Permission is hereby granted, free of charge, to any")));
        int paragraphs = 0;
        forEachItem(license, [&paragraphs](QQuickItem* item) {
            if (item->inherits("QQuickText"))
                ++paragraphs;
        });
        QVERIFY(paragraphs > 2); // a paragraph each
        // Within the screen's width.
        auto* content = page->findChild<QQuickItem*>("aboutContent");
        QVERIFY(content);
        QVERIFY(content->width() <= page->width());
        shot("about-license");

        QVERIFY(QMetaObject::invokeMethod(stack, "close"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QTRY_VERIFY(!core.pulseScreen().watching());
    }

    void pagesOpen_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::newRow("phone") << QSize(420, 860);
        QTest::newRow("headunit") << QSize(1920, 1080);
        QTest::newRow("smallunit") << QSize(1280, 720);
    }

    void pagesOpen()
    {
        QFETCH(QSize, size);
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);

        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        QCOMPARE(engine.rootObjects().size(), 1);
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(size);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));

        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(stack);
        auto* playlist = window->findChild<QQuickItem*>("playlist");
        QVERIFY(playlist);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        auto shot = [&](const char* name) {
            QTRY_VERIFY(!stack->property("busy").toBool());
            if (!shots.isEmpty()) {
                QTest::qWait(700); // transitions, async covers
                QDir().mkpath(shots);
                window->grabWindow().save(QStringLiteral("%1/%2-%3.png").arg(shots, QTest::currentDataTag(), name));
            }
        };
        shot("main");
        // What's seldom needed is behind the list's menu: Settings there.
        {
            // The bar's, or the left column's with the screen turned to the
            // track (as a test before may have left it).
            auto* menuButton = window->findChild<QQuickItem*>("listMenu");
            if (menuButton == nullptr || !menuButton->isVisible())
                menuButton = window->findChild<QQuickItem*>("railMenu");
            QVERIFY(menuButton && menuButton->isVisible());
            QMetaObject::invokeMethod(menuButton, "clicked");
            // The bar's menu's, not the left column's.
            const auto shownEntry = [&window]() -> QQuickItem* {
                for (QQuickItem* entry : window->findChildren<QQuickItem*>("settingsEntry")) {
                    if (entry->isVisible())
                        return entry;
                }
                return nullptr;
            };
            QTRY_VERIFY(shownEntry() != nullptr);
            QQuickItem* settingsEntry = shownEntry();
            QTest::qWait(400);
            shot("main-menu");
            QMetaObject::invokeMethod(settingsEntry, "triggered");
            QTRY_COMPARE(window->findChild<QQuickItem*>("stack")->property("depth").toInt(), 2);
            QMetaObject::invokeMethod(window->findChild<QQuickItem*>("stack"), "close");
            QTRY_COMPARE(window->findChild<QQuickItem*>("stack")->property("depth").toInt(), 1);
        }
        // Scrolled, its rows don't come out over the bar above it.
        auto* mainList = window->findChild<QQuickItem*>("mainList");
        QVERIFY(mainList && (mainList->clip() || mainList->parentItem()->clip()));

        // The list's filter opens under its bar, and closes empty.
        playlist->setProperty("filterOpen", true);
        auto* filterField = window->findChild<QQuickItem*>("mainFilter");
        QVERIFY(filterField);
        filterField->setProperty("text", QStringLiteral("t2"));
        QTRY_COMPARE(backend.tracks()->rowCount(), 1);
        // Wide, it takes the title's place; on a phone, whose bar has the way to
        // the sources, it comes out under the bar.
        QTRY_VERIFY(filterField->isVisible());
        if (size.width() > size.height()) {
            auto* titleBlock = window->findChild<QQuickItem*>("listTitleBlock");
            QVERIFY(titleBlock && !titleBlock->isVisible());
        }
        QTest::qWait(300);
        const auto listTop = window->findChild<QQuickItem*>("mainList")->mapToScene(QPointF(0, 0)).y();
        QVERIFY(filterField->mapToScene(QPointF(0, filterField->height())).y() <= listTop);
        shot("main-filter");
        // Nothing matches: that's said, not the way to the Library.
        auto* nothingFound = window->findChild<QQuickItem*>("nothingFound");
        auto* welcome = window->findChild<QQuickItem*>("welcomePanel");
        QVERIFY(nothingFound && welcome && !nothingFound->isVisible());
        filterField->setProperty("text", QStringLiteral("no such track"));
        QTRY_COMPARE(backend.tracks()->rowCount(), 0);
        QTRY_COMPARE(nothingFound->opacity(), 1.0);
        QVERIFY(nothingFound->isVisible());
        QVERIFY(!welcome->isVisible());
        shot("main-nothing-found");
        playlist->setProperty("filterOpen", false);
        QCOMPARE(filterField->property("text").toString(), QString());
        QTRY_COMPARE(backend.tracks()->rowCount(), 2);
        QTRY_VERIFY(!nothingFound->isVisible());
        QVERIFY(!welcome->isVisible());

        // On a head unit, the two modes of the screen: everything has moved when
        // the animation is over, the source's button clear of the cover in both,
        // and turning back restores it all.
        if (size.width() > size.height()) {
            auto* bar = window->findChild<QQuickItem*>("sourceBar");
            auto* panel = window->findChild<QQuickItem*>("trackPanel");
            auto* cover = window->findChild<QQuickItem*>("trackCover");
            auto* details = window->findChild<QQuickItem*>("trackDetails");
            // What shows of it: the list itself keeps its width, and is cut off.
            auto* list = window->findChild<QQuickItem*>("mainList")->parentItem();
            auto* railMenu = window->findChild<QQuickItem*>("railMenu");
            auto* toggle = window->findChild<QObject*>("screenModeToggle");
            QVERIFY(bar && panel && cover && details && list && railMenu && toggle);
            const auto sceneRect = [](QQuickItem* item) {
                return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            };
            const auto settled = [&](const QByteArray& expected) {
                return playlist->property("screenProgress").toReal() == expected.toDouble();
            };
            QTRY_VERIFY(settled("0"));
            const QRectF normalCover = sceneRect(cover);
            const qreal normalList = list->width();
            const qreal normalBar = bar->width();
            const qreal normalTitleScale = window->findChild<QQuickItem*>("trackTitle")->scale();
            QVERIFY(!sceneRect(bar).intersects(normalCover));
            QVERIFY(!railMenu->isVisible());
            QVERIFY(sceneRect(details).top() > normalCover.top());

            // Another track: its cover comes as on the desktop, then is there alone.
            core.activePlaylist().playRow(core.core().playback().currentIndex() == 0 ? 1 : 0);
            QTRY_VERIFY(cover->property("changing").toBool());
            QTest::qWait(120);
            if (const QString dir = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !dir.isEmpty()) {
                window->grabWindow().save(
                    QStringLiteral("%1/%2-cover-changing.png").arg(dir, QTest::currentDataTag()));
                QTest::qWait(150);
                window->grabWindow().save(QStringLiteral("%1/%2-text-wiping.png").arg(dir, QTest::currentDataTag()));
            }
            QTRY_VERIFY(!cover->property("changing").toBool());
            QVERIFY(window->findChild<QQuickItem*>("trackCoverPicture")->property("_showing").toBool());

            auto* playlistLine = findItem(window->contentItem(), QStringLiteral("trackPlaylist"));
            QVERIFY(playlistLine);
            const qreal lineWidth = playlistLine->width();
            QMetaObject::invokeMethod(toggle, "clicked");
            QTest::qWait(150);
            // Under way nothing with a shadow is laid out anew each frame.
            QCOMPARE(playlistLine->width(), lineWidth);
            if (const QString dir = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !dir.isEmpty()) {
                window->grabWindow().save(
                    QStringLiteral("%1/%2-mode-moving.png").arg(dir, QTest::currentDataTag()));
            }
            QTRY_VERIFY(settled("1"));
            // The list that names the playlist is folded away: it's named here, and
            // in the clear of what's on the way down and up from it.
            {
                auto* named = findItem(window->contentItem(), QStringLiteral("trackPlaylist"));
                auto* title = findItem(window->contentItem(), QStringLiteral("trackPlaylistTitle"));
                auto* details = findItem(window->contentItem(), QStringLiteral("trackDetails"));
                QVERIFY(named && title && details);
                QVERIFY(named->isVisible());
                QCOMPARE(named->opacity(), 1.0);
                QCOMPARE(title->property("text").toString(), core.activePlaylist().title());
                QVERIFY(!title->property("text").toString().isEmpty());
                const QRectF rect = named->mapRectToScene(named->boundingRect());
                QVERIFY(rect.top() >= 0);
                QVERIFY(rect.bottom() <= details->mapRectToScene(details->boundingRect()).top());
            }
            // A picture of the new size comes once it has settled, and is what's shown.
            QTRY_COMPARE(window->findChild<QQuickItem*>("trackCoverPicture")->property("_side").toInt(), qRound(window->findChild<QQuickItem*>("trackCoverPicture")->width() * window->devicePixelRatio()));
            // (Nothing to show if the fake's track, whose stream can't be fetched,
            // has been given up on by now: then it's the note.)
            if (!cover->property("_wanted").toString().isEmpty())
                QTRY_VERIFY(window->findChild<QQuickItem*>("trackCoverPicture")->property("_showing").toBool());
            else
                qInfo() << "cover: nothing wanted, hasTrack" << core.nowPlaying().hasTrack();
            if (!cover->property("_wanted").toString().isEmpty())
                QTRY_COMPARE(cover->property("shownSide").toInt(), window->findChild<QQuickItem*>("trackCoverPicture")->property("_side").toInt());
            shot("mode-expanded");
            const QRectF bigCover = sceneRect(cover);
            auto* titleBlock = window->findChild<QQuickItem*>("trackTitle");
            QVERIFY(titleBlock);
            QVERIFY(titleBlock->scale() > normalTitleScale);
            QVERIFY(bigCover.height() > normalCover.height());
            QVERIFY(!sceneRect(bar).intersects(bigCover));
            QCOMPARE(bar->width(), bar->height());
            QVERIFY(list->width() < normalList / 3);
            // The covers in the middle of their column.
            QQuickItem* rowCover = nullptr;
            const std::function<void(QQuickItem*)> findCover = [&](QQuickItem* item) {
                if (rowCover == nullptr && item->objectName() == QStringLiteral("rowCover"))
                    rowCover = item;
                for (QQuickItem* child : item->childItems())
                    findCover(child);
            };
            findCover(list);
            QVERIFY(rowCover);
            QVERIFY(qAbs(sceneRect(rowCover).center().x() - sceneRect(list).center().x()) <= 1.5);
            // And as far from the row's top as from its bottom.
            QQuickItem* row = rowCover;
            while (row && !QByteArray(row->metaObject()->className()).startsWith("TrackRow"))
                row = row->parentItem();
            QVERIFY(row);
            const QRectF rowRect = sceneRect(row);
            const QRectF coverRect = sceneRect(rowCover);
            QVERIFY2(qAbs((coverRect.top() - rowRect.top()) - (rowRect.bottom() - coverRect.bottom())) <= 1.0,
                qPrintable(QStringLiteral("cover %1..%2 in a row %3..%4")
                               .arg(coverRect.top()).arg(coverRect.bottom()).arg(rowRect.top()).arg(rowRect.bottom())));
            QVERIFY(sceneRect(details).left() >= bigCover.right());
            // Nothing of it pushed out of its place.
            QVERIFY(details->implicitWidth() <= details->width());
            QVERIFY(sceneRect(details).right() <= sceneRect(list).left());
            QVERIFY(railMenu->isVisible());
            QVERIFY(sceneRect(railMenu).bottom() > window->height() * 0.8);
            QVERIFY(sceneRect(railMenu).right() <= bigCover.left());

            QMetaObject::invokeMethod(toggle, "clicked");
            QTRY_VERIFY(settled("0"));
            QTRY_COMPARE(list->width(), normalList);
            QCOMPARE(bar->width(), normalBar);
            QVERIFY(!railMenu->isVisible());

            // The source's button goes to the Library, on the active playlist's source.
            QMetaObject::invokeMethod(bar, "clicked");
            QTRY_COMPARE(stack->property("depth").toInt(), 2);
            QCOMPARE(core.library().currentSourceId(), QStringLiteral("fake"));
            QMetaObject::invokeMethod(stack, "close");
            QTRY_COMPARE(stack->property("depth").toInt(), 1);
        }
        {
            // Each cover as far from its row's top as from its bottom.
            QTest::qWait(500);
            int checked = 0;
            const std::function<void(QQuickItem*)> each = [&](QQuickItem* item) {
                if (item->objectName() == QStringLiteral("rowCover")) {
                    QQuickItem* row = item;
                    while (row && !QByteArray(row->metaObject()->className()).startsWith("TrackRow"))
                        row = row->parentItem();
                    if (row && item->isVisible()) {
                        const QRectF r(row->mapToScene(QPointF(0, 0)), QSizeF(row->width(), row->height()));
                        const QRectF c(item->mapToScene(QPointF(0, 0)), QSizeF(item->width(), item->height()));
                        QVERIFY2(qAbs((c.top() - r.top()) - (r.bottom() - c.bottom())) <= 1.0, "cover off centre");
                        ++checked;
                    }
                }
                for (QQuickItem* child : item->childItems())
                    each(child);
            };
            each(playlist->findChild<QQuickItem*>("list") ? playlist->findChild<QQuickItem*>("list") : window->contentItem());
            QVERIFY(checked > 0);
        }
        QMetaObject::invokeMethod(playlist, "libraryRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        shot("library");
        // A tile: plays, and back to the main screen.
        QMetaObject::invokeMethod(&core.library(), "playPlaylist",
            Q_ARG(QString, QStringLiteral("p2")));
        QTRY_COMPARE_WITH_TIMEOUT(stack->property("depth").toInt(), 1, 10000);
        shot("main-after-tile");
        // The mini player's title and cover change like the big panel's.
        if (size.width() <= size.height() * 1.1) {
            auto* nowPlaying = window->findChild<QQuickItem*>("nowPlaying");
            QVERIFY(nowPlaying);
            auto* miniTitle = findItem(nowPlaying, QStringLiteral("trackTitle"));
            auto* miniCover = findItem(nowPlaying, QStringLiteral("trackCoverPicture"));
            QVERIFY(miniTitle && miniCover);
            QTRY_COMPARE(miniTitle->property("currentTitle").toString(), core.nowPlaying().title());
            QTRY_VERIFY(!miniCover->property("changing").toBool());
            QTRY_VERIFY(miniCover->property("_showing").toBool());
            const QString before = core.nowPlaying().title();
            core.activePlaylist().playRow(core.core().playback().currentIndex() == 0 ? 1 : 0);
            QTRY_VERIFY(core.nowPlaying().title() != before);
            QTRY_VERIFY(miniTitle->property("wiping").toBool());
            QTRY_VERIFY(miniCover->property("changing").toBool());
            QVERIFY(miniCover->property("enteringScale").toReal() > 1.0);
            QTest::qWait(150);
            if (const QString dir = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !dir.isEmpty())
                window->grabWindow().save(QStringLiteral("%1/%2-mini-changing.png").arg(dir, QTest::currentDataTag()));
            QTRY_VERIFY(!miniTitle->property("wiping").toBool());
            QTRY_COMPARE(miniTitle->property("currentTitle").toString(), core.nowPlaying().title());
            QTRY_VERIFY(!miniCover->property("changing").toBool());
        }

        // On a phone, Now Playing's background is drawn beforehand: the page has
        // it from its very first frame, rather than rising transparent.
        const bool narrow = size.width() <= size.height() * 1.1;
        if (narrow) {
            auto* preload = window->findChild<QObject*>("auraPreload");
            QVERIFY(preload);
            QTRY_COMPARE(preload->property("status").toInt(), 1); // Image.Ready
        }
        QMetaObject::invokeMethod(playlist, "nowPlayingRequested");
        if (narrow) {
            auto* aura = window->findChild<QQuickItem*>("nowPlayingAura");
            QVERIFY(aura);
            QCOMPARE(aura->property("color").value<QColor>().alpha(), 255);
            QVERIFY(aura->property("ready").toBool());
            if (const QString dir = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !dir.isEmpty())
                window->grabWindow().save(QStringLiteral("%1/%2-nowplaying-first-frame.png").arg(dir, QTest::currentDataTag()));
        }
        // A head unit has the track on its main screen: nothing comes over that.
        auto* nowPlayingSheet = window->findChild<QQuickItem*>("nowPlayingSheet");
        QVERIFY(nowPlayingSheet);
        QTRY_COMPARE(nowPlayingSheet->property("progress").toReal(), narrow ? 1.0 : 0.0);
        if (narrow) {
            shot("nowplaying");
            QMetaObject::invokeMethod(nowPlayingSheet, "close");
            QTRY_COMPARE(nowPlayingSheet->property("progress").toReal(), 0.0);
        }

        // A playlist's page, and the sheet of a track from it.
        QMetaObject::invokeMethod(playlist, "libraryRequested");
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        auto* library = window->findChild<QQuickItem*>("library");
        QVERIFY(library);
        QMetaObject::invokeMethod(library, "openPlaylist", Q_ARG(QVariant, QStringLiteral("p1")));
        QTRY_COMPARE(stack->property("depth").toInt(), 3);
        QTRY_COMPARE(backend.openTracks()->rowCount(), 2);
        shot("playlist");
        auto* page = window->findChild<QQuickItem*>("playlistScreen");
        QVERIFY(page);
        core.trackScreen().showOpenRow(0);
        QMetaObject::invokeMethod(page, "trackMenuRequested");
        shot("track-sheet");
        QMetaObject::invokeMethod(window->findChild<QObject*>("trackSheet"), "close");

        // Saving the playlist, behind a track that never ends (the fake's
        // "slow"): the header's button rings, the main screen's indicator
        // shows, and the Downloads page lists both.
        core.core().downloads().setEnabled(true);
        Track slow;
        slow.id = QStringLiteral("slow");
        slow.title = QStringLiteral("Slow one");
        core.core().downloads().downloadTrack(QStringLiteral("fake"), slow);
        // The header's, of the phone's or the wide layout's.
        const auto shownButton = [page]() -> QQuickItem* {
            for (QQuickItem* button : page->findChildren<QQuickItem*>("downloadPlaylist")) {
                if (button->isVisible())
                    return button;
            }
            return nullptr;
        };
        QTRY_VERIFY(shownButton() != nullptr);
        QQuickItem* downloadButton = shownButton();
        // A tap starts it; once it's under way, a tap goes on to the page,
        // where it can be stopped.
        QMetaObject::invokeMethod(downloadButton, "clicked");
        QTRY_COMPARE(downloadButton->property("downloading").toBool(), true);
        QCOMPARE(stack->property("depth").toInt(), 3);
        // The main screen's list menu rings meanwhile, and leads to the page.
        auto* listMenu = window->findChild<QQuickItem*>("listMenu");
        QVERIFY(listMenu);
        QTRY_COMPARE(listMenu->property("downloading").toBool(), true);
        auto* downloadsEntry = window->findChild<QObject*>("downloadsEntry");
        QVERIFY(downloadsEntry);
        QTRY_COMPARE(downloadsEntry->property("available").toBool(), true);
        shot("playlist-saving");
        QMetaObject::invokeMethod(downloadButton, "clicked");
        QTRY_COMPARE(stack->property("depth").toInt(), 4);
        QTRY_COMPARE(backend.downloads()->rowCount(), 2);
        // Once only, asked again.
        QMetaObject::invokeMethod(window, "openDownloads");
        QCOMPARE(stack->property("depth").toInt(), 4);
        shot("downloads");
        core.core().downloads().cancelAll();
        QTRY_COMPARE(downloadButton->property("downloading").toBool(), false);
        QTRY_COMPARE(listMenu->property("downloading").toBool(), false);
        // Over, still listed until cleared: the way to the page stays.
        QCOMPARE(playlist->property("hasDownloads").toBool(), true);
        core.core().downloads().clearFinished();
        QTRY_COMPARE(backend.downloads()->rowCount(), 0);
        QTRY_COMPARE(playlist->property("hasDownloads").toBool(), false);
        QCOMPARE(downloadsEntry->property("available").toBool(), false);
        core.core().downloads().setEnabled(false);
        QMetaObject::invokeMethod(stack, "close");
        QTRY_COMPARE(stack->property("depth").toInt(), 3);

        QMetaObject::invokeMethod(stack, "close");
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        // A message over the Library.
        core.core().messages().error(QStringLiteral("Something went wrong"));
        QObject* toasts = window->findChild<QObject*>("appToast");
        QTRY_COMPARE(toasts->property("count").toInt(), 1);
        // The cards are a list's delegates: reached by the item tree, not by QObject parents.
        std::function<void(QQuickItem*, QList<QObject*>&)> collectCards = [&](QQuickItem* item, QList<QObject*>& out) {
            if (item->objectName() == QLatin1String("toastCard"))
                out.append(item);
            for (QQuickItem* child : item->childItems())
                collectCards(child, out);
        };
        const auto cards = [&] {
            QList<QObject*> out;
            collectCards(qobject_cast<QQuickItem*>(toasts), out);
            return out;
        };
        QTRY_COMPARE(cards().size(), 1);
        QObject* first = cards().first();
        QCOMPARE(first->property("isError").toBool(), true);
        shot("message");
        // A message with a technical line behind it: stacks with the first one,
        // closable, and unfolding keeps it up.
        core.core().messages().error(QStringLiteral("YouTube Music: no network connection"),
            QStringLiteral("HTTPSConnectionPool(host='music.youtube.com'): Max retries exceeded"));
        QTRY_COMPARE(toasts->property("count").toInt(), 2);
        QObject* toast = nullptr;
        QTRY_VERIFY((toast = [&] {
            for (QObject* card : cards()) {
                if (!card->property("details").toString().isEmpty())
                    return card;
            }
            return static_cast<QObject*>(nullptr);
        }()) != nullptr);
        // The new one at the bottom, the first pushed up above it, both fully in.
        QQuickItem* older = qobject_cast<QQuickItem*>(first)->parentItem();
        QQuickItem* newer = qobject_cast<QQuickItem*>(toast)->parentItem();
        QTRY_COMPARE(newer->opacity(), 1.0);
        const qreal gap = toasts->property("spacing").toReal();
        QTRY_VERIFY(qAbs(older->y() + older->height() + gap - newer->y()) < 0.5);
        shot("messages");
        QObject* chevron = toast->findChild<QObject*>("toastChevron");
        QObject* close = toast->findChild<QObject*>("toastClose");
        QVERIFY(chevron != nullptr && close != nullptr);
        QCOMPARE(chevron->property("visible").toBool(), true);
        QMetaObject::invokeMethod(chevron, "clicked");
        QCOMPARE(toast->property("expanded").toBool(), true);
        QVERIFY(toast->property("shownText").toString().contains(QStringLiteral("Max retries")));
        // The first one runs out; the unfolded one stays.
        QTest::qWait(4500);
        QTRY_COMPARE(toasts->property("count").toInt(), 1);
        QMetaObject::invokeMethod(close, "clicked");
        QTRY_COMPARE(toasts->property("count").toInt(), 0);

        // Swiped away, to either side; a short drag lets it come back.
        std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
        for (const int way : {-1, 1}) {
            core.core().messages().error(QStringLiteral("Swipe me away"));
            QTRY_COMPARE(cards().size(), 1);
            auto* card = qobject_cast<QQuickItem*>(cards().first());
            QQuickItem* cell = card->parentItem();
            QTRY_COMPARE(cell->opacity(), 1.0);
            const QPoint from = card->mapToScene(QPointF(card->width() / 3, card->height() / 2)).toPoint();
            const auto swipe = [&](int by) {
                QTest::touchEvent(window, finger.get()).press(0, from, window);
                for (int i = 1; i <= 10; ++i) {
                    QTest::qWait(30);
                    QTest::touchEvent(window, finger.get()).move(0, from + QPoint(by * i / 10, 0), window);
                }
                // Stopped before lifting: nothing is thrown, the distance decides.
                QTest::qWait(200);
                QTest::touchEvent(window, finger.get()).release(0, from + QPoint(by, 0), window);
            };
            swipe(way * qRound(card->width() * 0.15));
            QTRY_COMPARE(cell->property("swiped").toReal(), 0.0);
            QCOMPARE(toasts->property("count").toInt(), 1);
            swipe(way * qRound(card->width() * 0.5));
            QVERIFY(cell->property("swiped").toReal() * way > 0);
            QTRY_COMPARE(toasts->property("count").toInt(), 0);
        }
    }
    void playbackPositionExtrapolatesAndResets()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Item {
                property alias reported: now.positionMs
                property alias playing: now.playing
                property real shown: PlaybackPosition.positionMs
                QtObject {
                    id: now
                    property real positionMs: 1000
                    property real durationMs: 10000
                    property bool playing: true
                    property bool hasTrack: true
                    signal trackChanged()
                }
                Component.onCompleted: {
                    PowerSaver.mode = PowerSaver.On
                    PowerSaver.fps = 5
                    PlaybackPosition.source = now
                }
                Component.onDestruction: {
                    PlaybackPosition.source = null
                    PowerSaver.mode = PowerSaver.Off
                    PowerSaver.fps = 5
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        QQuickWindow window;
        qobject_cast<QQuickItem*>(object.get())->setParentItem(window.contentItem());
        window.show();
        window.requestActivate();
        QTRY_VERIFY(object->property("shown").toDouble() >= 1200);
        const double beforeReport = object->property("shown").toDouble();
        object->setProperty("reported", beforeReport + 50);
        QCOMPARE(object->property("shown").toDouble(), beforeReport);
        object->setProperty("reported", 5000);
        QCOMPARE(object->property("shown").toDouble(), beforeReport);
        QTRY_VERIFY(object->property("shown").toDouble() >= 5200);
        object->setProperty("playing", false);
        QCOMPARE(object->property("shown").toDouble(), 5000.0);
        QTest::qWait(300);
        QCOMPARE(object->property("shown").toDouble(), 5000.0);
        object->setProperty("reported", 2000);
        QCOMPARE(object->property("shown").toDouble(), 5000.0);
        QTRY_COMPARE(object->property("shown").toDouble(), 2000.0);
    }

    void ambientClockUsesSelectedRate()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Item {
                property alias timeMs: clock.timeMs
                property alias running: clock.running
                signal tick(real dtMs)
                AmbientClock { id: clock; running: true; onTick: dtMs => parent.tick(dtMs) }
                Component.onCompleted: { PowerSaver.mode = PowerSaver.On; PowerSaver.fps = 5 }
                function fullRate() { PowerSaver.mode = PowerSaver.Off }
                Component.onDestruction: { PowerSaver.mode = PowerSaver.Off; PowerSaver.fps = 5 }
            }
        )", QUrl());
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto* item = qobject_cast<QQuickItem*>(object.get());
        QQuickWindow window;
        item->setParentItem(window.contentItem());
        window.show();
        QSignalSpy ticks(object.get(), SIGNAL(tick(double)));
        const double startedAt = Power::AmbientClock::instance().nowMs();
        QTest::qWait(1100);
        QVERIFY2(ticks.count() >= 4 && ticks.count() <= 6, qPrintable(QString::number(ticks.count())));
        const double slowTime = object->property("timeMs").toDouble();
        QVERIFY(slowTime - startedAt >= 750 && slowTime - startedAt <= 1200);
        ticks.clear();
        QVERIFY(QMetaObject::invokeMethod(object.get(), "fullRate"));
        QTest::qWait(1100);
        QVERIFY2(ticks.count() > 15, qPrintable(QString::number(ticks.count())));
        QVERIFY(object->property("timeMs").toDouble() > slowTime + 900);
        object->setProperty("running", false);
        const double stopped = object->property("timeMs").toDouble();
        ticks.clear();
        QTest::qWait(250);
        QCOMPARE(ticks.count(), 0);
        QCOMPARE(object->property("timeMs").toDouble(), stopped);
    }

    void powerSaverBadgeFollowsModeAndOpensSettings()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const auto restore = qScopeGuard([&] { saver.setMode(mode); });
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        QCOMPARE(engine.rootObjects().size(), 1);
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        auto* playlist = window->findChild<QQuickItem*>("playlist");
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(playlist && stack);
        saver.setMode(Power::PowerSaver::Mode::Off);
        auto* badge = playlist->findChild<QQuickItem*>("powerSaverBadge");
        QVERIFY(badge);
        QVERIFY(!badge->isVisible());
        saver.setMode(Power::PowerSaver::Mode::On);
        QTRY_VERIFY(badge->isVisible());
        QCOMPARE(badge->property("iconOnly").toBool(), true);
        QCOMPARE(badge->property("text").toString(), QStringLiteral("Battery saver"));

        // The badge leads to the battery saver's page itself, and back is
        // where it was pressed.
        const auto openSettings = [&](QQuickItem* fromBadge) {
            QSignalSpy clicked(fromBadge, SIGNAL(clicked()));
            const QPoint at = fromBadge->mapToScene(QPointF(fromBadge->width() / 2, fromBadge->height() / 2)).toPoint();
            QTest::mouseClick(window, Qt::LeftButton, {}, at);
            QCOMPARE(clicked.count(), 1);
            QTRY_COMPARE(stack->property("depth").toInt(), fromBadge == badge ? 2 : 3);
            QTRY_VERIFY(window->findChild<QQuickItem*>("batterySettings") != nullptr);
            QVERIFY(window->findChild<QQuickItem*>("settings") == nullptr);
            auto* battery = window->findChild<QQuickItem*>("batterySettings");
            QTRY_VERIFY(!stack->property("busy").toBool());
            QVERIFY(QMetaObject::invokeMethod(battery, "closeRequested"));
            QTRY_VERIFY(!stack->property("busy").toBool());
        };
        openSettings(badge);
        QTRY_COMPARE(stack->property("depth").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(playlist, "libraryRequested"));
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QTRY_VERIFY(!stack->property("busy").toBool());
        auto* library = window->findChild<QQuickItem*>("library");
        QVERIFY(library);
        auto* libraryBadge = library->findChild<QQuickItem*>("powerSaverBadge");
        QVERIFY(libraryBadge);
        QTRY_VERIFY(libraryBadge->isVisible());
        QCOMPARE(libraryBadge->property("iconOnly").toBool(), true);
        window->resize(1920, 1080);
        QTRY_COMPARE(libraryBadge->property("iconOnly").toBool(), false);
        QTRY_VERIFY(libraryBadge->width() > libraryBadge->height());
        openSettings(libraryBadge);
        QTRY_COMPARE(stack->property("depth").toInt(), 2);
        QTRY_VERIFY(window->findChild<QQuickItem*>("library") != nullptr);
        saver.setMode(Power::PowerSaver::Mode::Off);
        QTRY_VERIFY(!libraryBadge->isVisible());
    }

    void ambientClocksShareOnePhase()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 200; height: 100; visible: true
                property alias secondRunning: second.running
                signal firstTick(real timeMs)
                signal secondTick(real timeMs)
                AmbientClock { id: first; running: true; onTick: firstTick(timeMs) }
                AmbientClock { id: second; running: false; onTick: secondTick(timeMs) }
                function stopClocks() { first.running = false; second.running = false }
                Component.onCompleted: { PowerSaver.mode = PowerSaver.On; PowerSaver.fps = 5 }
                Component.onDestruction: { PowerSaver.mode = PowerSaver.Off }
            }
        )", QUrl());
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        QSignalSpy first(object.get(), SIGNAL(firstTick(double)));
        QSignalSpy second(object.get(), SIGNAL(secondTick(double)));
        // Join off phase, before the first tick. Joining must not start a new timer.
        QTest::qWait(70);
        object->setProperty("secondRunning", true);
        QTest::qWait(1030);
        QVERIFY(first.count() >= 4 && first.count() <= 6);
        QCOMPARE(second.count(), first.count());
        for (int i = 0; i < first.count(); ++i)
            QCOMPARE(first.at(i).at(0).toDouble(), second.at(i).at(0).toDouble());
        auto* driver = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "CoreAmbientClock");
        QVERIFY(driver);
        QSignalSpy idle(driver, SIGNAL(tick(double)));
        QVERIFY(QMetaObject::invokeMethod(object.get(), "stopClocks"));
        QTest::qWait(300);
        QCOMPARE(idle.count(), 0);
    }

    void playerProgressOnlyChangesOnAmbientTicks()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                id: window
                width: 420; height: 300; visible: true
                property alias reported: now.positionMs
                property alias buffer: now.bufferedMs
                property alias fractions: seek.preloadFractions
                QtObject {
                    id: now
                    property real positionMs: 1000
                    property real durationMs: 200000
                    property real bufferedMs: 2000
                    property bool playing: true
                    property bool hasTrack: true
                    function seek(target) { positionMs = target }
                }
                SeekBar {
                    id: seek
                    width: parent.width
                    positionMs: PlaybackPosition.valueFor(now)
                    durationMs: PlaybackPosition.durationFor(now)
                    bufferedMs: PlaybackPosition.bufferFor(now)
                    preloadFractions: []
                }
                CircularLoader { objectName: "sampledRing"; y: 150; progress: now.positionMs / now.durationMs }
                function seekNow() { PlaybackPosition.seek(now, 60000) }
                Component.onCompleted: {
                    PowerSaver.mode = PowerSaver.On
                    PowerSaver.fps = 5
                    PlaybackPosition.source = now
                }
                Component.onDestruction: {
                    PlaybackPosition.source = null
                    PowerSaver.mode = PowerSaver.Off
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow*>(object.get())));
        auto* slider = object->findChild<QObject*>("positionSlider");
        auto* buffer = object->findChild<QQuickItem*>("buffered");
        object->setProperty("fractions", QVariantList { 0.0 });
        auto* content = qobject_cast<QQuickWindow*>(object.get())->contentItem();
        QTRY_VERIFY(findItem(content, QStringLiteral("cellFill")) != nullptr);
        auto* fill = findItem(content, QStringLiteral("cellFill"));
        auto* ring = object->findChild<QQuickItem*>("sampledRing");
        QVERIFY(slider && buffer && fill && ring);
        QSignalSpy preload(fill, SIGNAL(widthChanged()));
        QSignalSpy ringChanges(ring, ring->metaObject()->property(ring->metaObject()->indexOfProperty("_shown")).notifySignal());
        QSignalSpy positions(slider, SIGNAL(valueChanged()));
        QSignalSpy buffers(buffer, SIGNAL(widthChanged()));
        for (int i = 1; i <= 50; ++i) {
            // Each report jumps by more than 1 s: discontinuities also wait
            // for the common tick unless they are an explicit seek.
            object->setProperty("reported", i * 2000);
            object->setProperty("buffer", i * 3000);
            object->setProperty("fractions", QVariantList { i / 50.0 });
            QTest::qWait(20);
        }
        QVERIFY2(positions.count() >= 4 && positions.count() <= 6, qPrintable(QString::number(positions.count())));
        QVERIFY2(buffers.count() >= 4 && buffers.count() <= 6, qPrintable(QString::number(buffers.count())));
        QVERIFY2(preload.count() >= 4 && preload.count() <= 6, qPrintable(QString::number(preload.count())));
        QVERIFY2(ringChanges.count() >= 4 && ringChanges.count() <= 6, qPrintable(QString::number(ringChanges.count())));
        QVERIFY(QMetaObject::invokeMethod(object.get(), "seekNow"));
        QCOMPARE(slider->property("value").toDouble(), 60000.0);
    }

    // Back goes a page back whatever was touched before it, and wherever the
    // focus is: it never closes the app from a page deeper than the main one.
    void backNeverClosesFromADeeperPage()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        auto* main = window->findChild<QQuickItem*>("playlist");
        auto* sheet = window->findChild<QQuickItem*>("nowPlayingSheet");
        QVERIFY(stack && main && sheet);
        const auto depth = [&] { return stack->property("depth").toInt(); };

        // The seek bar, in the player over the stack, leaves the focus there.
        QTRY_VERIFY(window->findChild<QQuickItem*>("nowPlaying") != nullptr);
        QMetaObject::invokeMethod(sheet, "open");
        QTRY_COMPARE(sheet->property("progress").toReal(), 1.0);
        auto* slider = findItem(window->findChild<QQuickItem*>("nowPlaying"), QStringLiteral("positionSlider"));
        QVERIFY(slider);
        QTRY_VERIFY(slider->isEnabled());
        QSignalSpy pressed(slider, SIGNAL(pressedChanged()));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
                          slider->mapToScene(slider->boundingRect().center()).toPoint());
        QCOMPARE(pressed.count(), 2);
        QTest::keyClick(window, Qt::Key_Back);
        QTRY_COMPARE(sheet->property("progress").toReal(), 0.0);
        QMetaObject::invokeMethod(main, "settingsRequested");
        QTRY_COMPARE(depth(), 2);
        QTest::keyClick(window, Qt::Key_Back);
        QTRY_COMPARE(depth(), 1);

        // A dialog takes Back for itself: the page under it stays, and on the
        // main page so does the app. Taken as it's pressed, or Android closes
        // the window on the release. Escape here: Qt's popups have Back do the
        // same, but only as built for Android.
        auto* dialog = window->findChild<QObject*>("browserOffer");
        QVERIFY(dialog);
        const auto backClosesTheDialog = [&] {
            QMetaObject::invokeMethod(dialog, "show", Q_ARG(QVariant, QStringLiteral("https://example.com")),
                                      Q_ARG(QVariant, QStringLiteral("absent")));
            if (!QTest::qWaitFor([&] { return dialog->property("opened").toBool(); }))
                return false;
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QCoreApplication::sendEvent(window, &press);
            return press.isAccepted() && QTest::qWaitFor([&] { return !dialog->property("visible").toBool(); });
        };
        QVERIFY(backClosesTheDialog());
        QMetaObject::invokeMethod(main, "settingsRequested");
        QTRY_COMPARE(depth(), 2);
        QVERIFY(backClosesTheDialog());
        QCOMPARE(depth(), 2);
        // The next one is the page's again.
        QTest::keyClick(window, Qt::Key_Back);
        QTRY_COMPARE(depth(), 1);

        // Focus nowhere near the stack: Android closes the window then.
        window->setProperty("closeIsBack", true);
        QMetaObject::invokeMethod(main, "aboutRequested");
        QTRY_COMPARE(depth(), 2);
        window->contentItem()->setFocus(false);
        QVERIFY(!stack->hasActiveFocus());
        QVERIFY(!window->close());
        QVERIFY(window->isVisible());
        QTRY_COMPARE(depth(), 1);
        QVERIFY(stack->hasActiveFocus());
        // On the main page Back does close it.
        QVERIFY(window->close());
    }

    void pullToRefreshTriggersPastThresholdAndCancelsShortPull()
    {
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                id: win
                width: 360
                height: 640
                visible: true
                property bool allowRefresh: true
                property bool busy: false
                property int triggers: 0
                ScrollList {
                    id: list
                    objectName: "testList"
                    anchors.fill: parent
                    pullRefreshEnabled: win.allowRefresh
                    refreshing: win.busy
                    onRefreshRequested: {
                        win.triggers += 1
                        win.busy = true
                    }
                    model: 20
                    delegate: Item {
                        width: list.width
                        height: 48
                    }
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(object.get());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* ptr = findItem(window->contentItem(), QStringLiteral("pullToRefresh"));
        auto* badge = findItem(window->contentItem(), QStringLiteral("pullToRefreshBadge"));
        QVERIFY(ptr && badge);

        std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
        const auto pull = [&](int distance) {
            QTest::touchEvent(window, finger.get()).press(0, QPoint(180, 80), window);
            QTest::qWait(16);
            constexpr int steps = 10;
            for (int i = 1; i <= steps; ++i) {
                QTest::touchEvent(window, finger.get()).move(0, QPoint(180, 80 + distance * i / steps), window);
                QTest::qWait(16);
            }
            QTest::touchEvent(window, finger.get()).release(0, QPoint(180, 80 + distance), window);
        };

        // Short pull below threshold cancels without triggering.
        pull(40);
        QTest::qWait(250);
        QCOMPARE(object->property("triggers").toInt(), 0);
        QVERIFY(!ptr->property("active").toBool());
        QTRY_COMPARE(badge->property("opacity").toReal(), 0.0);

        // Pull past threshold triggers and keeps indicator visible until busy clears.
        pull(260);
        QTRY_COMPARE(object->property("triggers").toInt(), 1);
        QVERIFY(ptr->property("active").toBool());
        QTRY_VERIFY(badge->property("opacity").toReal() > 0.9);

        object->setProperty("busy", false);
        QTRY_VERIFY(!ptr->property("active").toBool());
        QTRY_COMPARE(badge->property("opacity").toReal(), 0.0);

        // Disabled pull-to-refresh ignores pulls.
        object->setProperty("allowRefresh", false);
        pull(260);
        QTest::qWait(250);
        QCOMPARE(object->property("triggers").toInt(), 1);
    }

    void remoteSettingsPage_data()
    {
        QTest::addColumn<bool>("split");
        QTest::newRow("local") << false;
        QTest::newRow("split") << true;
    }

    void remoteSettingsPage()
    {
        QFETCH(bool, split);
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        const auto reset = qScopeGuard([&] { core.remoteControl().setEnabled(false); });
        core.remoteControl().setEnabled(false);

        QStringList hosts = { QStringLiteral("192.168.1.5"), QStringLiteral("10.0.0.2") };
        core.remoteControl().setAddressProvider([&hosts] { return hosts; });

        std::unique_ptr<Remote::Host> host;
        std::unique_ptr<Ui::Backend> backend;
        if (split) {
            host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
            QVERIFY(host->listening());
            backend = std::make_unique<Ui::Backend>(dir.filePath("core.sock"));
        } else {
            backend = std::make_unique<Ui::Backend>(core);
        }
        QTRY_VERIFY(backend->ready());

        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        QStringList reportableErrors;
        QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& warnings) {
            for (const QQmlError& warning : warnings) {
                if (Ui::isReportableQmlError(warning))
                    reportableErrors.append(warning.toString());
            }
        });
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("emoji"), new Ui::EmojiImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(backend.get()) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));

        // Open Settings -> Web remote.
        QVERIFY(QMetaObject::invokeMethod(window->findChild<QQuickItem*>("playlist"), "settingsRequested"));
        QTRY_VERIFY(window->findChild<QQuickItem*>("settings") != nullptr);
        auto* settings = window->findChild<QQuickItem*>("settings");
        auto* remoteRow = findItem(settings, QStringLiteral("remoteSettingsRow"));
        QVERIFY(remoteRow);
        QVERIFY(QMetaObject::invokeMethod(remoteRow, "clicked"));
        QTRY_VERIFY(window->findChild<QQuickItem*>("remoteSettings") != nullptr);
        auto* page = window->findChild<QQuickItem*>("remoteSettings");

        auto* toggle = findItem(page, QStringLiteral("remoteEnabled"));
        auto* codeCell = findItem(page, QStringLiteral("remoteCode"));
        auto* noNetwork = findItem(page, QStringLiteral("remoteNoNetwork"));
        auto* newCodeCell = findItem(page, QStringLiteral("remoteNewCodeCell"));
        auto* qr = findItem(page, QStringLiteral("remoteQr"));
        auto* linkText = findItem(page, QStringLiteral("remoteLink"));
        auto* address = findItem(page, QStringLiteral("remoteAddress"));
        auto* nextNetwork = findItem(page, QStringLiteral("remoteNextNetwork"));
        auto* newCode = findItem(page, QStringLiteral("remoteNewCode"));
        QVERIFY(toggle && codeCell && noNetwork && newCodeCell && qr && linkText && address && nextNetwork && newCode);

        QTRY_COMPARE(toggle->property("checked").toBool(), false);
        QTRY_VERIFY(!codeCell->isVisible());
        QTRY_VERIFY(!noNetwork->isVisible());
        QTRY_VERIFY(!newCodeCell->isVisible());

        // Turn on: QR code, link, network switcher and New code appear.
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggled", Q_ARG(bool, true)));
        QTRY_VERIFY(core.remoteControl().running());
        QTRY_COMPARE(toggle->property("checked").toBool(), true);
        QTRY_VERIFY(codeCell->isVisible());
        QTRY_VERIFY(newCodeCell->isVisible());
        QTRY_VERIFY(!noNetwork->isVisible());
        const QString firstLink = core.remoteControl().shownLink();
        QVERIFY(!firstLink.isEmpty());
        QTRY_COMPARE(qr->property("text").toString(), firstLink);
        QTRY_COMPARE(linkText->property("text").toString(), firstLink);
        QTRY_VERIFY(address->property("text").toString().contains(QStringLiteral("192.168.1.5:")));
        QVERIFY(nextNetwork->isVisible());

        // Switch to the next network.
        QVERIFY(QMetaObject::invokeMethod(nextNetwork, "clicked"));
        QTRY_VERIFY(address->property("text").toString().contains(QStringLiteral("10.0.0.2:")));

        // New code changes the key in the link.
        const QString beforeNewCode = core.remoteControl().shownLink();
        QVERIFY(QMetaObject::invokeMethod(newCode, "clicked"));
        QTRY_VERIFY(core.remoteControl().shownLink() != beforeNewCode);
        QTRY_COMPARE(linkText->property("text").toString(), core.remoteControl().shownLink());

        // No addresses while running: shows the offline hint instead of the code.
        hosts.clear();
        core.remoteControl().refreshAddresses();
        QTRY_VERIFY(!codeCell->isVisible());
        QTRY_VERIFY(noNetwork->isVisible());

        // Turn off: everything folds away.
        QVERIFY(QMetaObject::invokeMethod(toggle, "toggled", Q_ARG(bool, false)));
        QTRY_VERIFY(!core.remoteControl().enabled());
        QTRY_VERIFY(!noNetwork->isVisible());
        QTRY_VERIFY(!newCodeCell->isVisible());

        QVERIFY2(reportableErrors.isEmpty(), qPrintable(reportableErrors.join(QLatin1Char('\n'))));
    }

    // The room left under a long list for the round button comes and goes with
    // the list's length, which it must not be worked out from in a circle.
    void theRoomUnderTheListFollowsItsLength()
    {
        QueueScreen screen;
        QStringList errors;
        QObject::connect(&screen.engine, &QQmlEngine::warnings, &screen.engine, [&](const QList<QQmlError>& warnings) {
            for (const QQmlError& warning : warnings) {
                if (Ui::isReportableQmlError(warning))
                    errors.append(warning.toString());
            }
        });
        screen.open(0);
        if (QTest::currentTestFailed())
            return;
        const auto margin = [&] { return screen.list->property("bottomMargin").toReal(); };
        const auto add = [&](int from, int to) {
            for (int i = from; i <= to; ++i) {
                Track track;
                track.id = QStringLiteral("a%1").arg(i);
                track.title = QStringLiteral("Added %1").arg(i);
                track.durationMs = 180000;
                screen.core.core().activePlaylist().addToQueue(QStringLiteral("fake"), track);
            }
            QTRY_COMPARE(screen.list->property("count").toInt(), to + 2);
        };
        QTRY_COMPARE(margin(), 0.0);
        // Row by row past the screen's end, then many at once.
        for (int i = 1; i <= 16; ++i) {
            add(i, i);
            if (QTest::currentTestFailed())
                return;
            QTest::qWait(40);
        }
        add(17, 60);
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY(margin() > 0);
        // To its very end and back, the height of the window changing too.
        for (const int height : { 860, 600, 1000, 860 }) {
            screen.window->resize(420, height);
            QTest::qWait(60);
            QMetaObject::invokeMethod(screen.list, "positionViewAtEnd");
            QTest::qWait(60);
            QMetaObject::invokeMethod(screen.list, "positionViewAtBeginning");
            QTest::qWait(60);
        }
        // Scrolled to its end, and then narrowed to a few rows, the current one
        // among them.
        auto& playlist = screen.core.core().activePlaylist();
        const auto entries = playlist.entries();
        const auto added = std::find_if(entries.cbegin(), entries.cend(),
            [](const auto& entry) { return entry.track.title == QStringLiteral("Added 33"); });
        QVERIFY(added != entries.cend());
        playlist.playRow(int(added - entries.cbegin()));
        auto& main = screen.core.mainScreen();
        QTest::qWait(700); // the list has gone to the current row
        for (const char* narrowed : { "Added 3", "Added 33" }) {
            main.setFilter(QString());
            QTRY_COMPARE(screen.list->property("count").toInt(), 62);
            QTRY_VERIFY(margin() > 0);
            QMetaObject::invokeMethod(screen.list, "positionViewAtEnd");
            QTest::qWait(40);
            // Without the current row and with it again, before the list has
            // laid itself out.
            main.setFilter(QStringLiteral("Added 1"));
            main.setFilter(QLatin1String(narrowed));
            QTRY_COMPARE(screen.list->property("count").toInt(), main.rows().rowCount());
            QTRY_COMPARE(margin() > 0, screen.list->property("contentHeight").toReal() > screen.list->height());
        }
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n'))));
    }

    // Android ends the core's process while the app is away: the pages that are
    // up keep what they show, with no error, and go on with the new core.
    void aLostCoreLeavesTheOpenPagesWhole_data()
    {
        QTest::addColumn<QString>("opener");
        QTest::addColumn<QString>("name");
        QTest::newRow("search") << "searchPage" << "searchPage";
        QTest::newRow("source settings") << "sourceSettingsPage" << "sourceSettings";
        QTest::newRow("proxy") << "proxyPage" << "proxy";
    }

    void aLostCoreLeavesTheOpenPagesWhole()
    {
        QFETCH(QString, opener);
        QFETCH(QString, name);
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        playFake(core);
        auto host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        QStringList errors;
        QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& warnings) {
            for (const QQmlError& warning : warnings) {
                if (Ui::isReportableQmlError(warning))
                    errors.append(warning.toString());
            }
        });
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("emoji"), new Ui::EmojiImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        QQmlExpression open(qmlContext(window), window, QStringLiteral("stack.open(%1)").arg(opener));
        open.evaluate();
        QVERIFY2(!open.hasError(), qPrintable(open.error().toString()));
        QTRY_VERIFY(window->findChild<QQuickItem*>(name) != nullptr);
        QTest::qWait(400);

        QObject* mainScreen = backend.mainScreen();
        QObject* settings = backend.settingsScreen();
        const int rows = core.mainScreen().rows().rowCount();
        QVERIFY(rows > 0);
        QVERIFY(QMetaObject::invokeMethod(mainScreen, "setFilter", Q_ARG(QString, QStringLiteral("no such track"))));
        QTRY_COMPARE(core.mainScreen().rows().rowCount(), 0);

        host.reset();
        QTRY_VERIFY(!backend.ready());
        QCOMPARE(backend.mainScreen(), mainScreen);
        QCOMPARE(backend.settingsScreen(), settings);
        QTest::qWait(400);
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n'))));

        host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        // Told anew: the page's own filter, which is none.
        QTRY_COMPARE(core.mainScreen().rows().rowCount(), rows);
        QTRY_COMPARE(backend.tracks()->rowCount(), rows);
        // Live again, both ways.
        QVERIFY(QMetaObject::invokeMethod(mainScreen, "setFilter", Q_ARG(QString, QStringLiteral("no such track"))));
        QTRY_COMPARE(backend.tracks()->rowCount(), 0);
        QVERIFY(startScreenGone(window));
        QVERIFY2(errors.isEmpty(), qPrintable(errors.join(QLatin1Char('\n'))));
    }

    // A finger that swipes the page, or up and down over a setting, isn't a tap
    // on it, wherever in the cell it came down.
    void swipesDontToggleSwitches_data()
    {
        QTest::addColumn<bool>("onSwitch");
        QTest::addColumn<bool>("scrolls");
        for (bool scrolls : { true, false }) {
            QTest::addRow("cell, %s", scrolls ? "scrolls" : "fits") << false << scrolls;
            QTest::addRow("switch, %s", scrolls ? "scrolls" : "fits") << true << scrolls;
        }
    }
    void swipesDontToggleSwitches()
    {
        QFETCH(bool, onSwitch);
        QFETCH(bool, scrolls);
        QQmlApplicationEngine engine;
        engine.addImportPath(QStringLiteral("qrc:/"));
        engine.loadData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import Cloudmus.Mobile
            ApplicationWindow {
                width: 420; height: 600; visible: true
                property bool scrolls
                property int toggles: 0
                SettingsSubpage {
                    anchors.fill: parent
                    SettingsGroup {
                        SettingSwitch {
                            objectName: "cell"
                            title: "Setting"
                            description: "What it does, in a few words that take more than one line of the cell to say."
                            onToggled: toggles++
                        }
                    }
                    Item { implicitHeight: scrolls ? 1500 : 10; implicitWidth: 10 }
                }
            }
        )", QUrl(QStringLiteral("qrc:/test/SwitchHost.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        window->setProperty("scrolls", scrolls);
        QTest::qWait(400);
        auto* cell = findItem(window->contentItem(), QStringLiteral("cell"));
        QVERIFY(cell);
        const QPoint at = onSwitch ? cell->mapToScene(QPointF(cell->width() - 40, cell->height() / 2)).toPoint()
                                   : cell->mapToScene(QPointF(80, cell->height() / 2)).toPoint();
        std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
        // The flick over, and a moment for a tap that comes late.
        const auto still = [&]() {
            QTest::qWait(50);
            for (auto* view = cell->parentItem(); view; view = view->parentItem()) {
                if (view->property("contentY").isValid())
                    QTRY_VERIFY(!view->property("moving").toBool());
            }
            QTest::qWait(50);
        };
        const auto swipe = [&](std::initializer_list<int> path) {
            QTest::touchEvent(window, finger.get()).press(0, at, window);
            int y = 0;
            for (int to : path) {
                for (const int from = y; y != to;) {
                    y += to > from ? 4 : -4;
                    QTest::qWait(8);
                    QTest::touchEvent(window, finger.get()).move(0, at + QPoint(0, y), window);
                }
            }
            QTest::touchEvent(window, finger.get()).release(0, at + QPoint(0, y), window);
            still();
        };
        for (const auto& path : { std::initializer_list<int> { -20 }, { 20 }, { -100 }, { 100 }, { -40, 0 }, { 40, 0 } }) {
            swipe(path);
            QVERIFY2(window->property("toggles").toInt() == 0, qPrintable(QStringLiteral("to %1").arg(*path.begin())));
            for (auto* view = cell->parentItem(); view; view = view->parentItem()) {
                if (view->property("contentY").isValid())
                    view->setProperty("contentY", 0);
            }
            QTest::qWait(50);
        }
        // Thrown, one after another, the next as the page still goes: few moves,
        // the last of them with the finger already up.
        for (const int step : { 12, 30, 70 }) {
            for (int way : { -1, 1, -1, 1, -1, 1 }) {
                QTest::touchEvent(window, finger.get()).press(0, at, window);
                QTest::qWait(4);
                for (int i = 1; i <= 3; ++i) {
                    QTest::touchEvent(window, finger.get()).move(0, at + QPoint(0, way * step * i), window);
                    QTest::qWait(4);
                }
                QTest::touchEvent(window, finger.get()).release(0, at + QPoint(0, way * step * 4), window);
                QTest::qWait(60);
                QVERIFY2(window->property("toggles").toInt() == 0, qPrintable(QStringLiteral("thrown by %1").arg(step * way)));
            }
            still();
        }
        const auto taken = [&]() {
            const int count = window->property("toggles").toInt();
            window->setProperty("toggles", 0);
            return count;
        };
        // No move at all in between.
        int jumped = 0;
        for (const int far : { -60, 60, -15, 15 }) {
            QTest::touchEvent(window, finger.get()).press(0, at, window);
            QTest::touchEvent(window, finger.get()).release(0, at + QPoint(0, far), window);
            QTest::qWait(60);
            jumped += taken();
        }
        // The page goes sooner than the finger is out of a tap's reach, which a
        // phone has wider: by its speed.
        auto* hints = QGuiApplication::styleHints();
        const int reach = hints->startDragDistance();
        const auto restore = qScopeGuard([&]() { hints->setStartDragDistance(reach); });
        hints->setStartDragDistance(24);
        int shortOnes = 0;
        for (const int way : { -1, 1, -1, 1 }) {
            QTest::touchEvent(window, finger.get()).press(0, at, window);
            for (int i = 1; i <= 4; ++i) {
                QTest::qWait(8);
                QTest::touchEvent(window, finger.get()).move(0, at + QPoint(0, way * 5 * i), window);
            }
            QTest::touchEvent(window, finger.get()).release(0, at + QPoint(0, way * 20), window);
            still();
            shortOnes += taken();
        }
        // A touch that only stops the page.
        int stopped = 0;
        if (scrolls) {
            for (int i = 0; i < 3; ++i) {
                QTest::touchEvent(window, finger.get()).press(0, at + QPoint(0, 300), window);
                for (int move = 1; move <= 5; ++move) {
                    QTest::qWait(8);
                    QTest::touchEvent(window, finger.get()).move(0, at + QPoint(0, 300 - move * 12), window);
                }
                QTest::touchEvent(window, finger.get()).release(0, at + QPoint(0, 240), window);
                QTest::qWait(60);
                const QPoint now = cell->mapToScene(QPointF(onSwitch ? cell->width() - 40 : 80, cell->height() / 2)).toPoint();
                QTest::touchEvent(window, finger.get()).press(0, now, window);
                QTest::qWait(60);
                QTest::touchEvent(window, finger.get()).release(0, now, window);
                still();
                stopped += taken();
                for (auto* view = cell->parentItem(); view; view = view->parentItem()) {
                    if (view->property("contentY").isValid())
                        view->setProperty("contentY", 0);
                }
                QTest::qWait(100);
            }
        }
        QVERIFY2(jumped + shortOnes + stopped == 0, qPrintable(QStringLiteral("jumped %1, short %2, stopping %3")
            .arg(jumped).arg(shortOnes).arg(stopped)));
        // The page at rest, a tap is a tap.
        QTest::qWait(300);
        swipe({ 4 });
        QCOMPARE(window->property("toggles").toInt(), 1);
    }

    // The microphone's permission first, then what's shown while it listens.
    void speakersAreAdjustedByTheMicrophone()
    {
        QQmlApplicationEngine engine;
        engine.addImportPath(QStringLiteral("qrc:/"));
        engine.addImageProvider(QStringLiteral("emoji"), new Ui::EmojiImageProvider);
        engine.loadData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import Cloudmus.Mobile
            ApplicationWindow {
                width: 420; height: 860; visible: true
                color: Theme.surface100
                property alias remote: remote
                property alias platform: platform
                QtObject {
                    id: platform
                    property int asked: 0
                    property bool kept: false
                    signal microphoneAnswered(bool granted)
                    function requestMicrophone() { asked++ }
                    function keepScreenOn(on) { kept = on }
                }
                QtObject {
                    id: remote
                    property int started: 0
                    property int cancelled: 0
                    property bool calibrationAvailable: true
                    property string calibrationHint: "Too loud: 🦊 & co"
                    property var calibration: ({ state: "idle" })
                    property int speakerOffsetMaxMs: 1000
                    property int speakerOffsetStepMs: 5
                    property string microphone: ""
                    property var microphones: [{ id: "a", name: "Phone, bottom" }, { id: "b", name: "Phone, back" }]
                    property var speakerPlaces: [{ place: "stereo", name: "Stereo" }]
                    property var speakers: [
                        { id: "", own: true, emoji: "", place: "stereo", offsetMs: 0, volume: 64 },
                        { id: "g1", own: false, emoji: "🦊", place: "stereo", offsetMs: -35, volume: 100 }]
                    function refreshMicrophones() {}
                    function setMicrophone(id) { microphone = id }
                    function startCalibration() { started++ }
                    function cancelCalibration() { cancelled++ }
                }
                SpeakerRoom {
                    objectName: "room"
                    x: 16; y: 16; width: 388
                    remote: remote
                    platform: platform
                }
            }
        )", QUrl(QStringLiteral("qrc:/test/SpeakerRoomHost.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* remote = window->property("remote").value<QObject*>();
        auto* platform = window->property("platform").value<QObject*>();
        auto* room = findItem(window->contentItem(), QStringLiteral("room"));
        QVERIFY(remote && platform && room);
        auto* button = findItem(room, QStringLiteral("speakerCalibrate"));
        auto* meters = findItem(room, QStringLiteral("speakerMeters"));
        auto* microphones = findItem(room, QStringLiteral("speakerMicrophone"));
        QVERIFY(button && meters && microphones);
        QVERIFY(!meters->isVisible());
        QTRY_VERIFY(microphones->isVisible());
        QCOMPARE(microphones->property("count").toInt(), 3);

        clickCenter(window, button);
        QCOMPARE(platform->property("asked").toInt(), 1);
        QCOMPARE(remote->property("started").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(platform, "microphoneAnswered", Q_ARG(bool, true)));
        QCOMPARE(remote->property("started").toInt(), 1);
        // The other room's question isn't this one's.
        QVERIFY(QMetaObject::invokeMethod(platform, "microphoneAnswered", Q_ARG(bool, true)));
        QCOMPARE(remote->property("started").toInt(), 1);

        const auto signal = [](double db, double level, bool good) {
            return QVariantMap { { "db", db }, { "level", level }, { "good", good } };
        };
        remote->setProperty("calibration",
            QVariantMap { { "state", "running" }, { "progress", 0.6 }, { "level", 0.7 },
                { "signals", QVariantMap { { "", signal(24, 1, true) }, { "g1", signal(5, 0.25, false) } } },
                { "limited", QStringList { "g1" } }, { "sounding", QStringList { "g1" } } });
        // Who is heard is lit, whoever was chosen: the first row is this device's.
        {
            QList<bool> lit;
            forEachItem(room, [&](QQuickItem* item) {
                if (item->objectName() == QStringLiteral("speakerChip"))
                    lit.append(item->property("checked").toBool());
            });
            QCOMPARE(lit, (QList<bool> { false, true }));
        }
        QTRY_VERIFY(meters->isVisible());
        QTRY_VERIFY(!microphones->isVisible());
        QVERIFY(platform->property("kept").toBool());
        QVERIFY(!findItem(room, QStringLiteral("speakerVolume"))->isEnabled());
        QVERIFY(findItem(room, QStringLiteral("speakerSignal"))->property("good").toBool());
        // The first row is this device's.
        QVERIFY(!findItem(room, QStringLiteral("speakerLimited"))->isVisible());
        QCOMPARE(findItem(room, QStringLiteral("speakerHint"))->property("content").toString(), QStringLiteral("Too loud: 🦊 & co"));
        // What is tried shows as it changes, on the way there first.
        auto* volume = findItem(room, QStringLiteral("speakerVolume"));
        auto* offset = findItem(room, QStringLiteral("speakerOffset"));
        const auto own = [](int volume, int offsetMs) {
            return QVariantMap { { "id", "" }, { "own", true }, { "emoji", "" }, { "place", "stereo" },
                { "offsetMs", offsetMs }, { "volume", volume } };
        };
        const QVariant guest = remote->property("speakers").toList().value(1);
        remote->setProperty("speakers", QVariantList { own(20, 200), guest });
        QCOMPARE_GT(volume->property("value").toDouble(), 20.0);
        QCOMPARE_LT(offset->property("_shown").toDouble(), 200.0);
        QTRY_COMPARE(volume->property("value").toDouble(), 20.0);
        QTRY_COMPARE(offset->property("_shown").toDouble(), 200.0);
        // Its emoji as a picture, the rest as it is.
        const QString hint = findItem(room, QStringLiteral("speakerHint"))->property("text").toString();
        QVERIFY2(hint.startsWith(QStringLiteral("Too loud: <img src=\"image://emoji/%F0%9F%A6%8A\"")), qPrintable(hint));
        QVERIFY2(hint.endsWith(QStringLiteral("> &amp; co")), qPrintable(hint));
        if (const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !shots.isEmpty()) {
            QTest::qWait(600);
            QVERIFY(window->grabWindow().save(QDir(shots).filePath(QStringLiteral("speaker-adjusting.png"))));
        }
        clickCenter(window, button);
        QCOMPARE(remote->property("cancelled").toInt(), 1);
        remote->setProperty("calibration", QVariantMap { { "state", "failed" } });
        QTRY_VERIFY(!meters->isVisible());
        QVERIFY(!platform->property("kept").toBool());
        // By hand it's there at once.
        remote->setProperty("speakers", QVariantList { own(70, 5), guest });
        QCOMPARE(volume->property("value").toDouble(), 70.0);
        QCOMPARE(offset->property("_shown").toDouble(), 5.0);
    }

    // The permission first; refused, it stays off and says why. Then the
    // microphone is seen while it listens.
    void speakersAreKeptInStepByTheMicrophone()
    {
        QQmlApplicationEngine engine;
        engine.addImportPath(QStringLiteral("qrc:/"));
        engine.addImageProvider(QStringLiteral("emoji"), new Ui::EmojiImageProvider);
        engine.loadData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import Cloudmus.Mobile
            ApplicationWindow {
                width: 420; height: 460; visible: true
                color: Theme.surface100
                property alias remote: remote
                property alias platform: platform
                QtObject {
                    id: platform
                    property int asked: 0
                    signal microphoneAnswered(bool granted)
                    function requestMicrophone() { asked++ }
                }
                QtObject {
                    id: remote
                    property bool syncCheck: false
                    property string syncCheckHint: "In step: 🦊"
                    property real syncCheckLevel: 0
                    property string microphoneUse: ""
                    property string microphoneUseText: microphoneUse
                    property var calibration: ({ state: "idle" })
                    function setSyncCheck(on) { syncCheck = on }
                }
                SpeakerSyncCheck {
                    objectName: "check"
                    x: 16; y: 16; width: 388
                    remote: remote
                    platform: platform
                }
            }
        )", QUrl(QStringLiteral("qrc:/test/SpeakerSyncCheckHost.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window && QTest::qWaitForWindowExposed(window));
        auto* remote = window->property("remote").value<QObject*>();
        auto* platform = window->property("platform").value<QObject*>();
        auto* check = findItem(window->contentItem(), QStringLiteral("check"));
        QVERIFY(remote && platform && check);
        auto* toggle = findItem(check, QStringLiteral("speakerSyncCheck"));
        auto* listening = findItem(check, QStringLiteral("speakerListening"));
        auto* hint = findItem(check, QStringLiteral("speakerSyncCheckHint"));
        auto* level = findItem(check, QStringLiteral("speakerListeningLevel"));
        QVERIFY(toggle && listening && hint && level);
        QVERIFY(!hint->isVisible() && !listening->isVisible());

        clickCenter(window, toggle);
        QTRY_COMPARE(platform->property("asked").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(platform, "microphoneAnswered", Q_ARG(bool, false)));
        QVERIFY(!remote->property("syncCheck").toBool());
        QTRY_VERIFY(hint->isVisible());

        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval());
        clickCenter(window, toggle);
        QTRY_COMPARE(platform->property("asked").toInt(), 2);
        QVERIFY(QMetaObject::invokeMethod(platform, "microphoneAnswered", Q_ARG(bool, true)));
        QVERIFY(remote->property("syncCheck").toBool());
        QCOMPARE(hint->property("content").toString(), remote->property("syncCheckHint").toString());

        remote->setProperty("syncCheckLevel", 0.6);
        remote->setProperty("microphoneUse", QStringLiteral("listening"));
        QTRY_VERIFY(listening->isVisible() && level->isVisible());
        QCOMPARE(level->property("value").toDouble(), 0.6);
        if (const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !shots.isEmpty()) {
            QTest::qWait(600);
            QVERIFY(window->grabWindow().save(QDir(shots).filePath(QStringLiteral("speaker-listening.png"))));
        }
        remote->setProperty("microphoneUse", QStringLiteral("looking"));
        QTRY_VERIFY(!level->isVisible() && listening->isVisible());
        // The calibration shows its own.
        remote->setProperty("microphoneUse", QStringLiteral("listening"));
        remote->setProperty("calibration", QVariantMap { { "state", "running" } });
        QTRY_VERIFY(!listening->isVisible());
        remote->setProperty("calibration", QVariantMap());
        remote->setProperty("microphoneUse", QString());
        QTRY_VERIFY(!listening->isVisible());
    }

    void remoteGuestsStripAndBlocking_data()
    {
        QTest::addColumn<bool>("split");
        QTest::newRow("local") << false;
        QTest::newRow("split") << true;
    }

    void remoteGuestsStripAndBlocking()
    {
        QFETCH(bool, split);
        QTemporaryDir dir;
        Config::Settings().setWebRemoteBlockedGuests({ });
        App::MobileCore core({ dir.filePath("core.ini") });
        const auto reset = qScopeGuard([&] {
            core.remoteControl().setEnabled(false);
            Config::Settings().setWebRemoteBlockedGuests({ });
        });
        core.nowPlaying().setVolume(100);
        core.remoteControl().setAddressProvider([] { return QStringList { QStringLiteral("127.0.0.1") }; });
        core.remoteControl().setEnabled(true);
        QVERIFY(core.remoteControl().running());

        std::unique_ptr<Remote::Host> host;
        std::unique_ptr<Ui::Backend> backend;
        if (split) {
            host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
            QVERIFY(host->listening());
            backend = std::make_unique<Ui::Backend>(dir.filePath("core.sock"));
        } else {
            backend = std::make_unique<Ui::Backend>(core);
        }
        QTRY_VERIFY(backend->ready());

        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        QStringList reportableErrors;
        QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& warnings) {
            for (const QQmlError& warning : warnings) {
                if (Ui::isReportableQmlError(warning))
                    reportableErrors.append(warning.toString());
            }
        });
        engine.addImageProvider(QStringLiteral("emoji"), new Ui::EmojiImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { QStringLiteral("backend"), QVariant::fromValue(backend.get()) },
            { QStringLiteral("platform"), QVariant::fromValue(&platform) },
        });
        engine.loadData(
            "import QtQuick\n"
            "import QtQuick.Controls.Basic\n"
            "import Cloudmus.Mobile\n"
            "ApplicationWindow {\n"
            "    id: hostWin\n"
            "    required property QtObject backend\n"
            "    required property QtObject platform\n"
            "    width: 420; height: 720; visible: true\n"
            "    Item { id: overlay; anchors.fill: parent }\n"
            "    RemoteGuestsStrip {\n"
            "        objectName: 'guestsStrip'\n"
            "        x: 16; y: 600\n"
            "        remote: hostWin.backend.remoteControl\n"
            "        bubbleParent: overlay\n"
            "    }\n"
            "    TrackPanel {\n"
            "        objectName: 'panel'\n"
            "        x: 16; y: 80; width: 388; height: 500\n"
            "        nowPlaying: hostWin.backend.nowPlaying\n"
            "        remote: hostWin.backend.remoteControl\n"
            "    }\n"
            "    SpeakerSheet {\n"
            "        objectName: 'speakerSheet'\n"
            "        remote: hostWin.backend.remoteControl\n"
            "        platform: hostWin.platform\n"
            "    }\n"
            "    RemoteSettingsPage {\n"
            "        objectName: 'remoteSettings'\n"
            "        visible: false\n"
            "        backend: hostWin.backend\n"
            "        platform: hostWin.platform\n"
            "    }\n"
            "}\n",
            QUrl(QStringLiteral("qrc:/test/RemoteGuestsHost.qml")));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window != nullptr);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* strip = window->findChild<QQuickItem*>(QStringLiteral("guestsStrip"));
        auto* settingsPage = window->findChild<QQuickItem*>(QStringLiteral("remoteSettings"));
        QVERIFY(strip && settingsPage);
        QTRY_COMPARE(strip->property("hasGuests").toBool(), false);

        const int port = core.remoteControl().port();
        const QByteArray key = core.core().settings().webRemoteKey().toLatin1();
        auto connectGuest = [&](const QByteArray& id, const QString& emoji) {
            auto sock = std::make_unique<QTcpSocket>();
            sock->setProxy(QNetworkProxy::NoProxy);
            const QByteArray req = "GET /api/events?animal=" + QUrl::toPercentEncoding(emoji)
                + "&manual=1 HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer " + key
                + "\r\nX-CloudMus-Client: " + id + "\r\n\r\n";
            QObject::connect(sock.get(), &QTcpSocket::connected, sock.get(), [s = sock.get(), req]() { s->write(req); });
            sock->connectToHost(QHostAddress::LocalHost, quint16(port));
            return sock;
        };

        auto g1 = connectGuest("mobGuest_000001", QStringLiteral("🦊"));
        auto g2 = connectGuest("mobGuest_000002", QStringLiteral("🐱"));
        auto g3 = connectGuest("mobGuest_000003", QStringLiteral("🐼"));
        QTRY_COMPARE(strip->property("guests").toList().size(), 3);
        QCOMPARE(strip->property("stacked").toBool(), false);

        // Two of them become speakers. The settings only allow it and lead to them.
        auto* roomCell = findItem(settingsPage, QStringLiteral("remoteSpeakerRoom"));
        QVERIFY(roomCell);
        settingsPage->setSize(QSizeF(420, 720));
        settingsPage->setVisible(true);
        QTRY_VERIFY(!roomCell->isVisible());
        auto* allow = findItem(settingsPage, QStringLiteral("remoteSpeakers"));
        QVERIFY(allow && QMetaObject::invokeMethod(allow, "toggled", Q_ARG(bool, true)));
        QTRY_VERIFY(roomCell->isVisible());
        QSignalSpy asked(settingsPage, SIGNAL(speakersRequested()));
        QVERIFY(QMetaObject::invokeMethod(roomCell, "clicked"));
        QCOMPARE(asked.size(), 1);
        settingsPage->setVisible(false);
        auto* overall = findItem(window->contentItem(), QStringLiteral("overallVolume"));
        QVERIFY(overall && !overall->isVisible());
        std::vector<std::unique_ptr<QTcpSocket>> joins;
        for (const QByteArray& id : { "mobGuest_000001", "mobGuest_000003" }) {
            auto& sock = joins.emplace_back(std::make_unique<QTcpSocket>());
            sock->setProxy(QNetworkProxy::NoProxy);
            const QByteArray join = R"({"on":true,"place":"rear"})";
            const QByteArray bytes = "POST /api/speaker HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer " + key
                + "\r\nX-CloudMus-Client: " + id + "\r\nContent-Type: application/json\r\nContent-Length: "
                + QByteArray::number(join.size()) + "\r\n\r\n" + join;
            QObject::connect(sock.get(), &QTcpSocket::connected, sock.get(), [s = sock.get(), bytes]() { s->write(bytes); });
            sock->connectToHost(QHostAddress::LocalHost, quint16(port));
            QTRY_COMPARE(core.remoteControl().speakers().size(), qsizetype(joins.size()) + 1);
        }
        // Android's service that gives the microphone with the screen off is
        // there only while there's something to listen to.
        QVERIFY(core.listeningNotice().title.isEmpty());
        core.remoteControl().setSyncCheck(true);
        QVERIFY(!core.listeningNotice().title.isEmpty() && !core.listeningNotice().channelName.isEmpty());
        core.remoteControl().setSyncCheck(false);
        QVERIFY(core.listeningNotice().title.isEmpty());
        auto* speakerSheet = window->findChild<QObject*>(QStringLiteral("speakerSheet"));
        QVERIFY(speakerSheet && QMetaObject::invokeMethod(speakerSheet, "open"));
        QTRY_VERIFY(speakerSheet->property("opened").toBool());
        auto* room = findItem(speakerSheet->property("contentItem").value<QQuickItem*>(), QStringLiteral("speakerPlaces"));
        QVERIFY(room);
        room = room->parentItem();
        QTRY_COMPARE(room->property("speakers").toList().size(), 3);
        const auto tap = [&](const char* place) {
            auto* button = findItem(room, QStringLiteral("speakerPlace-") + QLatin1String(place));
            return button && QMetaObject::invokeMethod(button, "clicked");
        };
        const auto placeOf = [&](int index) {
            return core.remoteControl().speakers().at(index).toMap().value(QStringLiteral("place")).toString();
        };
        QVERIFY(tap("frontLeft"));
        QTRY_COMPARE(placeOf(0), QStringLiteral("frontLeft"));
        QVERIFY(room->setProperty("chosenId", QStringLiteral("mobGuest_000003")));
        QTRY_VERIFY(room->property("guestChosen").toBool());
        QVERIFY(tap("rearRight"));
        QTRY_COMPARE(placeOf(2), QStringLiteral("rearRight"));
        QCOMPARE(placeOf(1), QStringLiteral("rear"));
        core.remoteControl().setSpeakerOffset(QStringLiteral("mobGuest_000003"), -120);
        // A row for each: this device, then the guests in their order.
        const auto inRow = [&](int index, const char* name) -> QQuickItem* {
            int seen = 0;
            const auto children = room->childItems();
            for (QQuickItem* child : children) {
                if (child->objectName() == QLatin1String("speakerRow") && seen++ == index)
                    return findItem(child, QLatin1String(name));
            }
            return nullptr;
        };
        auto* offset = inRow(2, "speakerOffset");
        QVERIFY(offset);
        core.remoteControl().setSpeakerVolume(QStringLiteral("mobGuest_000001"), 40);
        QTRY_VERIFY(inRow(1, "speakerVolume") && inRow(1, "speakerVolume")->property("value").toInt() == 40);
        QCOMPARE(inRow(2, "speakerVolume")->property("value").toInt(), 100);
        // Everyone's, in the player; not where a swipe on the cover sets it (a head unit).
        QTRY_VERIFY(overall->isVisible());
        auto* panel = window->findChild<QQuickItem*>(QStringLiteral("panel"));
        QVERIFY(panel && panel->setProperty("volumeOnCover", true));
        QTRY_VERIFY(!overall->isVisible());
        panel->setProperty("volumeOnCover", false);
        QTRY_VERIFY(overall->isVisible());
        core.nowPlaying().setVolume(80);
        QTRY_COMPARE(overall->property("value").toInt(), 80);
        QVERIFY(overall->setProperty("value", 50) && QMetaObject::invokeMethod(overall, "moved"));
        QTRY_COMPARE(core.nowPlaying().volume(), 50);
        QCOMPARE(core.remoteControl().speakers().at(1).toMap().value(QStringLiteral("volume")).toInt(), 40);
        // Several taps in a row go out as one change, the last.
        QVERIFY(QMetaObject::invokeMethod(inRow(1, "speakerOffset"), "moved", Q_ARG(int, 5)));
        QVERIFY(QMetaObject::invokeMethod(inRow(1, "speakerOffset"), "moved", Q_ARG(int, 10)));
        QCOMPARE(inRow(1, "speakerOffset")->property("value").toInt(), 10);
        QTRY_COMPARE(
            core.remoteControl().speakers().at(1).toMap().value(QStringLiteral("offsetMs")).toDouble(), 10.0);
        QTRY_COMPARE(offset->property("value").toInt(), -120);
        // Back to zero in one tap; a zero has nothing to reset.
        QVERIFY(!inRow(0, "speakerOffsetReset")->isEnabled());
        QVERIFY(inRow(1, "speakerOffsetReset")->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(inRow(1, "speakerOffsetReset"), "clicked"));
        QTRY_COMPARE(core.remoteControl().speakers().at(1).toMap().value(QStringLiteral("offsetMs")).toDouble(), 0.0);
        QTRY_VERIFY(!inRow(1, "speakerOffsetReset")->isEnabled());
        // How busy the network is with them, by what their pages say.
        const auto report = [&](const QByteArray& id, int took) {
            auto& sock = joins.emplace_back(std::make_unique<QTcpSocket>());
            sock->setProxy(QNetworkProxy::NoProxy);
            const QByteArray bytes = "GET /api/sound/none?format=opus&from=0&got=48000&size=36000&buffer=5000&misses=0&took="
                + QByteArray::number(took) + " HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer " + key
                + "\r\nX-CloudMus-Client: " + id + "\r\n\r\n";
            QObject::connect(sock.get(), &QTcpSocket::connected, sock.get(), [s = sock.get(), bytes]() { s->write(bytes); });
            sock->connectToHost(QHostAddress::LocalHost, quint16(port));
        };
        auto* networkText = findItem(room, QStringLiteral("speakerNetworkText"));
        QVERIFY(networkText && networkText->isVisible());
        report("mobGuest_000001", 120);
        report("mobGuest_000003", 350);
        QTRY_VERIFY(networkText->property("text").toString().startsWith(QStringLiteral("35%")));
        const auto shoot = [&](QQuickItem* item, const char* name) {
            const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
            if (shots.isEmpty())
                return;
            QTest::qWait(600);
            const auto grab = item->grabToImage();
            QVERIFY(grab);
            QSignalSpy ready(grab.get(), &QQuickItemGrabResult::ready);
            QVERIFY(ready.wait());
            QVERIFY(grab->saveToFile(QDir(shots).filePath(QLatin1String(name))));
        };
        shoot(room, "speaker-room.png");
        shoot(strip, "guests-speakers.png");
        report("mobGuest_000003", 2500);
        const auto networkHint
            = [&]() { return core.remoteControl().speakerNetwork().value(QStringLiteral("hint")).toString(); };
        QTRY_VERIFY(!networkHint().isEmpty());
        QTRY_COMPARE(findItem(room, QStringLiteral("speakerHint"))->property("content").toString(), networkHint());
        // On their animals too: two play along, one of them chokes.
        QTRY_COMPARE(strip->property("_speakerIds").toList().size(), 2);
        shoot(room, "speaker-room-strained.png");
        shoot(strip, "guests-speakers-strained.png");
        // Pressed with nothing playing it needs no track, but a microphone: it
        // says so, in the hint's place.
        class NoMicrophone : public WebRemote::MicrophoneCapture {
            QVariantList devices() override { return { }; }
            QString start(const QString&, double) override { return QStringLiteral("no_microphone"); }
            bool interrupted() const override { return false; }
            float takePeak() override { return 0; }
            Recording recorded() const override { return { }; }
            Recording stop() override { return { }; }
        };
        core.remoteControl().setCalibrationCapture(std::make_unique<NoMicrophone>());
        auto* calibrate = findItem(room, QStringLiteral("speakerCalibrate"));
        auto* hint = findItem(room, QStringLiteral("speakerHint"));
        QVERIFY(calibrate && calibrate->isVisible() && hint);
        const QString before = hint->property("content").toString();
        QVERIFY(QMetaObject::invokeMethod(calibrate, "clicked"));
        QTRY_COMPARE(core.remoteControl().calibration().value(QStringLiteral("error")).toString(),
            QStringLiteral("no_microphone"));
        QTRY_COMPARE(hint->property("content").toString(), core.remoteControl().calibrationHint());
        QVERIFY(hint->property("content").toString() != before);

        core.remoteControl().setSpeakersAllowed(false);
        QTRY_COMPARE(core.remoteControl().speakers().size(), 1);
        QTRY_COMPARE(room->property("guestChosen").toBool(), false);
        // Nothing left to adjust: it goes, and so does everyone's volume, low as it is.
        QTRY_VERIFY(!speakerSheet->property("visible").toBool());
        QVERIFY(core.nowPlaying().volume() < 100);
        QTRY_VERIFY(!overall->isVisible());
        core.nowPlaying().setVolume(100);

        // Activity signal propagates over local and QtRO split modes.
        QTcpSocket actSock;
        actSock.setProxy(QNetworkProxy::NoProxy);
        const QByteArray body = "{\"volume\":70}";
        const QByteArray post = "POST /api/player/volume HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer " + key
            + "\r\nX-CloudMus-Client: mobGuest_000001\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: "
            + QByteArray::number(body.size()) + "\r\n\r\n" + body;
        QByteArray actReply;
        QObject::connect(&actSock, &QTcpSocket::connected, &actSock, [&actSock, post]() { actSock.write(post); });
        QObject::connect(
            &actSock, &QTcpSocket::readyRead, &actSock, [&actSock, &actReply]() { actReply += actSock.readAll(); });
        actSock.connectToHost(QHostAddress::LocalHost, quint16(port));
        QVERIFY(QTest::qWaitFor(
            [&]() { return actSock.state() == QAbstractSocket::UnconnectedState && !actReply.isEmpty(); }, 3000));
        QVERIFY(actReply.startsWith("HTTP/1.1 204"));

        QTRY_COMPARE(strip->property("activityShown").toBool(), true);
        QCOMPARE(strip->property("activityText").toString(), QStringLiteral("Volume 70%"));
        QTRY_COMPARE_WITH_TIMEOUT(strip->property("activityShown").toBool(), false, 2500);

        // 4th guest switches to horizontal stack and enables morphing tray.
        auto g4 = connectGuest("mobGuest_000004", QStringLiteral("🐸"));
        QTRY_COMPARE(strip->property("guests").toList().size(), 4);
        QCOMPARE(strip->property("stacked").toBool(), true);
        strip->setProperty("trayOpen", true);
        QCOMPARE(strip->property("trayOpen").toBool(), true);

        // Disconnect via remote replica collapses back to row (3 guests).
        QVERIFY(QMetaObject::invokeMethod(backend->remoteControl(), "disconnectGuest",
            Q_ARG(QString, QStringLiteral("mobGuest_000004"))));
        QTRY_COMPARE(strip->property("guests").toList().size(), 3);
        QTRY_COMPARE(strip->property("stacked").toBool(), false);
        QTRY_COMPARE(strip->property("trayOpen").toBool(), false);

        // Block and unblock via remote replica and verify blockedGuests list updates.
        QVERIFY(QMetaObject::invokeMethod(backend->remoteControl(), "blockGuest",
            Q_ARG(QString, QStringLiteral("mobGuest_000001"))));
        QTRY_COMPARE(settingsPage->property("blockedGuests").toList().size(), 1);
        const QString blockId = settingsPage->property("blockedGuests").toList().first().toMap().value("id").toString();
        QVERIFY(!blockId.isEmpty());
        QVERIFY(QMetaObject::invokeMethod(backend->remoteControl(), "unblockGuest", Q_ARG(QString, blockId)));
        QTRY_COMPARE(settingsPage->property("blockedGuests").toList().size(), 0);

        QVERIFY2(reportableErrors.isEmpty(), qPrintable(reportableErrors.join(QLatin1Char('\n'))));
    }

    void theVolumeComesBackWithoutSpeakers_data()
    {
        QTest::addColumn<int>("systemVolume");
        QTest::addColumn<int>("left");
        QTest::newRow("phone") << 60 << 100;
        // A head unit: the player's own is the volume its user sets.
        QTest::newRow("fixed system volume") << -1 << 40;
    }

    // Everyone's volume has no slider once the last speaker has gone.
    void theVolumeComesBackWithoutSpeakers()
    {
        QFETCH(int, systemVolume);
        QFETCH(int, left);
        QTemporaryDir dir;
        App::MobileCore::Paths paths { dir.filePath("core.ini") };
        paths.speakersGoneAfterMs = 300;
        App::MobileCore core(paths);
        auto& remote = core.remoteControl();
        // The settings are the other tests' too.
        const auto reset = qScopeGuard([&] {
            core.nowPlaying().setVolume(100);
            remote.setSyncCheck(false);
            remote.setSpeakersAllowed(false);
            remote.setEnabled(false);
        });
        remote.setVolumeControl({ [systemVolume] { return systemVolume; }, [](int) { } });
        remote.setSpeakersAllowed(true);
        remote.setEnabled(true);
        QTRY_VERIFY(remote.port() > 0);
        std::vector<std::unique_ptr<QTcpSocket>> sockets;
        const auto send = [&](const QByteArray& request, const QByteArray& body) {
            auto& socket = sockets.emplace_back(std::make_unique<QTcpSocket>());
            socket->setProxy(QNetworkProxy::NoProxy);
            socket->connectToHost(QHostAddress::LocalHost, quint16(remote.port()));
            QVERIFY(socket->waitForConnected());
            socket->write(request + " HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer "
                + core.core().settings().webRemoteKey().toLatin1()
                + "\r\nX-CloudMus-Client: volGuest_000001\r\nContent-Type: application/json\r\nContent-Length: "
                + QByteArray::number(body.size()) + "\r\n\r\n" + body);
        };
        send("GET /api/events?animal=" + QUrl::toPercentEncoding(QStringLiteral("🦊")) + "&manual=1", { });
        QTRY_COMPARE(remote.connectedGuests().size(), 1);
        send("POST /api/speaker", R"({"on":true,"place":"rear"})");
        QTRY_COMPARE(remote.speakers().size(), 2);

        core.nowPlaying().setVolume(40);
        // The service for the microphone lasts as long as there's a speaker,
        // and not through a rest.
        const auto listens = [&] { return !core.listeningNotice().title.isEmpty(); };
        remote.setSyncCheck(true);
        QVERIFY(listens());
        QTest::qWait(600);
        QCOMPARE(core.nowPlaying().volume(), 40);
        QVERIFY(listens());
        remote.setRestAfter(100);
        QTRY_VERIFY(!listens());
        remote.setRestAfter(60000);
        QVERIFY(listens());
        send("POST /api/speaker", R"({"on":false})");
        QTRY_COMPARE(remote.speakers().size(), 1);
        QCOMPARE(core.nowPlaying().volume(), 40);
        QVERIFY(listens());
        QTest::qWait(600);
        QCOMPARE(core.nowPlaying().volume(), left);
        QVERIFY(!listens());
    }

    void wideScreenHasTheSpeakersButton_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::newRow("headunit") << QSize(1792, 1080);
        QTest::newRow("smallunit") << QSize(1280, 720);
        QTest::newRow("phoneonside") << QSize(900, 420);
        QTest::newRow("smallphoneonside") << QSize(720, 330);
    }

    // A head unit has no Now Playing page: the way to the speakers is on the
    // main screen, in both of its modes, clear of all that's around it.
    void wideScreenHasTheSpeakersButton()
    {
        QFETCH(QSize, size);
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        playFake(core);
        // The settings are the other tests' too.
        const auto reset = qScopeGuard([&] {
            core.remoteControl().setSpeakersAllowed(false);
            core.remoteControl().setEnabled(false);
        });
        core.remoteControl().setSpeakersAllowed(false);
        core.remoteControl().setEnabled(true);
        QTRY_VERIFY(core.remoteControl().port() > 0);
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.addImageProvider(QStringLiteral("emoji"), new Ui::EmojiImageProvider);
        engine.addImageProvider(QStringLiteral("qr"), new Ui::QrImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(size);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));

        auto* page = window->findChild<QQuickItem*>("playlist");
        auto* button = window->findChild<QQuickItem*>("heroSpeakers");
        auto* bar = window->findChild<QQuickItem*>("sourceBar");
        auto* strip = window->findChild<QQuickItem*>("heroRemoteGuests");
        auto* toggle = window->findChild<QObject*>("screenModeToggle");
        auto* sheet = window->findChild<QObject*>("speakerSheet");
        QVERIFY(page && button && bar && strip && toggle && sheet);
        const auto turned = [&] { return page->property("screenProgress").toReal(); };
        // As a test before may have left it.
        if (turned() > 0)
            QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QTRY_COMPARE(turned(), 0.0);

        QVERIFY(!button->isVisible());
        core.remoteControl().setSpeakersAllowed(true);
        QTRY_COMPARE(button->opacity(), 1.0);

        std::vector<std::unique_ptr<QTcpSocket>> guests;
        const auto join = [&](int number, const QString& emoji) {
            auto socket = std::make_unique<QTcpSocket>();
            socket->setProxy(QNetworkProxy::NoProxy);
            socket->connectToHost(QHostAddress::LocalHost, quint16(core.remoteControl().port()));
            QVERIFY(socket->waitForConnected());
            socket->write("GET /api/events?animal=" + QUrl::toPercentEncoding(emoji)
                + "&manual=1 HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer "
                + core.core().settings().webRemoteKey().toLatin1() + "\r\nX-CloudMus-Client: heroGuest_00000"
                + QByteArray::number(number) + "\r\n\r\n");
            guests.push_back(std::move(socket));
        };
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        const auto check = [&](const char* name) {
            QTest::qWait(700);
            if (!shots.isEmpty()) {
                QDir().mkpath(shots);
                window->grabWindow().save(
                    QStringLiteral("%1/speakers-%2-%3.png").arg(shots, QTest::currentDataTag(), name));
            }
            const auto scene = [](QQuickItem* item) { return item->mapRectToScene(item->boundingRect()); };
            QVERIFY(QRectF(QPointF(), QSizeF(size)).contains(scene(button)));
            // The strip's own top is headroom for its bubbles: only across.
            if (strip->isVisible()) {
                const auto its = scene(strip);
                QVERIFY2(its.right() <= scene(button).left() + 1 || its.left() >= scene(button).right() - 1,
                    qPrintable(QStringLiteral("%1: over the guests").arg(QLatin1String(name))));
            }
            for (const char* other : { "sourceBar", "shuffleButton", "repeatButton", "trackMenuButton", "trackTitle",
                     "trackCover" }) {
                auto* item = window->findChild<QQuickItem*>(QLatin1String(other));
                QVERIFY2(item, other);
                QVERIFY2(!item->isVisible() || !scene(item).adjusted(1, 1, -1, -1).intersects(scene(button)),
                    qPrintable(QStringLiteral("%1: over %2").arg(QLatin1String(name), QLatin1String(other))));
            }
        };
        check("list");
        for (int number = 1; number <= 3; ++number)
            join(number, QStringList { QStringLiteral("🦊"), QStringLiteral("🐱"), QStringLiteral("🐼") }[number - 1]);
        QTRY_COMPARE(strip->property("guests").toList().size(), 3);
        check("list-guests");

        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QTRY_COMPARE(turned(), 1.0);
        check("track-guests");
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier,
            button->mapToScene(button->boundingRect().center()).toPoint());
        QTRY_VERIFY(sheet->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(sheet, "close"));
        QTRY_VERIFY(!sheet->property("visible").toBool());

        QVERIFY(QMetaObject::invokeMethod(toggle, "clicked"));
        QTRY_COMPARE(turned(), 0.0);
        core.remoteControl().setSpeakersAllowed(false);
        QTRY_VERIFY(!button->isVisible());
    }

    // What a folder lists: folders first, names as a person counts them,
    // nothing hidden, only the kinds asked for; and why it lists nothing.
    void folderModelListsAFolder()
    {
        QTemporaryDir dir;
        const QString root = dir.path();
        for (const char* name : { "10", "2", "b", ".hidden" })
            QVERIFY(QDir().mkpath(root + QLatin1Char('/') + QLatin1String(name)));
        for (const char* name : { "track10.mp3", "Track2.MP3", "song.FLAC", "notes.txt", ".secret.mp3" })
            touch(root + QLatin1Char('/') + QLatin1String(name));

        Ui::FolderModel model;
        const auto names = [&] {
            QStringList names;
            for (int i = 0; i < model.rowCount(); ++i)
                names.append(model.data(model.index(i), Ui::FolderModel::NameRole).toString());
            return names;
        };
        QCOMPARE(model.state(), Ui::FolderModel::Idle);
        model.setPath(root);
        QCOMPARE(model.state(), Ui::FolderModel::Loading);
        QTRY_COMPARE(model.state(), Ui::FolderModel::Ready);
        QCOMPARE(names(), (QStringList { "2", "10", "b", "notes.txt", "song.FLAC", "Track2.MP3", "track10.mp3" }));
        QVERIFY(model.data(model.index(0), Ui::FolderModel::IsDirRole).toBool());
        QVERIFY(!model.data(model.index(3), Ui::FolderModel::IsDirRole).toBool());
        QCOMPARE(model.data(model.index(0), Ui::FolderModel::PathRole).toString(), root + QStringLiteral("/2"));

        // The kinds, whatever the case they're written in.
        model.setExtensions({ "mp3", "FLAC" });
        QTRY_COMPARE(names(), (QStringList { "2", "10", "b", "song.FLAC", "Track2.MP3", "track10.mp3" }));

        // An answer that's no longer the one asked for isn't shown.
        model.setPath(root + QStringLiteral("/b"));
        model.setPath(root);
        QTRY_COMPARE(model.state(), Ui::FolderModel::Ready);
        QTest::qWait(100);
        QCOMPARE(model.path(), root);
        QCOMPARE(names().size(), 6);

        model.setPath(root + QStringLiteral("/b"));
        QTRY_COMPARE(model.state(), Ui::FolderModel::Empty);
        QCOMPARE(model.rowCount(), 0);
        model.setPath(root + QStringLiteral("/missing"));
        QTRY_COMPARE(model.state(), Ui::FolderModel::Gone);
        // A file isn't a folder.
        model.setPath(root + QStringLiteral("/notes.txt"));
        QTRY_COMPARE(model.state(), Ui::FolderModel::Gone);

        // Not readable: not told from empty by what's listed.
        const QString closed = root + QStringLiteral("/closed");
        QVERIFY(QDir().mkpath(closed));
        QFile::setPermissions(closed, QFileDevice::Permissions());
        const auto reopen = qScopeGuard([&] { QFile::setPermissions(closed, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner); });
        if (!QFileInfo(closed).isReadable()) {
            model.setPath(closed);
            QTRY_COMPARE(model.state(), Ui::FolderModel::Denied);
        }
        model.setPath(QString());
        QCOMPARE(model.state(), Ui::FolderModel::Idle);
        QCOMPARE(model.rowCount(), 0);
    }

    // The picker in a folder mode: the storages, the folders in them, Back and
    // Up, the files seen but not pressed, and the choice.
    void pathPickerChoosesAFolder()
    {
        QTemporaryDir dir;
        const QString usb = dir.filePath("usb");
        const QString device = dir.filePath("device");
        touch(usb + "/Rock/Album/one.mp3");
        touch(usb + "/Rock/Album/cover.jpg");
        touch(usb + "/Rock/two.mp3");
        touch(usb + "/readme.txt");
        touch(usb + "/loose.mp3");
        QVERIFY(QDir().mkpath(device + "/Music"));

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kPickerWindow, QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* picker = root->property("picker").value<QObject*>();
        QObject* platform = root->property("platform").value<QObject*>();
        QVERIFY(window && picker && platform);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        const auto path = [&] { return picker->property("currentPath").toString(); };
        const auto picks = [&] { return root->property("picks").toStringList(); };
        const auto shown = [&](const QString& name) {
            auto* item = inPicker(window, name);
            return item && item->isVisible() && item->opacity() > 0.9 ? item : nullptr;
        };

        // One storage is shown all the same.
        platform->setProperty("storageVolumes", QVariantList { volume("KINGSTON", usb, true) });
        QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, QString()),
            Q_ARG(QVariant, QVariantList())));
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QCOMPARE(path(), QString());
        QTRY_VERIFY(shown("volume_0"));
        // The page under it isn't drawn meanwhile.
        auto* page = window->property("contentItem").value<QQuickItem*>();
        QVERIFY(page);
        QTRY_COMPARE(page->opacity(), 0.0);
        QTRY_COMPARE(pickerPath(window), (QStringList { "Storage" }));
        QVERIFY(!shown("pathPickerChoose"));

        // Two of them, the device's first.
        platform->setProperty("storageVolumes",
            QVariantList { volume("Device storage", device, false), volume("KINGSTON", usb, true) });
        QTRY_VERIFY(shown("volume_1"));
        clickCenter(window, shown("volume_1"));
        QTRY_COMPARE(path(), usb);
        QTRY_COMPARE(pickerPath(window), (QStringList { "Storage", "KINGSTON" }));
        // Folders, and the audio only, the files not pressed.
        QTRY_VERIFY(shown("entry_Rock"));
        QVERIFY(inPicker(window, "entry_loose.mp3"));
        QVERIFY(!inPicker(window, "entry_readme.txt"));
        QVERIFY(!inPicker(window, "entry_loose.mp3")->isEnabled());
        clickCenter(window, inPicker(window, "entry_loose.mp3"));
        QTest::qWait(150);
        QCOMPARE(path(), usb);
        QVERIFY(picks().isEmpty());

        clickCenter(window, shown("entry_Rock"));
        QTRY_COMPARE(path(), usb + "/Rock");
        QTRY_VERIFY(shown("entry_Album"));
        clickCenter(window, shown("entry_Album"));
        QTRY_COMPARE(path(), usb + "/Rock/Album");
        QTRY_COMPARE(pickerPath(window), (QStringList { "Storage", "KINGSTON", "Rock", "Album" }));
        QTRY_VERIFY(inPicker(window, "entry_one.mp3"));
        QVERIFY(!inPicker(window, "entry_cover.jpg"));

        // Back returns from the folders gone into, one at a time, and Up does too.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(path(), usb + "/Rock");
        QTRY_VERIFY(shown("pathPickerUp"));
        clickCenter(window, shown("pathPickerUp"));
        QTRY_COMPARE(path(), usb);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(path(), QString());
        QVERIFY(picker->property("opened").toBool());
        // From the top it closes.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(picker->property("visible").toBool(), false);
        QCOMPARE(page->opacity(), 1.0);
        QVERIFY(picks().isEmpty());

        // Opened at a folder of a storage, and chosen.
        QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, usb + "/Rock"),
            Q_ARG(QVariant, QVariantList())));
        QCOMPARE(path(), usb + "/Rock");
        QTRY_VERIFY(shown("pathPickerChoose"));
        QTRY_VERIFY(shown("pathPickerChoose")->isEnabled());
        // Its bar has grown to its size by then.
        QTest::qWait(450);
        clickCenter(window, shown("pathPickerChoose"));
        QCOMPARE(picks(), QStringList { usb + "/Rock" });
        QTRY_COMPARE(picker->property("visible").toBool(), false);

        // Opened at a folder, Back closes at once: nothing was gone into.
        const auto openAtRock = [&] {
            return QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, usb + "/Rock"),
                Q_ARG(QVariant, QVariantList()));
        };
        QVERIFY(openAtRock());
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(picker->property("visible").toBool(), false);
        // Gone into one from there, Back returns, then closes.
        QVERIFY(openAtRock());
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QTRY_VERIFY(shown("entry_Album"));
        clickCenter(window, shown("entry_Album"));
        QTRY_COMPARE(path(), usb + "/Rock/Album");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(path(), usb + "/Rock");
        QVERIFY(picker->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(picker->property("visible").toBool(), false);
        // Up still leaves the folder it opened at, and Back closes from there.
        QVERIFY(openAtRock());
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QTRY_VERIFY(shown("pathPickerUp"));
        clickCenter(window, shown("pathPickerUp"));
        QTRY_COMPARE(path(), usb);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(picker->property("visible").toBool(), false);
        QCOMPARE(picks(), QStringList { usb + "/Rock" });

        // A folder that's on no storage, or isn't there: from the top.
        QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, dir.path()),
            Q_ARG(QVariant, QVariantList())));
        QCOMPARE(path(), QString());
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_COMPARE(picker->property("visible").toBool(), false);
        QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, usb + "/gone"),
            Q_ARG(QVariant, QVariantList())));
        QCOMPARE(path(), QString());

        // An empty folder says so, and can be chosen.
        QTRY_VERIFY(shown("volume_0"));
        clickCenter(window, shown("volume_0"));
        QTRY_COMPARE(path(), device);
        QTRY_VERIFY(shown("entry_Music"));
        clickCenter(window, shown("entry_Music"));
        QTRY_COMPARE(inPicker(window, "pathPickerNotice")->property("kind").toString(), QStringLiteral("empty"));
        QTRY_VERIFY(shown("pathPickerChoose"));
    }

    // The path's chips: a long one is shown by its end and swiped to its
    // beginning, and a tap on one goes to its folder.
    void pathPickerGoesToAFolderOfThePath()
    {
        QTemporaryDir dir;
        const QString usb = dir.filePath("usb");
        const QString deep = usb + "/Collections/Classical music/Symphonies/Late period/Recordings";
        QVERIFY(QDir().mkpath(deep + "/Live"));

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kPickerWindow, QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* picker = root->property("picker").value<QObject*>();
        QObject* platform = root->property("platform").value<QObject*>();
        QVERIFY(window && picker && platform);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        const auto path = [&] { return picker->property("currentPath").toString(); };

        platform->setProperty("storageVolumes", QVariantList { volume("KINGSTON", usb, true) });
        QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, deep),
            Q_ARG(QVariant, QVariantList())));
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QCOMPARE(pickerPath(window), (QStringList { "Storage", "KINGSTON", "Collections", "Classical music",
                                         "Symphonies", "Late period", "Recordings" }));
        auto* view = inPicker(window, "pathCrumbsView");
        QVERIFY(view);
        const auto x = [&] { return view->property("contentX").toReal(); };
        const auto end = [&] {
            return std::max(0.0, view->property("contentWidth").toReal() - view->width());
        };
        QTRY_VERIFY(end() > 100);
        QTRY_COMPARE(x(), end());

        // Deeper, by a tap in the list: the end again.
        QTRY_VERIFY(inPicker(window, "entry_Live"));
        clickCenter(window, inPicker(window, "entry_Live"));
        QTRY_COMPARE(path(), deep + "/Live");
        QTRY_COMPARE(pickerPath(window).size(), 8);
        QTest::qWait(500);
        QCOMPARE(x(), end());

        // Two up at once.
        clickCenter(window, inPicker(window, "crumb_5"));
        QTRY_COMPARE(path(), usb + "/Collections/Classical music/Symphonies/Late period");
        QTRY_COMPARE(pickerPath(window).size(), 6);
        QTest::qWait(500);
        QCOMPARE(x(), end());

        // Swiped to the beginning, which stays there, for the first folder.
        const QPoint from = view->mapToScene(QPointF(40, view->height() / 2)).toPoint();
        const std::unique_ptr<QPointingDevice> finger(QTest::createTouchDevice());
        for (int swipe = 0; swipe < 6 && x() > 0; ++swipe) {
            QTest::touchEvent(window, finger.get()).press(0, from, window);
            for (int step = 1; step <= 10; ++step) {
                QTest::qWait(10);
                QTest::touchEvent(window, finger.get()).move(0, from + QPoint(step * 25, 0), window);
            }
            QTest::touchEvent(window, finger.get()).release(0, from + QPoint(250, 0), window);
            QTRY_COMPARE(view->property("moving").toBool(), false);
        }
        QCOMPARE(x(), 0.0);
        QCOMPARE(path(), usb + "/Collections/Classical music/Symphonies/Late period");
        clickCenter(window, inPicker(window, "crumb_2"));
        QTRY_COMPARE(path(), usb + "/Collections");
        QTRY_COMPARE(pickerPath(window), (QStringList { "Storage", "KINGSTON", "Collections" }));
        QTRY_COMPARE(x(), 0.0);

        // Where it is already isn't a button; the first one is the storages.
        QVERIFY(!inPicker(window, "crumb_2")->isEnabled());
        clickCenter(window, inPicker(window, "crumb_0"));
        QTRY_COMPARE(path(), QString());
        QTRY_COMPARE(pickerPath(window), QStringList { "Storage" });
        QVERIFY(picker->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(picker->property("visible").toBool(), false);
    }

    // Another folder is seen from its beginning, however far down the one before
    // it was scrolled; the same one, read again, from where it was.
    void pathPickerShowsAFolderFromItsBeginning()
    {
        QTemporaryDir dir;
        const QString usb = dir.filePath("usb");
        for (int i = 10; i < 50; ++i)
            QVERIFY(QDir().mkpath(usb + QStringLiteral("/%1").arg(i)));
        for (int i = 50; i < 80; ++i)
            QVERIFY(QDir().mkpath(usb + QStringLiteral("/49/%1").arg(i)));

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kPickerWindow, QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* picker = root->property("picker").value<QObject*>();
        QObject* platform = root->property("platform").value<QObject*>();
        QVERIFY(window && picker && platform);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const QVariantList volumes { volume("KINGSTON", usb, true) };
        platform->setProperty("storageVolumes", volumes);
        QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, usb),
            Q_ARG(QVariant, QVariantList())));
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QQuickItem* list = nullptr;
        QTRY_VERIFY((list = inPicker(window, "pathPickerList")));
        QTRY_COMPARE(list->property("count").toInt(), 40);
        const qreal top = list->property("contentY").toReal();
        const auto y = [&] { return list->property("contentY").toReal(); };

        QVERIFY(QMetaObject::invokeMethod(list, "positionViewAtEnd"));
        QTRY_VERIFY(inPicker(window, "entry_49"));
        const qreal end = y();
        QVERIFY(end > top + 100);
        // Its storages told of again, which reads it again: still there.
        QVERIFY(QMetaObject::invokeMethod(picker, "volumesChanged"));
        QTest::qWait(200);
        QCOMPARE(y(), end);

        QVERIFY(QMetaObject::invokeMethod(picker, "goInto", Q_ARG(QVariant, usb + "/49")));
        QTRY_VERIFY(inPicker(window, "entry_50"));
        QCOMPARE(y(), top);
        QVERIFY(QMetaObject::invokeMethod(picker, "up"));
        QTRY_VERIFY(inPicker(window, "entry_10"));
        QCOMPARE(y(), top);
    }

    // A file is picked with a tap, among the kinds asked for; it starts in the
    // folder of the field's value.
    void pathPickerChoosesAFile()
    {
        QTemporaryDir dir;
        const QString usb = dir.filePath("usb");
        touch(usb + "/Music/b.mp3");
        touch(usb + "/Music/a.FLAC");
        touch(usb + "/Music/c.txt");
        touch(usb + "/Music/d.m3u");
        QVERIFY(QDir().mkpath(usb + "/Music/Sub"));

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kPickerWindow, QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* picker = root->property("picker").value<QObject*>();
        QObject* platform = root->property("platform").value<QObject*>();
        QVERIFY(window && picker && platform);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        platform->setProperty("storageVolumes", QVariantList { volume("KINGSTON", usb, true) });

        // The value is a file: the folder it's in is where it starts.
        const QVariantList kinds { "mp3", "flac" };
        QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "file"), Q_ARG(QVariant, usb + "/Music/b.mp3"),
            Q_ARG(QVariant, kinds)));
        QCOMPARE(picker->property("currentPath").toString(), usb + "/Music");
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QTRY_VERIFY(inPicker(window, "entry_b.mp3"));
        QVERIFY(inPicker(window, "entry_a.FLAC"));
        QVERIFY(inPicker(window, "entry_Sub"));
        QVERIFY(!inPicker(window, "entry_c.txt"));
        QVERIFY(!inPicker(window, "entry_d.m3u"));
        // No button for the folder: a file is what's chosen.
        QVERIFY(!inPicker(window, "pathPickerChoose")->isVisible());
        QVERIFY(inPicker(window, "entry_b.mp3")->isEnabled());
        QTRY_VERIFY(inPicker(window, "entry_b.mp3")->opacity() > 0.9);
        clickCenter(window, inPicker(window, "entry_b.mp3"));
        QTRY_COMPARE(root->property("picks").toStringList(), QStringList { usb + "/Music/b.mp3" });
        QTRY_COMPARE(picker->property("visible").toBool(), false);
    }

    // A storage taken out under the picker sends it to the top, with why; one
    // that needs the permission says so, asks for it, and shows its folders
    // once it's given.
    void pathPickerFollowsTheStorages()
    {
        QTemporaryDir dir;
        const QString usb = dir.filePath("usb");
        touch(usb + "/Rock/one.mp3");

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kPickerWindow, QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* picker = root->property("picker").value<QObject*>();
        QObject* platform = root->property("platform").value<QObject*>();
        QVERIFY(window && picker && platform);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        const auto kind = [&] { return inPicker(window, "pathPickerNotice")->property("kind").toString(); };

        // Not readable yet.
        platform->setProperty("storageVolumes", QVariantList { volume("KINGSTON", usb, true, false) });
        QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, QString()),
            Q_ARG(QVariant, QVariantList())));
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QTRY_VERIFY(inPicker(window, "volume_0")->opacity() > 0.9);
        clickCenter(window, inPicker(window, "volume_0"));
        QTRY_COMPARE(kind(), QStringLiteral("denied"));
        QVERIFY(!inPicker(window, "pathPickerChoose")->isVisible());
        auto* allow = inPicker(window, "pathPickerAllow");
        QVERIFY(allow);
        QTRY_VERIFY(allow->isVisible() && allow->window() != nullptr && inPicker(window, "pathPickerNotice")->opacity() > 0.9);
        clickCenter(window, allow);
        QCOMPARE(platform->property("permissionRequests").toInt(), 1);
        // Given: what's inside shows up by itself.
        platform->setProperty("storageVolumes", QVariantList { volume("KINGSTON", usb, true, true) });
        QTRY_COMPARE(kind(), QString());
        QTRY_VERIFY(inPicker(window, "entry_Rock"));
        if (const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/picker-folder-portrait.png"));

        // Taken out while in a folder of it.
        QVERIFY(QDir(usb).removeRecursively());
        platform->setProperty("storageVolumes", QVariantList());
        QTRY_COMPARE(picker->property("currentPath").toString(), QString());
        QCOMPARE(picker->property("removedNotice").toString(), QStringLiteral("“KINGSTON” was removed."));
        QTRY_VERIFY(inPicker(window, "pathPickerRemoved")->isVisible());
        QVERIFY(picker->property("opened").toBool());
        if (const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS"); !shots.isEmpty()) {
            QTest::qWait(500);
            window->grabWindow().save(shots + QStringLiteral("/picker-removed-portrait.png"));
        }
    }

    // A path setting opens it for any source: a folder, or a file of the
    // kinds the source names, and says what was picked.
    void settingFieldPicksAPath()
    {
        QTemporaryDir dir;
        const QString usb = dir.filePath("usb");
        touch(usb + "/Music/a.mp3");
        touch(usb + "/Music/b.cue");

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls.Basic
            import Cloudmus.Mobile
            ApplicationWindow {
                id: win
                width: 420; height: 860; visible: true
                property alias platform: stub
                property alias field: field
                property string kind: "directory"
                property var changes: []
                QtObject {
                    id: stub
                    property var storageVolumes: []
                    property int permissionRequests: 0
                    function requestMusicPermission() { permissionRequests++ }
                }
                SettingField {
                    id: field
                    width: parent.width
                    platform: stub
                    key: "musicDir"; groupTitle: ""; groupDescription: ""; isFirst: true; isLast: true
                    label: "Music"; description: ""; type: "path"; value: ""; isSet: false
                    minimum: 0; maximum: 0; options: []; placeholder: ""; error: ""
                    pathKind: win.kind
                    fileExtensions: win.kind === "file" ? ["cue"] : []
                    onChanged: (key, value) => win.changes = win.changes.concat([[key, value]])
                }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* platform = root->property("platform").value<QObject*>();
        QVERIFY(window && platform);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        platform->setProperty("storageVolumes", QVariantList { volume("KINGSTON", usb, true) });

        // No name of a source anywhere: the button is there for a path.
        auto* pick = inPicker(window, "pick_musicDir");
        QVERIFY(pick && pick->isVisible());
        clickCenter(window, pick);
        QTRY_VERIFY(inPicker(window, "volume_0"));
        QTRY_VERIFY(inPicker(window, "volume_0")->opacity() > 0.9);
        clickCenter(window, inPicker(window, "volume_0"));
        QTRY_VERIFY(inPicker(window, "entry_Music"));
        // The two lists have crossed.
        QTest::qWait(450);
        clickCenter(window, inPicker(window, "entry_Music"));
        // Into the folder: its audio, shown and not pressable, and the button for it.
        QTRY_VERIFY(inPicker(window, "entry_a.mp3"));
        QVERIFY(!inPicker(window, "entry_b.cue"));
        QTRY_VERIFY(inPicker(window, "pathPickerChoose")->isEnabled());
        // Its bar has grown to its size by then.
        QTest::qWait(450);
        clickCenter(window, inPicker(window, "pathPickerChoose"));
        QTRY_COMPARE(root->property("changes").toList().size(), 1);
        QCOMPARE(root->property("changes").toList().first().toList(), (QVariantList { "musicDir", usb + "/Music" }));
        QCOMPARE(platform->property("permissionRequests").toInt(), 1);

        // A file: those of the source's kinds, the folder of the value first.
        root->setProperty("kind", "file");
        QTRY_COMPARE(root->property("field").value<QObject*>()->property("pathKind").toString(), QStringLiteral("file"));
        QTest::qWait(300);
        clickCenter(window, inPicker(window, "pick_musicDir"));
        QTRY_VERIFY(inPicker(window, "entry_b.cue"));
        QVERIFY(!inPicker(window, "entry_a.mp3"));
        QTRY_VERIFY(inPicker(window, "entry_b.cue")->opacity() > 0.9);
        clickCenter(window, inPicker(window, "entry_b.cue"));
        QTRY_COMPARE(root->property("changes").toList().size(), 2);
        QCOMPARE(root->property("changes").toList().last().toList(), (QVariantList { "musicDir", usb + "/Music/b.cue" }));
    }

    // A swipe across a dialog is the dialog's: the queue under it keeps its tracks.
    void aSwipeOverADialogLeavesTheQueue()
    {
        QueueScreen screen;
        screen.open(3);
        if (QTest::currentTestFailed())
            return;
        const auto before = screen.ids();
        const QPoint from = screen.row(2)->mapToScene(QPointF(60, screen.row(2)->height() / 2)).toPoint();
        auto* main = screen.window->findChild<QQuickItem*>("playlist");
        QVERIFY(main);
        QVERIFY(QMetaObject::invokeMethod(main, "openFile"));
        auto* picker = screen.window->findChild<QObject*>("openFilePicker");
        QVERIFY(picker);
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        screen.drag(from, from + QPoint(280, 0));
        QTest::qWait(600);
        QCOMPARE(screen.ids(), before);
        // And with the dialog gone it's the queue's again.
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_COMPARE(picker->property("visible").toBool(), false);
        screen.drag(from, from + QPoint(280, 0));
        QTRY_COMPARE(screen.ids().size(), before.size() - 1);
    }

    // "Open file" is only where there's a system to hand the file to, picks
    // among the audio, and remembers the folder.
    void openFilePicksAudio()
    {
        {
            // The last folder of an earlier run isn't this one's.
            QSettings settings;
            settings.remove(QStringLiteral("ui/openFileFolder"));
        }
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* main = window->findChild<QQuickItem*>("playlist");
        QVERIFY(main);
        // Not on this system, which isn't Android's.
        QCOMPARE(main->property("canOpenFile").toBool(), false);

        // The audio of the folder it's in: the device's storage here is the home.
        const QString music = QDir::homePath() + "/cloudmus-open-file-test";
        QVERIFY(QDir().mkpath(music));
        const auto cleanup = qScopeGuard([&] { QDir(music).removeRecursively(); });
        touch(music + "/one.mp3");
        touch(music + "/notes.txt");
        QVERIFY(QMetaObject::invokeMethod(main, "openFile"));
        auto* picker = window->findChild<QObject*>("openFilePicker");
        QVERIFY(picker);
        QTRY_COMPARE(picker->property("opened").toBool(), true);
        QCOMPARE(picker->property("kind").toString(), QStringLiteral("file"));
        QTRY_VERIFY(inPicker(window, "volume_0"));
        QTRY_VERIFY(inPicker(window, "volume_0")->opacity() > 0.9);
        QVERIFY(QMetaObject::invokeMethod(picker, "goTo", Q_ARG(QVariant, music)));
        QTRY_VERIFY(inPicker(window, "entry_one.mp3"));
        QVERIFY(!inPicker(window, "entry_notes.txt"));
        // The row may be there before the list has begun to fade in.
        QTRY_VERIFY(inPicker(window, "entry_one.mp3")->isVisible());
        clickCenter(window, inPicker(window, "entry_one.mp3"));
        QTRY_COMPARE(picker->property("visible").toBool(), false);
        // Where it was: the next time starts there.
        QVERIFY(QMetaObject::invokeMethod(main, "openFile"));
        QCOMPARE(picker->property("currentPath").toString(), music);
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
    }

    // A drive that can't be read is told of once, with the way out where
    // there is one, and the dialog goes when the reason does.
    void blockedDriveDialog()
    {
        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        FakeHostMedia media;
        core.core().sourceManager().setHostMedia(&media);
        const auto unplug = qScopeGuard([&] { core.core().sourceManager().setHostMedia(nullptr); });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(startScreenGone(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* dialog = window->findChild<QObject*>("blockedVolumeDialog");
        QVERIFY(dialog);
        QCOMPARE(dialog->property("opened").toBool(), false);
        // The dialog's own buttons: other dialogs have theirs.
        const auto inDialog = [&](const QString& name) {
            return findItem(dialog->property("contentItem").value<QQuickItem*>(), name);
        };
        const auto action = [&] { return inDialog(QStringLiteral("confirmAction")); };
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");

        media.setBlocked(Rpc::BlockedVolume { QStringLiteral("KINGSTON"), Rpc::BlockedVolume::Reason::Permission });
        QTRY_COMPARE(dialog->property("opened").toBool(), true);
        QCOMPARE(dialog->property("heading").toString(), QStringLiteral("Drive found: KINGSTON"));
        QVERIFY(dialog->property("text").toString().contains(QStringLiteral("Storage")));
        QVERIFY(dialog->property("actionText").toString() == QStringLiteral("Allow access"));
        QTRY_VERIFY(action() && action()->isVisible());
        QTest::qWait(400);
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/blocked-permission-portrait.png"));
        // The reason goes (the permission is given): so does the dialog.
        media.setBlocked(std::nullopt);
        QTRY_COMPARE(dialog->property("visible").toBool(), false);

        // The system's own refusal: nothing to press but OK.
        media.setBlocked(Rpc::BlockedVolume { QStringLiteral("KINGSTON"), Rpc::BlockedVolume::Reason::System });
        QTRY_COMPARE(dialog->property("opened").toBool(), true);
        QCOMPARE(dialog->property("actionText").toString(), QString());
        QVERIFY(!action() || !action()->isVisible());
        QTest::qWait(400);
        if (!shots.isEmpty())
            window->grabWindow().save(shots + QStringLiteral("/blocked-system-portrait.png"));
        auto* ok = inDialog(QStringLiteral("confirmCancel"));
        QVERIFY(ok);
        clickCenter(window, ok);
        QTRY_COMPARE(dialog->property("visible").toBool(), false);

        // Plugged in again: said again.
        media.setBlocked(Rpc::BlockedVolume { QStringLiteral("SD"), Rpc::BlockedVolume::Reason::Permission });
        QTRY_COMPARE(dialog->property("opened").toBool(), true);
        QCOMPARE(dialog->property("heading").toString(), QStringLiteral("Drive found: SD"));
        clickCenter(window, action());
        QTRY_COMPARE(dialog->property("visible").toBool(), false);
        media.setBlocked(std::nullopt);
    }

    // The picker on a head unit's screen, a phone and one on its side, for a
    // look: CLOUDMUS_MOBILE_SHOTS.
    void pathPickerShots()
    {
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (shots.isEmpty())
            QSKIP("only to take pictures");
        QTemporaryDir dir;
        const QString usb = dir.filePath("usb");
        const QString device = dir.filePath("device");
        for (const char* name : { "Rock", "Jazz and blues from the long evenings of the nineteen sixties", "Classical",
                 "Podcasts", "Audiobooks", "Soundtracks", "Road trip", "2020", "10 best" })
            QVERIFY(QDir().mkpath(usb + "/" + QLatin1String(name) + "/Greatest hits of all time"));
        for (const char* name : { "01 Intro.mp3", "02 Overture.mp3", "Cover.jpg", "10 Finale.flac", "notes.txt" })
            touch(usb + "/" + QLatin1String(name));
        QVERIFY(QDir().mkpath(device + "/Music"));

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(kPickerWindow, QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* picker = root->property("picker").value<QObject*>();
        QObject* platform = root->property("platform").value<QObject*>();
        QVERIFY(window && picker && platform);
        auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
        QVERIFY(theme);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(QDir().mkpath(dir.filePath("card")));
        platform->setProperty("storageVolumes", QVariantList { volume("Device storage", device, false),
            volume("KINGSTON DataTraveler", usb, true), volume("Card", dir.filePath("card"), true, false) });

        struct Size { const char* name; int width; int height; bool light; };
        for (const Size& size : { Size { "portrait", 420, 860, false }, Size { "landscape", 860, 420, true },
                 Size { "headunit", 1920, 1080, false } }) {
            QVERIFY(theme->setProperty("dark", !size.light));
            window->resize(size.width, size.height);
            QVERIFY(theme->setProperty("scale",
                QVariant(std::max(1.0, std::min(2.0, std::min(size.width, size.height) / 500.0)))));
            QTest::qWait(100);
            const QString prefix = shots + QStringLiteral("/picker-") + QLatin1String(size.name);
            QVERIFY(QMetaObject::invokeMethod(picker, "show", Q_ARG(QVariant, "directory"), Q_ARG(QVariant, QString()),
                Q_ARG(QVariant, QVariantList())));
            QTest::qWait(700);
            window->grabWindow().save(prefix + QStringLiteral("-top.png"));
            QVERIFY(QMetaObject::invokeMethod(picker, "goTo", Q_ARG(QVariant, usb)));
            QTest::qWait(700);
            window->grabWindow().save(prefix + QStringLiteral("-folder.png"));
            QVERIFY(QMetaObject::invokeMethod(picker, "goTo", Q_ARG(QVariant, usb + "/Rock/Greatest hits of all time")));
            QTest::qWait(700);
            window->grabWindow().save(prefix + QStringLiteral("-deep.png"));
            QVERIFY(QMetaObject::invokeMethod(picker, "goToCrumb", Q_ARG(QVariant, 2)));
            QTest::qWait(150);
            window->grabWindow().save(prefix + QStringLiteral("-going-up.png"));
            QVERIFY(QMetaObject::invokeMethod(picker, "goTo", Q_ARG(QVariant, dir.filePath("card"))));
            QTest::qWait(700);
            window->grabWindow().save(prefix + QStringLiteral("-denied.png"));
            QVERIFY(QMetaObject::invokeMethod(picker, "close"));
            QTRY_COMPARE(picker->property("visible").toBool(), false);
        }
        QVERIFY(theme->setProperty("dark", true));
        QVERIFY(theme->setProperty("scale", 1.0));
    }

    void highlightsScreenOverRemoteObjectsAndReconnect()
    {
        const auto forget = [] {
            Config::Settings s;
            s.setHighlightsSeenVersion(QString());
            s.setLanguage(QString());
            QSettings().remove(QStringLiteral("ui/language"));
            qputenv("CLOUDMUS_UPDATE_FROM", kVersion);
            qunsetenv("CLOUDMUS_UPDATE_FEED");
            qunsetenv("CLOUDMUS_HIGHLIGHTS_FEED");
        };
        forget();
        const auto guard = qScopeGuard(forget);

        Tests::FakeUpstream upstream;
        const QString h8 = QString::fromLatin1(
            QCryptographicHash::hash(Tests::kLottieSample, QCryptographicHash::Sha256).toHex().left(8));
        const QString artRel = QStringLiteral("0.9.2/mobile-hl-%1.json").arg(h8);
        upstream.bodies.insert(QStringLiteral("/") + artRel, Tests::kLottieSample);
        upstream.bodies.insert(QStringLiteral("/index.json"),
            QJsonDocument(QJsonObject { { QStringLiteral("releases"),
                              QJsonArray { QJsonObject {
                                  { QStringLiteral("version"), QStringLiteral("0.9.2") },
                                  { QStringLiteral("slides"),
                                      QJsonArray { QJsonObject {
                                          { QStringLiteral("id"), QStringLiteral("m1") },
                                          { QStringLiteral("seed"), QStringLiteral("CloudMus · M") },
                                          { QStringLiteral("art"), artRel },
                                          { QStringLiteral("texts"),
                                              QJsonObject {
                                                  { QStringLiteral("en"),
                                                      QJsonObject {
                                                          { QStringLiteral("title"), QStringLiteral("Mobile EN") },
                                                          { QStringLiteral("text"), QStringLiteral("Desktop text") },
                                                          { QStringLiteral("textPhone"), QStringLiteral("Phone text") },
                                                      } },
                                                  { QStringLiteral("ru"),
                                                      QJsonObject {
                                                          { QStringLiteral("title"), QStringLiteral("Мобильный RU") },
                                                          { QStringLiteral("text"), QStringLiteral("Текст RU") },
                                                      } },
                                              } },
                                      } } },
                              } } } })
                .toJson());
        const QString apkName = QStringLiteral("CloudMus-0.9.2%1").arg(Update::platformAssetSuffix());
        upstream.bodies.insert(QStringLiteral("/releases.json"),
            QJsonDocument(QJsonArray { QJsonObject {
                              { QStringLiteral("tag_name"), QStringLiteral("0.9.2") },
                              { QStringLiteral("body"), QStringLiteral("- mobile notes") },
                              { QStringLiteral("html_url"), QStringLiteral("https://example.org/releases/0.9.2") },
                              { QStringLiteral("published_at"), QStringLiteral("2026-09-10T12:00:00Z") },
                              { QStringLiteral("draft"), false },
                              { QStringLiteral("prerelease"), false },
                              { QStringLiteral("assets"),
                                  QJsonArray { QJsonObject {
                                      { QStringLiteral("name"), apkName },
                                      { QStringLiteral("browser_download_url"), upstream.url(QStringLiteral("/pkg")) },
                                      { QStringLiteral("size"), 1024 },
                                  } } },
                          } })
                .toJson());

        qputenv("CLOUDMUS_UPDATE_FROM", "0.9.2");
        qputenv("CLOUDMUS_UPDATE_FEED", upstream.url(QStringLiteral("/releases.json")).toUtf8());
        qputenv("CLOUDMUS_HIGHLIGHTS_FEED", upstream.url(QStringLiteral("/index.json")).toUtf8());

        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        auto host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
        Ui::Backend backend(dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 5000);

        QQmlEngine engine;
        Ui::Localizer localizer(backend, engine);
        localizer.setSetting(QStringLiteral("en"));
        QTRY_COMPARE(core.core().translator().language(), QStringLiteral("en"));

        QObject* hl = backend.highlightsScreen();
        QVERIFY(hl != nullptr);
        QCOMPARE(hl->property("open").toBool(), false);

        QMetaObject::invokeMethod(hl, "show");
        QTRY_VERIFY_WITH_TIMEOUT(hl->property("open").toBool() && !hl->property("loading").toBool(), 5000);
        QCOMPARE(hl->property("version").toString(), QStringLiteral("0.9.2"));
        QVERIFY(hl->property("notes").toString().contains(QStringLiteral("- mobile notes")));
        const QVariantList enSlides = hl->property("slides").toList();
        QCOMPARE(enSlides.size(), 1);
        QCOMPARE(enSlides.first().toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Mobile EN"));
        QCOMPARE(enSlides.first().toMap().value(QStringLiteral("text")).toString(), QStringLiteral("Phone text"));

        // UI language change propagates to MobileCore and retranslates slides on the replica.
        localizer.setSetting(QStringLiteral("ru"));
        QTRY_COMPARE(hl->property("slides").toList().first().toMap().value(QStringLiteral("title")).toString(),
            QStringLiteral("Мобильный RU"));

        QMetaObject::invokeMethod(hl, "slidesSeen");
        QTRY_COMPARE(core.core().settings().highlightsSeenVersion(), QStringLiteral("0.9.2"));
        QMetaObject::invokeMethod(hl, "close");
        QTRY_COMPARE(hl->property("open").toBool(), false);

        // Reconnect: host goes down and comes back; highlightsScreen stays wired.
        host.reset();
        QTRY_VERIFY(!backend.ready());
        host = std::make_unique<Remote::Host>(core, dir.filePath("core.sock"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.ready(), 10000);
        QCOMPARE(backend.highlightsScreen(), hl);
        QCOMPARE(hl->property("open").toBool(), false);
    }

    // The sample animation's square at the start of its loop is at the left
    // of the picture, half way round at the right, and a file that isn't an
    // animation draws nothing.
    void lottieArtDrawsAndMoves()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("art.json");
        {
            QFile art(file);
            QVERIFY(art.open(QIODevice::WriteOnly));
            art.write(Tests::kLottieSample);
        }
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 200; height: 100; visible: true; color: "white"
                property alias art: art
                property alias missing: missing
                LottieArt { id: art; width: 100; height: 100 }
                LottieArt { id: missing; x: 100; width: 100; height: 100; time: 300; source: "/no/such/file.json" }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* art = root->property("art").value<QObject*>();
        QObject* missing = root->property("missing").value<QObject*>();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const QRect left(0, 0, 50, 100);
        const QRect right(50, 0, 50, 100);

        // Nothing to draw, until it has a file.
        QCOMPARE(art->property("loaded").toBool(), false);
        QCOMPARE(missing->property("loaded").toBool(), false);
        QVERIFY(art->setProperty("source", file));
        QCOMPARE(art->property("loaded").toBool(), true);
        QTRY_VERIFY(orangePixels(window->grabWindow(), left) > 100);
        QCOMPARE(orangePixels(window->grabWindow(), right), 0);
        // Half way round (the sample's loop is a second long).
        QVERIFY(art->setProperty("time", 500));
        QTRY_VERIFY(orangePixels(window->grabWindow(), right) > 100);
        QCOMPARE(orangePixels(window->grabWindow(), left), 0);
        // And round again.
        QVERIFY(art->setProperty("time", 2000));
        QTRY_VERIFY(orangePixels(window->grabWindow(), left) > 100);
        QCOMPARE(orangePixels(window->grabWindow(), right), 0);
        // Only its own item: the file that isn't one left the other half bare.
        QCOMPARE(orangePixels(window->grabWindow(), QRect(100, 0, 100, 100)), 0);
        // A smaller item draws it smaller, not cut.
        QVERIFY(art->setProperty("width", 50));
        QVERIFY(art->setProperty("height", 50));
        QTRY_VERIFY(orangePixels(window->grabWindow(), QRect(0, 0, 50, 50)) > 25);
        QCOMPARE(orangePixels(window->grabWindow(), QRect(0, 50, 100, 50)), 0);
    }

    // A slide's picture moves, by the ambient clock, only while it's told to,
    // and starts from its first frame each time.
    void slideArtMovesOnlyWhileRunning()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("art.json");
        {
            QFile art(file);
            QVERIFY(art.open(QIODevice::WriteOnly));
            art.write(Tests::kLottieSample);
        }
        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Cloudmus.Mobile
            Window {
                width: 100; height: 100; visible: true; color: "white"
                property alias art: art
                SlideArt { id: art; side: 100 }
            }
        )", QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* art = root->property("art").value<QObject*>();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(art->setProperty("source", file));

        QTest::qWait(300);
        QCOMPARE(art->property("time").toReal(), 0.0);
        QVERIFY(art->setProperty("running", true));
        QTRY_VERIFY(art->property("time").toReal() > 100);
        QVERIFY(art->setProperty("running", false));
        QTest::qWait(100);
        const qreal stopped = art->property("time").toReal();
        QTest::qWait(300);
        QCOMPARE(art->property("time").toReal(), stopped);
        // Again from the start.
        QVERIFY(art->setProperty("running", true));
        QTRY_VERIFY(art->property("time").toReal() < stopped);
    }

    void releaseTextsAreWhole_data()
    {
        QTest::addColumn<QString>("page");
        QTest::addColumn<int>("language");
        QTest::addColumn<QSize>("size");
        for (const QString& page : { QStringLiteral("UpdatePage"), QStringLiteral("WhatsNewPage") }) {
            for (size_t i = 0; i < std::size(kLongestTexts); ++i) {
                for (const QSize size : { QSize(320, 568), QSize(568, 320) })
                    QTest::newRow(qPrintable(QStringLiteral("%1 %2 %3x%4").arg(page, QLatin1String(kLongestTexts[i].language))
                                                 .arg(size.width()).arg(size.height())))
                        << page << int(i) << size;
            }
        }
    }

    // On a small phone, either way up: the words of a slide in any language
    // are whole, within the window and over the dots, the picture taking only
    // what's left.
    void releaseTextsAreWhole()
    {
        QFETCH(QString, page);
        QFETCH(int, language);
        QFETCH(QSize, size);
        QTemporaryDir dir;
        const QString file = dir.filePath("art.json");
        {
            QFile art(file);
            QVERIFY(art.open(QIODevice::WriteOnly));
            art.write(Tests::kLottieSample);
        }
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        QQmlComponent component(&engine);
        component.setData(QString(QLatin1String(kReleaseWindow)).replace(QLatin1String("PAGE"), page).toUtf8(), QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->resize(size);

        const LongestTexts& texts = kLongestTexts[language];
        QObject* screen = root->property(page == QLatin1String("UpdatePage") ? "update" : "highlights").value<QObject*>();
        QVERIFY(screen->setProperty("slides",
            releaseSlides(file, 1, QString::fromUtf8(texts.title), QString::fromUtf8(texts.text))));
        QQuickItem* words = nullptr;
        QTRY_VERIFY((words = findItem(window->contentItem(), QStringLiteral("releaseWords"))) != nullptr);
        auto* title = findItem(window->contentItem(), QStringLiteral("releaseTitle"));
        auto* text = findItem(window->contentItem(), QStringLiteral("releaseText"));
        auto* dots = findItem(window->contentItem(), QStringLiteral("releaseDots"));
        auto* art = findItem(window->contentItem(), QStringLiteral("releaseArt_0"));
        QVERIFY(title && text && dots && art);
        QTest::qWait(300);
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (!shots.isEmpty()) {
            QDir().mkpath(shots);
            QTest::qWait(900);
            window->grabWindow().save(QStringLiteral("%1/%2.png").arg(shots, QString(QTest::currentDataTag()).replace(QLatin1Char(' '), QLatin1Char('-'))));
        }
        const auto sceneRect = [](QQuickItem* item) { return item->mapRectToScene(item->boundingRect()); };
        // Nothing scrolls: it all fits where it is.
        QVERIFY(!words->property("interactive").toBool());
        const QRectF dotsRect = sceneRect(dots);
        for (QQuickItem* item : { title, text }) {
            const QRectF rect = sceneRect(item);
            const QByteArray what = qPrintable(QStringLiteral("%1 in %2").arg(item->objectName(), QTest::currentDataTag()));
            QVERIFY2(rect.left() >= 0 && rect.right() <= window->width() + 0.5, what);
            QVERIFY2(rect.top() >= 0 && rect.bottom() <= dotsRect.top() + 0.5, what);
        }
        // The picture, if it has room at all, clear of the words.
        if (art->property("active").toBool())
            QVERIFY(!sceneRect(art).intersects(sceneRect(words)));
        if (page == QLatin1String("UpdatePage")) {
            for (const char* name : { "updateInstall", "updateSkip" }) {
                auto* button = findItem(window->contentItem(), QString::fromLatin1(name));
                QVERIFY(button && button->isVisible());
                const QRectF rect = sceneRect(button);
                QVERIFY2(rect.left() >= 0 && rect.right() <= window->width() && rect.bottom() <= window->height(), name);
            }
        }
    }

    // The Update page with slides: they go first and the notes are their last
    // page; reaching the last page tells the core they were seen, once; Install
    // and Skip are in sight on every page.
    void updatePageGoesThroughSlidesAndNotes()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("art.json");
        {
            QFile art(file);
            QVERIFY(art.open(QIODevice::WriteOnly));
            art.write(Tests::kLottieSample);
        }
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        QQmlComponent component(&engine);
        component.setData(QString(QLatin1String(kReleaseWindow)).replace(QLatin1String("PAGE"), QStringLiteral("UpdatePage")).toUtf8(), QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* update = root->property("update").value<QObject*>();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->resize(360, 640);
        const auto find = [&](const char* name) { return findItem(window->contentItem(), QString::fromLatin1(name)); };
        const auto settled = [&](QQuickItem* deck, int index) {
            QTRY_COMPARE(deck->property("current").toInt(), index);
            auto* settling = deck->findChild<QObject*>(QStringLiteral("releaseSettling"));
            QVERIFY(settling);
            QTRY_VERIFY(!settling->property("running").toBool());
        };
        const auto actionsInSight = [&] {
            for (const char* name : { "updateInstall", "updateSkip" }) {
                QQuickItem* button = find(name);
                QVERIFY2(button && button->isVisible() && button->isEnabled(), name);
                const QRectF rect = button->mapRectToScene(button->boundingRect());
                QVERIFY2(rect.left() >= 0 && rect.right() <= window->width() && rect.bottom() <= window->height(), name);
            }
        };

        // Three slides and the notes: four pages.
        QVERIFY(update->setProperty("notes", QStringLiteral("## 0.9.0\n- First\n- Second")));
        QVERIFY(update->setProperty("slides", releaseSlides(file, 3)));
        QQuickItem* deck = nullptr;
        QTRY_VERIFY((deck = find("updateDeck")) != nullptr);
        QCOMPARE(deck->property("count").toInt(), 4);
        QCOMPARE(find("updateHeading")->isVisible(), false);
        QCOMPARE(find("updateNotes")->isVisible(), false);
        actionsInSight();
        QCOMPARE(update->property("seen").toInt(), 0);
        QCOMPARE(find("releaseStepBack")->isVisible(), false);
        // Next goes on; Back is there from the second page.
        QVERIFY(QMetaObject::invokeMethod(find("releaseStepNext"), "clicked"));
        settled(deck, 1);
        QCOMPARE(find("releaseStepBack")->isVisible(), true);
        actionsInSight();
        QVERIFY(QMetaObject::invokeMethod(find("releaseStepBack"), "clicked"));
        settled(deck, 0);
        QVERIFY(QMetaObject::invokeMethod(find("releaseStepNext"), "clicked"));
        settled(deck, 1);
        QVERIFY(QMetaObject::invokeMethod(find("releaseStepNext"), "clicked"));
        settled(deck, 2);
        actionsInSight();
        QCOMPARE(update->property("seen").toInt(), 0);
        // The notes, last.
        QVERIFY(QMetaObject::invokeMethod(find("releaseStepNext"), "clicked"));
        settled(deck, 3);
        QCOMPARE(update->property("seen").toInt(), 1);
        QCOMPARE(find("releaseStepNext")->isVisible(), false);
        QQuickItem* notes = find("releaseNotes");
        QVERIFY(notes && notes->isVisible());
        QVERIFY(notes->property("text").toString().contains(QLatin1String("First")));
        actionsInSight();
        // Seen once, going back and forth.
        QVERIFY(QMetaObject::invokeMethod(deck, "goTo", Q_ARG(QVariant, 0)));
        settled(deck, 0);
        QVERIFY(QMetaObject::invokeMethod(deck, "goTo", Q_ARG(QVariant, 3)));
        settled(deck, 3);
        QCOMPARE(update->property("seen").toInt(), 1);

        // The slides in another language, the page in view stays.
        QVERIFY(QMetaObject::invokeMethod(deck, "goTo", Q_ARG(QVariant, 1)));
        settled(deck, 1);
        QVERIFY(update->setProperty("slides", releaseSlides(file, 3, QStringLiteral("Folie"))));
        QTRY_COMPARE(find("releaseTitle")->property("text").toString().left(5), QStringLiteral("Folie"));
        QCOMPARE(deck->property("current").toInt(), 1);
        QCOMPARE(deck->findChild<QObject*>(QStringLiteral("releaseSettling"))->property("running").toBool(), false);

        // Skip and Install are the page's own.
        QSignalSpy closes(root.get(), SIGNAL(closesChanged()));
        QVERIFY(QMetaObject::invokeMethod(find("updateInstall"), "clicked"));
        QCOMPARE(update->property("installed").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(find("updateSkip"), "clicked"));
        QCOMPARE(update->property("skipped").toInt(), 1);
        QCOMPARE(closes.count(), 1);

        // Without notes the last slide is the last page.
        QVERIFY(update->setProperty("seen", 0));
        QVERIFY(update->setProperty("notes", QString()));
        QVERIFY(update->setProperty("slides", QVariantList()));
        QTRY_VERIFY(find("updateDeck") == nullptr);
        QVERIFY(update->setProperty("slides", releaseSlides(file, 2)));
        QTRY_VERIFY((deck = find("updateDeck")) != nullptr);
        QCOMPARE(deck->property("count").toInt(), 2);
        QCOMPARE(update->property("seen").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(find("releaseStepNext"), "clicked"));
        settled(deck, 1);
        QCOMPARE(update->property("seen").toInt(), 1);

        // One slide and no notes: it's the last page at once.
        QVERIFY(update->setProperty("seen", 0));
        QVERIFY(update->setProperty("slides", QVariantList()));
        QTRY_VERIFY(find("updateDeck") == nullptr);
        QVERIFY(update->setProperty("slides", releaseSlides(file, 1)));
        QTRY_VERIFY(find("updateDeck") != nullptr);
        QCOMPARE(update->property("seen").toInt(), 1);

        // No slides: the page is as it was, the notes alone, and nothing to see.
        QVERIFY(update->setProperty("seen", 0));
        QVERIFY(update->setProperty("slides", QVariantList()));
        QVERIFY(update->setProperty("notes", QStringLiteral("- Only notes")));
        QTRY_VERIFY(find("updateDeck") == nullptr);
        QCOMPARE(find("updateHeading")->isVisible(), true);
        QCOMPARE(find("updateNotes")->isVisible(), true);
        QVERIFY(find("releaseDots") == nullptr);
        actionsInSight();
        QCOMPARE(update->property("seen").toInt(), 0);
    }

    // What's New: loading and failing, the notes alone, and the slides with
    // the notes last, the main button Next and on the last page Done.
    void whatsNewPageStatesAndPages()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath("art.json");
        {
            QFile art(file);
            QVERIFY(art.open(QIODevice::WriteOnly));
            art.write(Tests::kLottieSample);
        }
        QQmlEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        QQmlComponent component(&engine);
        component.setData(QString(QLatin1String(kReleaseWindow)).replace(QLatin1String("PAGE"), QStringLiteral("WhatsNewPage")).toUtf8(), QUrl());
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        QObject* highlights = root->property("highlights").value<QObject*>();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->resize(360, 640);
        const auto find = [&](const char* name) { return findItem(window->contentItem(), QString::fromLatin1(name)); };
        const auto shown = [&](const char* name) {
            QQuickItem* item = find(name);
            return item && item->isVisible();
        };
        const auto settled = [&](QQuickItem* deck, int index) {
            QTRY_COMPARE(deck->property("current").toInt(), index);
            QTRY_VERIFY(!deck->findChild<QObject*>(QStringLiteral("releaseSettling"))->property("running").toBool());
        };

        // Being fetched.
        QVERIFY(highlights->setProperty("loading", true));
        QTRY_VERIFY(shown("whatsNewLoading"));
        QVERIFY(!shown("whatsNewError") && !shown("whatsNewDone") && find("whatsNewDeck") == nullptr);
        // It didn't come.
        QVERIFY(highlights->setProperty("error", QStringLiteral("Couldn't load what's new.")));
        QVERIFY(highlights->setProperty("loading", false));
        QTRY_VERIFY(shown("whatsNewError"));
        QVERIFY(!shown("whatsNewLoading"));
        QSignalSpy closes(root.get(), SIGNAL(closesChanged()));
        QVERIFY(QMetaObject::invokeMethod(find("whatsNewClose"), "clicked"));
        QCOMPARE(closes.count(), 1);

        // Notes only: as the Update page has them, with Done.
        QVERIFY(highlights->setProperty("error", QString()));
        QVERIFY(highlights->setProperty("notes", QStringLiteral("- Only notes")));
        QTRY_VERIFY(shown("whatsNewNotes") && shown("whatsNewDone"));
        QVERIFY(find("whatsNewDeck") == nullptr && find("releaseDots") == nullptr);
        QVERIFY(QMetaObject::invokeMethod(find("whatsNewDone"), "clicked"));
        QCOMPARE(closes.count(), 2);

        // Slides, then the notes.
        QVERIFY(highlights->setProperty("slides", releaseSlides(file, 2)));
        QQuickItem* deck = nullptr;
        QTRY_VERIFY((deck = find("whatsNewDeck")) != nullptr);
        QCOMPARE(deck->property("count").toInt(), 3);
        QVERIFY(!shown("whatsNewDone") && !shown("releaseStepNext"));
        QCOMPARE(find("whatsNewMain")->property("text").toString(), QStringLiteral("Next"));
        QVERIFY(shown("whatsNewSkip"));
        QCOMPARE(highlights->property("seen").toInt(), 0);
        QVERIFY(QMetaObject::invokeMethod(find("whatsNewMain"), "clicked"));
        settled(deck, 1);
        QCOMPARE(find("whatsNewMain")->property("text").toString(), QStringLiteral("Next"));
        QVERIFY(QMetaObject::invokeMethod(find("whatsNewMain"), "clicked"));
        settled(deck, 2);
        QCOMPARE(find("whatsNewMain")->property("text").toString(), QStringLiteral("Done"));
        QCOMPARE(highlights->property("seen").toInt(), 1);
        QVERIFY(!shown("whatsNewSkip"));
        QVERIFY(shown("releaseNotes"));
        QVERIFY(QMetaObject::invokeMethod(find("whatsNewMain"), "clicked"));
        QCOMPARE(closes.count(), 3);

        // Skip leaves from any page.
        QVERIFY(QMetaObject::invokeMethod(deck, "goTo", Q_ARG(QVariant, 0)));
        settled(deck, 0);
        QVERIFY(QMetaObject::invokeMethod(find("whatsNewSkip"), "clicked"));
        QCOMPARE(closes.count(), 4);

        // One slide and no notes: Done from the first page.
        QVERIFY(highlights->setProperty("seen", 0));
        QVERIFY(highlights->setProperty("notes", QString()));
        QVERIFY(highlights->setProperty("slides", QVariantList()));
        QTRY_VERIFY(find("whatsNewDeck") == nullptr);
        QVERIFY(highlights->setProperty("slides", releaseSlides(file, 1)));
        QTRY_VERIFY(find("whatsNewDeck") != nullptr);
        QCOMPARE(highlights->property("seen").toInt(), 1);
        QCOMPARE(find("whatsNewMain")->property("text").toString(), QStringLiteral("Done"));
    }

    // Pictures of every page of the release views, in both themes and at
    // sizes from a small phone to a head unit, with the real slides of 0.9.0:
    // set CLOUDMUS_MOBILE_HL_DIST to the output of `highlights/build.py` and
    // CLOUDMUS_MOBILE_SHOTS to where the pictures go.
    void releaseViewsShots()
    {
        const QString dist = qEnvironmentVariable("CLOUDMUS_MOBILE_HL_DIST");
        const QString shots = qEnvironmentVariable("CLOUDMUS_MOBILE_SHOTS");
        if (dist.isEmpty() || shots.isEmpty())
            QSKIP("Set CLOUDMUS_MOBILE_HL_DIST and CLOUDMUS_MOBILE_SHOTS for the pictures");
        QDir().mkpath(shots);
        QFile index(dist + QStringLiteral("/index.json"));
        QVERIFY(index.open(QIODevice::ReadOnly));
        const QJsonArray raw = QJsonDocument::fromJson(index.readAll()).object().value(QStringLiteral("releases")).toArray()
                                   .first().toObject().value(QStringLiteral("slides")).toArray();
        const auto slidesIn = [&](const QString& language) {
            QVariantList slides;
            for (const QJsonValue& value : raw) {
                const QJsonObject slide = value.toObject();
                const QJsonObject texts = slide.value(QStringLiteral("texts")).toObject().value(language).toObject();
                const QString phone = texts.value(QStringLiteral("textPhone")).toString();
                slides.append(QVariantMap { { QStringLiteral("id"), slide.value(QStringLiteral("id")).toString() },
                    { QStringLiteral("seed"), slide.value(QStringLiteral("seed")).toString() },
                    { QStringLiteral("title"), texts.value(QStringLiteral("title")).toString() },
                    { QStringLiteral("text"), phone.isEmpty() ? texts.value(QStringLiteral("text")).toString() : phone },
                    { QStringLiteral("art"), dist + QLatin1Char('/') + slide.value(QStringLiteral("art")).toObject().value(QStringLiteral("phone")).toString() } });
            }
            return slides;
        };
        const QString notes = QStringLiteral(
            "## 0.9.0 · 3 October 2026\n\n- The queue can be reordered by dragging\n- Phones can play as a room of speakers\n"
            "- Fixed a crash when a playlist is empty\n\n## 0.8.2 · 12 September 2026\n\n- Faster start\n- A few fixes in the Library");

        struct Shape {
            QSize size;
            const char* language;
        };
        const Shape shapes[] = { { { 320, 568 }, "de" }, { { 568, 320 }, "de" }, { { 412, 915 }, "de" },
            { { 412, 915 }, "en" }, { { 1280, 800 }, "de" }, { { 1920, 1080 }, "en" } };
        for (const QString& page : { QStringLiteral("UpdatePage"), QStringLiteral("WhatsNewPage") }) {
            QQmlEngine engine;
            engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
            QQmlComponent component(&engine);
            component.setData(QString(QLatin1String(kReleaseWindow)).replace(QLatin1String("PAGE"), page).toUtf8(), QUrl());
            std::unique_ptr<QObject> root(component.create());
            QVERIFY2(root, qPrintable(component.errorString()));
            auto* window = qobject_cast<QQuickWindow*>(root.get());
            auto* theme = engine.singletonInstance<QObject*>("Cloudmus.Mobile", "Theme");
            QObject* screen = root->property(page == QLatin1String("UpdatePage") ? "update" : "highlights").value<QObject*>();
            QVERIFY(window && theme && screen);
            QVERIFY(QTest::qWaitForWindowExposed(window));
            const QString deckName = page == QLatin1String("UpdatePage") ? QStringLiteral("updateDeck") : QStringLiteral("whatsNewDeck");
            const auto grab = [&](const QString& name) {
                QTest::qWait(900);
                const QImage picture = window->grabWindow();
                QVERIFY2(picture.save(QStringLiteral("%1/%2-%3.png").arg(shots, page.left(page.size() - 4).toLower(), name)),
                    qPrintable(name));
            };
            for (const bool dark : { true, false }) {
                QVERIFY(theme->setProperty("dark", dark));
                for (const Shape& shape : shapes) {
                    const QString tag = QStringLiteral("%1-%2x%3-%4").arg(dark ? "dark" : "light").arg(shape.size.width())
                                            .arg(shape.size.height()).arg(QLatin1String(shape.language));
                    window->resize(shape.size);
                    QVERIFY(screen->setProperty("notes", notes));
                    QVERIFY(screen->setProperty("slides", slidesIn(QLatin1String(shape.language))));
                    QQuickItem* deck = nullptr;
                    QTRY_VERIFY((deck = findItem(window->contentItem(), deckName)) != nullptr);
                    const int count = deck->property("count").toInt();
                    for (int i = 0; i < count; ++i) {
                        QVERIFY(QMetaObject::invokeMethod(deck, "goTo", Q_ARG(QVariant, i)));
                        grab(QStringLiteral("%1-%2").arg(tag).arg(i));
                    }
                    // No slides: the notes alone.
                    QVERIFY(screen->setProperty("slides", QVariantList()));
                    QTRY_VERIFY(findItem(window->contentItem(), deckName) == nullptr);
                    grab(QStringLiteral("%1-notes-only").arg(tag));
                }
            }
            QVERIFY(theme->setProperty("dark", true));
            if (page == QLatin1String("WhatsNewPage")) {
                for (const bool dark : { true, false }) {
                    QVERIFY(theme->setProperty("dark", dark));
                    window->resize(360, 640);
                    QVERIFY(screen->setProperty("loading", true));
                    grab(QStringLiteral("%1-loading").arg(dark ? "dark" : "light"));
                    QVERIFY(screen->setProperty("loading", false));
                    QVERIFY(screen->setProperty("notes", QString()));
                    QVERIFY(screen->setProperty("error", QStringLiteral("Couldn't load what's new.")));
                    grab(QStringLiteral("%1-error").arg(dark ? "dark" : "light"));
                    QVERIFY(screen->setProperty("error", QString()));
                }
                QVERIFY(theme->setProperty("dark", true));
            }
        }
    }

    // What's New in the app: the core opens it once after an update, when the
    // app is in front, and its page follows; from the menu it comes again.
    // It and the update's page are never on top of each other: the one that's
    // up first is finished, then the other comes.
    void whatsNewAndTheUpdateTakeTurns()
    {
        const auto forget = [] {
            Config::Settings s;
            s.setHighlightsSeenVersion(QString());
            qputenv("CLOUDMUS_UPDATE_FROM", kVersion);
            qunsetenv("CLOUDMUS_UPDATE_FEED");
            qunsetenv("CLOUDMUS_HIGHLIGHTS_FEED");
        };
        forget();
        const auto guard = qScopeGuard(forget);

        Tests::FakeUpstream upstream;
        const QString h8 = QString::fromLatin1(
            QCryptographicHash::hash(Tests::kLottieSample, QCryptographicHash::Sha256).toHex().left(8));
        QJsonArray releases;
        for (const QString& version : { QStringLiteral("0.9.2"), QStringLiteral("0.9.3") }) {
            const QString art = QStringLiteral("%1/hl-%2.json").arg(version, h8);
            upstream.bodies.insert(QStringLiteral("/") + art, Tests::kLottieSample);
            const QJsonObject texts { { QStringLiteral("en"),
                QJsonObject { { QStringLiteral("title"), QStringLiteral("Slide of %1").arg(version) },
                    { QStringLiteral("text"), QStringLiteral("What %1 does.").arg(version) } } } };
            releases.append(QJsonObject { { QStringLiteral("version"), version },
                { QStringLiteral("slides"),
                    QJsonArray { QJsonObject { { QStringLiteral("id"), QStringLiteral("s-%1").arg(version) },
                        { QStringLiteral("seed"), QStringLiteral("CloudMus · %1").arg(version) },
                        { QStringLiteral("art"), art }, { QStringLiteral("texts"), texts } } } } });
        }
        upstream.bodies.insert(QStringLiteral("/index.json"), QJsonDocument(QJsonObject { { QStringLiteral("releases"), releases } }).toJson());
        const auto release = [&](const QString& version, const QString& body) {
            return QJsonObject { { QStringLiteral("tag_name"), version }, { QStringLiteral("body"), body },
                { QStringLiteral("html_url"), QStringLiteral("https://example.org/releases/%1").arg(version) },
                { QStringLiteral("published_at"), QStringLiteral("2026-09-10T12:00:00Z") },
                { QStringLiteral("draft"), false }, { QStringLiteral("prerelease"), false },
                { QStringLiteral("assets"),
                    QJsonArray { QJsonObject { { QStringLiteral("name"), QStringLiteral("CloudMus-%1%2").arg(version, Update::platformAssetSuffix()) },
                        { QStringLiteral("browser_download_url"), upstream.url(QStringLiteral("/pkg")) },
                        { QStringLiteral("size"), 1024 } } } } };
        };
        upstream.bodies.insert(QStringLiteral("/releases.json"),
            QJsonDocument(QJsonArray { release(QStringLiteral("0.9.3"), QStringLiteral("- notes of 0.9.3")),
                              release(QStringLiteral("0.9.2"), QStringLiteral("- notes of 0.9.2")) }).toJson());
        qputenv("CLOUDMUS_UPDATE_FROM", "0.9.2");
        qputenv("CLOUDMUS_UPDATE_FEED", upstream.url(QStringLiteral("/releases.json")).toUtf8());
        qputenv("CLOUDMUS_HIGHLIGHTS_FEED", upstream.url(QStringLiteral("/index.json")).toUtf8());

        QTemporaryDir dir;
        App::MobileCore core({ dir.filePath("core.ini") });
        Ui::Backend backend(core);
        Ui::Platform platform(dir.path());
        QQmlApplicationEngine engine;
        engine.addImageProvider(QStringLiteral("aura"), new Ui::AuraImageProvider);
        engine.addImageProvider(QStringLiteral("cover"), new Ui::CoverImageProvider);
        engine.setInitialProperties({
            { "backend", QVariant::fromValue<QObject*>(&backend) },
            { "platform", QVariant::fromValue<QObject*>(&platform) },
        });
        engine.loadFromModule("Cloudmus.Mobile", "Main");
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(420, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto* stack = window->findChild<QQuickItem*>("stack");
        QVERIFY(stack);
        QObject* highlights = backend.highlightsScreen();
        QObject* updates = backend.updateScreen();
        QVERIFY(highlights && updates);
        const auto page = [&](const char* name) { return window->findChild<QQuickItem*>(QString::fromLatin1(name)); };
        const auto settled = [&] { QTRY_VERIFY(!stack->property("busy").toBool()); };

        // After an update, at startup: its page comes up by itself, with the
        // slides of this release (not of the next one) and the notes last.
        QTRY_VERIFY_WITH_TIMEOUT(page("whatsNewPage") != nullptr, 10000);
        QCOMPARE(stack->property("depth").toInt(), 2);
        QCOMPARE(highlights->property("open").toBool(), true);
        QQuickItem* deck = nullptr;
        QTRY_VERIFY((deck = findItem(page("whatsNewPage"), QStringLiteral("whatsNewDeck"))) != nullptr);
        QCOMPARE(deck->property("count").toInt(), 2);
        QCOMPARE(highlights->property("slides").toList().first().toMap().value(QStringLiteral("title")).toString(),
            QStringLiteral("Slide of 0.9.2"));
        QVERIFY(window->property("_highlightsAsked").toBool());
        settled();

        // An update found by hand meanwhile waits for it.
        QVERIFY(QMetaObject::invokeMethod(window, "checkForUpdates", Q_ARG(QVariant, true)));
        QTRY_VERIFY_WITH_TIMEOUT(updates->property("step").toInt() == 1, 10000);
        QTest::qWait(600);
        QVERIFY(page("updatePage") == nullptr);
        QCOMPARE(stack->property("depth").toInt(), 2);
        // System Back leaves What's New, remembering it was seen; the update's page comes.
        QVERIFY(QMetaObject::invokeMethod(stack, "goBack"));
        QTRY_VERIFY(page("whatsNewPage") == nullptr);
        QTRY_VERIFY(page("updatePage") != nullptr);
        QTRY_COMPARE(highlights->property("open").toBool(), false);
        QTRY_COMPARE(core.core().settings().highlightsSeenVersion(), QStringLiteral("0.9.2"));
        QTRY_VERIFY((deck = findItem(page("updatePage"), QStringLiteral("updateDeck"))) != nullptr);
        QCOMPARE(deck->property("count").toInt(), 2);
        settled();

        // What's New asked for while the update is up waits for it...
        QVERIFY(QMetaObject::invokeMethod(highlights, "show"));
        QTRY_VERIFY_WITH_TIMEOUT(highlights->property("open").toBool() && !highlights->property("loading").toBool(), 10000);
        QTest::qWait(600);
        QVERIFY(page("whatsNewPage") == nullptr);
        QCOMPARE(stack->property("depth").toInt(), 2);
        // ...until it's left.
        QVERIFY(QMetaObject::invokeMethod(stack, "goBack"));
        QTRY_VERIFY(page("whatsNewPage") != nullptr);
        QTRY_VERIFY(page("updatePage") == nullptr);
        settled();
        // Its button on the last page closes it.
        QTRY_VERIFY((deck = findItem(page("whatsNewPage"), QStringLiteral("whatsNewDeck"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(deck, "goTo", Q_ARG(QVariant, 1)));
        QTRY_COMPARE(deck->property("current").toInt(), 1);
        QQuickItem* done = findItem(page("whatsNewPage"), QStringLiteral("whatsNewMain"));
        QVERIFY(done);
        QTRY_COMPARE(done->property("text").toString(), QStringLiteral("Done"));
        QVERIFY(QMetaObject::invokeMethod(done, "clicked"));
        QTRY_VERIFY(page("whatsNewPage") == nullptr);
        QTRY_COMPARE(highlights->property("open").toBool(), false);
        QCOMPARE(stack->property("depth").toInt(), 1);

        // From the About page: it opens over it, and leads back to it.
        settled();
        QVERIFY(QMetaObject::invokeMethod(page("playlist"), "aboutRequested"));
        QTRY_VERIFY(page("aboutPage") != nullptr);
        settled();
        const auto row = [&](const char* name) { return findItem(page("aboutPage"), QString::fromLatin1(name)); };
        QVERIFY(QMetaObject::invokeMethod(row("aboutWhatsNew"), "clicked"));
        QTRY_VERIFY_WITH_TIMEOUT(page("whatsNewPage") != nullptr, 10000);
        QVERIFY(QMetaObject::invokeMethod(stack, "goBack"));
        QTRY_VERIFY(page("whatsNewPage") == nullptr);
        QTRY_COMPARE(highlights->property("open").toBool(), false);
        settled();

        // The update known is offered there; skipped, there's a check instead,
        // which finds it again.
        QVERIFY(row("aboutUpdates")->property("text").toString().contains(QStringLiteral("0.9.3")));
        QVERIFY(QMetaObject::invokeMethod(row("aboutUpdates"), "clicked"));
        QTRY_VERIFY(page("updatePage") != nullptr);
        settled();
        QVERIFY(QMetaObject::invokeMethod(updates, "skip"));
        QVERIFY(QMetaObject::invokeMethod(stack, "goBack"));
        QTRY_VERIFY(page("updatePage") == nullptr);
        settled();
        QTRY_VERIFY(!row("aboutUpdates")->property("text").toString().contains(QStringLiteral("0.9.3")));
        // An outcome stays in the row, not a toast that takes it away.
        upstream.bodies.insert(QStringLiteral("/releases.json"), "[]");
        QVERIFY(QMetaObject::invokeMethod(row("aboutUpdates"), "clicked"));
        QTRY_VERIFY(row("aboutUpdates")->property("subtitle").toString().contains(QStringLiteral("0.9.2")));
        QVERIFY(!updates->property("checkHeading").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(stack, "goBack"));
        QTRY_VERIFY(page("aboutPage") == nullptr);
        QVERIFY(updates->property("checkHeading").toString().isEmpty());
    }
};

int main(int argc, char** argv)
{
    // The same binary doubles as the backend the tests start.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], Tests::kFakeBackendArgument) == 0)
            return Tests::runFakeBackend(argc - i - 1, argv + i + 1);
    }
    // The texts the tests look for are English, whatever the machine speaks.
    qputenv("LC_ALL", "en_US.UTF-8");
    qunsetenv("LANGUAGE");
    Tests::useThrowawayHome();
    QGuiApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("cloudmus-tests"));
    QCoreApplication::setApplicationName(QStringLiteral("cloudmus-mobile-tests"));
    // Anything a test saves goes to throwaway locations, not the user's.
    QStandardPaths::setTestModeEnabled(true);
    // The same all the year round: the holidays come in the tests about them.
    qputenv("CLOUDMUS_HOLIDAY", "0");
    qputenv("CLOUDMUS_UPDATE_FROM", kVersion);
    return Tests::runTests({ []() -> QObject* { return new SharedCoreTest; } }, argc, argv);
}

#include "SharedCoreTest.moc"
