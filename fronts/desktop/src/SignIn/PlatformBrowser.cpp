#include "PlatformBrowser.h"

#include <QCoreApplication>
#include <QFile>
#include <QGuiApplication>
#include <QProcess>

#include "BrowserSignIn.h"
#include "ProcessEngine.h"

namespace SignIn {

QString webKitInstallCommand(const QString& osRelease)
{
    QStringList ids;
    for (const QString& line : osRelease.split(QLatin1Char('\n'))) {
        const QString key = line.section(QLatin1Char('='), 0, 0).trimmed();
        QString value = line.section(QLatin1Char('='), 1).trimmed();
        value.remove(QLatin1Char('"')).remove(QLatin1Char('\''));
        // Its own name before those it's like.
        if (key == QStringLiteral("ID"))
            ids.prepend(value);
        else if (key == QStringLiteral("ID_LIKE"))
            ids.append(value.split(QLatin1Char(' '), Qt::SkipEmptyParts));
    }
    for (const QString& id : ids) {
        if (id == QStringLiteral("debian") || id == QStringLiteral("ubuntu"))
            return QStringLiteral("sudo apt install libwebkit2gtk-4.1-0");
        if (id == QStringLiteral("fedora"))
            return QStringLiteral("sudo dnf install webkit2gtk4.1");
        if (id == QStringLiteral("arch"))
            return QStringLiteral("sudo pacman -S webkit2gtk-4.1");
        if (id.contains(QStringLiteral("suse")))
            return QStringLiteral("sudo zypper install libwebkit2gtk-4_1-0");
    }
    return QString();
}

#ifdef Q_OS_LINUX

namespace {

// Looks for WebKitGTK, off the main thread's way; again whenever the user
// comes back to the app, until it's there — they may have just installed it.
class WebKitCheck : public QObject {
public:
    explicit WebKitCheck(BrowserSignIn& signIn)
        : QObject(&signIn)
        , signIn_(signIn)
        , helper_(QCoreApplication::applicationDirPath() + QStringLiteral("/cloudmus-signin-webkit"))
    {
        process_.setProcessEnvironment(ProcessEngine::hostEnvironment(QProcessEnvironment::systemEnvironment()));
        process_.setStandardOutputFile(QProcess::nullDevice());
        process_.setStandardErrorFile(QProcess::nullDevice());
        connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
            if (status == QProcess::NormalExit && code == 0)
                found();
            else
                notFound();
        });
        connect(qApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
            if (state == Qt::ApplicationActive)
                check();
        });
        check();
    }

private:
    void check()
    {
        // No helper built in: nothing to install would help.
        if (found_ || process_.state() != QProcess::NotRunning || !QFile::exists(helper_))
            return;
        process_.start(helper_, { QStringLiteral("--check") });
    }

    void found()
    {
        found_ = true;
        signIn_.setBrowser({ [helper = helper_]() { return std::make_unique<ProcessEngine>(helper); }, true });
    }

    void notFound()
    {
        if (told_)
            return;
        told_ = true;
        QFile osRelease(QStringLiteral("/etc/os-release"));
        QString text;
        if (osRelease.open(QIODevice::ReadOnly))
            text = QString::fromUtf8(osRelease.readAll());
        signIn_.setInstallable(webKitInstallCommand(text));
    }

    BrowserSignIn& signIn_;
    const QString helper_;
    QProcess process_;
    bool found_ = false;
    bool told_ = false;
};

} // namespace

void setUpBrowser(BrowserSignIn& signIn) { new WebKitCheck(signIn); }

// EngineWin.cpp and EngineMac.mm have their own.
#elif !defined(CLOUDMUS_SIGNIN_ENGINE)

void setUpBrowser(BrowserSignIn&) { }

#endif

} // namespace SignIn
