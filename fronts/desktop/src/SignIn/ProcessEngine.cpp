#include "ProcessEngine.h"

#include <QLoggingCategory>

Q_DECLARE_LOGGING_CATEGORY(lcSignIn)

namespace SignIn {

ProcessEngine::ProcessEngine(const QString& program, QStringList arguments, QObject* parent)
    : Engine(parent)
{
    process_.setProgram(program);
    process_.setArguments(arguments);
    process_.setProcessEnvironment(hostEnvironment(QProcessEnvironment::systemEnvironment()));
    connect(&process_, &QProcess::readyReadStandardOutput, this, &ProcessEngine::read);
    // What GTK and WebKit complain about. Not logged: it may name addresses.
    connect(&process_, &QProcess::readyReadStandardError, this, [this]() { process_.readAllStandardError(); });
    connect(&process_, &QProcess::finished, this, [this]() {
        read();
        fail();
    });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail();
    });
}

ProcessEngine::~ProcessEngine()
{
    process_.disconnect(this);
    if (process_.state() == QProcess::NotRunning)
        return;
    process_.kill();
    process_.waitForFinished(1000);
}

QProcessEnvironment ProcessEngine::hostEnvironment(QProcessEnvironment environment)
{
    const QString appDir = environment.value(QStringLiteral("APPDIR"));
    for (const char* name : { "APPIMAGE", "APPDIR", "ARGV0", "OWD" })
        environment.remove(QLatin1String(name));
    const QString libraryPath = QStringLiteral("LD_LIBRARY_PATH");
    if (appDir.isEmpty() || !environment.contains(libraryPath))
        return environment;
    QStringList kept;
    for (const QString& path : environment.value(libraryPath).split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
        if (path != appDir && !path.startsWith(appDir + QLatin1Char('/')))
            kept.append(path);
    }
    if (kept.isEmpty())
        environment.remove(libraryPath);
    else
        environment.insert(libraryPath, kept.join(QLatin1Char(':')));
    return environment;
}

void ProcessEngine::start(const Request& request)
{
    process_.start();
    say("title", request.title);
    say("url", request.url.toString(QUrl::FullyEncoded));
    if (!request.doneUrlPrefix.isEmpty())
        say("prefix", request.doneUrlPrefix);
    if (request.route == Request::Route::Direct)
        say("proxy", QStringLiteral("direct"));
    else if (request.route == Request::Route::Proxy)
        say("proxy", QStringLiteral("http://127.0.0.1:%1").arg(request.proxyPort));
    say("open");
}

void ProcessEngine::raise() { say("raise"); }

void ProcessEngine::askCookies(const QStringList& urls)
{
    headers_.clear();
    asked_ = QSet<QString>(urls.cbegin(), urls.cend());
    for (const QString& url : urls)
        say("cookies", url);
}

void ProcessEngine::say(const QByteArray& what, const QString& value)
{
    // A line each.
    QString flat = value;
    flat.replace(QLatin1Char('\n'), QLatin1Char(' '));
    process_.write(what + (flat.isEmpty() ? QByteArray() : ' ' + flat.toUtf8()) + '\n');
}

void ProcessEngine::read()
{
    while (!over_ && process_.canReadLine())
        handle(process_.readLine().chopped(1));
}

void ProcessEngine::handle(const QByteArray& line)
{
    const qsizetype space = line.indexOf(' ');
    const QByteArray what = line.left(space);
    const QString value = space < 0 ? QString() : QString::fromUtf8(line.mid(space + 1));
    if (what == "agent") {
        userAgent_ = value;
    } else if (what == "page") {
        emit pageFinished(QUrl(value));
    } else if (what == "reached") {
        emit reached(value);
    } else if (what == "cookies") {
        const qsizetype tab = value.indexOf(QLatin1Char('\t'));
        if (tab < 0 || !asked_.remove(value.left(tab)))
            return;
        headers_.insert(value.left(tab), value.mid(tab + 1));
        if (asked_.isEmpty())
            emit cookies(headers_, userAgent_);
    } else if (what == "closed") {
        over_ = true;
        emit closed();
    }
}

void ProcessEngine::fail()
{
    if (over_)
        return;
    over_ = true;
    qCWarning(lcSignIn) << "the sign-in window's process ended:" << process_.error() << process_.exitCode();
    emit failed(couldNotOpen());
}

} // namespace SignIn
