#include "Logging.h"

#include <cstdio>
#include <cstdlib>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QProcessEnvironment>
#include <QTextStream>

#include "CrashReporter.h"
#include "Paths.h"

namespace {

bool g_debugEnabled = false;
QFile* g_logFile = nullptr;

QtMessageHandler g_defaultHandler = nullptr;

// Qt's KDE theme reads the fonts from kdeglobals, where the host's newer Qt
// may have written them in a format the AppImage's Qt doesn't know. Nothing is
// lost: the app has its own font.
bool isFontWarning(QtMsgType type, const QString& msg)
{
    return type == QtWarningMsg && msg.startsWith(QLatin1String("QFont::fromString: Invalid description"));
}

const char* levelName(QtMsgType type)
{
    switch (type) {
        case QtDebugMsg:
            return "DEBUG";
        case QtInfoMsg:
            return "INFO";
        case QtWarningMsg:
            return "WARN";
        case QtCriticalMsg:
            return "ERROR";
        case QtFatalMsg:
            return "FATAL";
    }
    return "?";
}

void messageHandler(QtMsgType type, const QMessageLogContext& context, const QString& msg)
{
    if (isFontWarning(type, msg))
        return;

    // context.category is "default" for plain qDebug()/qWarning() calls (no
    // QLoggingCategory involved) — only show it when it's an actual named
    // category (e.g. "cloudmus.rpc.client", declared once per module via
    // Q_LOGGING_CATEGORY — see Rpc/RpcClient.cpp — instead of repeating the
    // module name as a string literal in every log call).
    const bool hasCategory = context.category != nullptr && qstrcmp(context.category, "default") != 0;
    const QString categoryPrefix
        = hasCategory ? QString::fromLatin1(context.category) + QStringLiteral(": ") : QString();

    const QString line = QStringLiteral("%1 [%2] %3%4")
                             .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs),
                                 QString::fromLatin1(levelName(type)), categoryPrefix, msg);

    // Every message, verbose or not: a crash report carries the last ones,
    // and the crash that needs them rarely happens with --debug on.
    // Not what the guests' devices tell of themselves: it isn't the owner's to
    // send, and would push the rest out.
    if (!hasCategory || qstrcmp(context.category, "cloudmus.webremote.telemetry") != 0)
        Diagnostics::CrashReporter::addBreadcrumb(line);

    // Verbose (qDebug/qInfo) output is opt-in; warnings/errors always show —
    // those indicate a real problem (backend spawn failure, RPC error, etc.)
    // the user should see without needing --debug.
    if ((type == QtDebugMsg || type == QtInfoMsg) && !g_debugEnabled)
        return;

    FILE* stream = (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg) ? stderr : stdout;
    std::fprintf(stream, "%s\n", qPrintable(line));
    std::fflush(stream);

    if (g_logFile != nullptr && g_logFile->isOpen()) {
        QTextStream ts(g_logFile);
        ts << line << '\n';
        ts.flush();
    }

    if (type == QtFatalMsg)
        std::abort();
}

} // namespace

bool debugLoggingRequested()
{
    const QString env = QProcessEnvironment::systemEnvironment().value(QStringLiteral("CLOUDMUS_QT_DEBUG"));
    const QString normalized = env.trimmed().toLower();
    if (normalized == QStringLiteral("1") || normalized == QStringLiteral("true")
        || normalized == QStringLiteral("yes")) {
        return true;
    }
    return QCoreApplication::arguments().contains(QStringLiteral("--debug"));
}

void installLogging()
{
    g_debugEnabled = debugLoggingRequested();
    if (g_debugEnabled) {
        const QString dir = Config::stateDir();
        QDir().mkpath(dir);
        g_logFile = new QFile(dir + QStringLiteral("/debug.log"));
        if (!g_logFile->open(QIODevice::Append | QIODevice::Text)) {
            delete g_logFile;
            g_logFile = nullptr;
        }
    }
    qInstallMessageHandler(messageHandler);
    if (g_debugEnabled) {
        qInfo() << "cloudmus-qt: debug logging enabled"
                << (g_logFile != nullptr ? "(also writing to " + g_logFile->fileName() + ")"
                                         : "(log file unavailable)");
    }
}

void muteFontWarnings()
{
    g_defaultHandler
        = qInstallMessageHandler([](QtMsgType type, const QMessageLogContext& context, const QString& msg) {
              if (!isFontWarning(type, msg))
                  g_defaultHandler(type, context, msg);
          });
}
