// Looks again into what the check under the music kept (SyncWindow), by the
// same code the player runs, with other settings if asked:
//
//     cloudmus-sync-lab <folder>... [name=value]...
//
// A folder is one window or holds many; the names are those of tuning.json.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTextStream>

#include "SyncWindow.h"

using WebRemote::SyncWindow;

int main(int argc, char** argv)
{
    const QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    QJsonObject changes;
    QStringList folders;
    const auto arguments = QCoreApplication::arguments().mid(1);
    for (const auto& argument : arguments) {
        if (const auto at = argument.indexOf(QLatin1Char('=')); at > 0 && !QFileInfo::exists(argument)) {
            const auto value = argument.mid(at + 1);
            changes.insert(argument.left(at),
                QJsonDocument::fromJson('[' + value.toUtf8() + ']').array().at(0));
            continue;
        }
        const QDir folder(argument);
        if (folder.exists(QStringLiteral("window.json"))) {
            folders.append(argument);
            continue;
        }
        const auto inside = folder.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const auto& name : inside) {
            if (QFileInfo::exists(folder.filePath(name + QStringLiteral("/window.json"))))
                folders.append(folder.filePath(name));
        }
    }
    if (folders.isEmpty()) {
        out << "usage: cloudmus-sync-lab <folder>... [name=value]...\nnames: "
            << QStringList(WebRemote::SyncTuning().toJson().keys()).join(QStringLiteral(" ")) << '\n';
        return 1;
    }
    for (const auto& folder : std::as_const(folders)) {
        auto window = SyncWindow::load(folder);
        if (!window) {
            out << folder << ": can't be read\n";
            continue;
        }
        window->tuning.apply(changes);
        QElapsedTimer timer;
        timer.start();
        const auto result = window->find();
        out << QDir(folder).dirName() << "  music at " << result.arrivalMs << " ms, the player's code at " << result.playerMs << " ms, taken out "
            << QString::number(result.musicOutDb, 'f', 1) << " dB, looked for "
            << QString::number(double(timer.elapsed()) / 1000, 'f', 1) << " s\n";
        const auto then = SyncWindow::loadJson(QDir(folder).filePath(QStringLiteral("result.json"))).value("speakers").toArray();
        for (size_t index = 0; index < result.speakers.size(); ++index) {
            const auto& one = result.speakers[index];
            const auto& id = window->speakers[index].id;
            out << "  " << (id.isEmpty() ? QStringLiteral("player") : id.left(6)).leftJustified(8) << "late "
                << QString::number(one.lateMs, 'f', 2).rightJustified(8) << " ms  off "
                << QString::number(one.offMs, 'f', 2).rightJustified(8) << " ms  certainty "
                << QString::number(one.certainty, 'f', 1).rightJustified(6) << (one.sure ? "  sure  " : "  unsure") << "  drift "
                << one.driftPpm << " ppm";
            if (!then.isEmpty())
                out << "  (then " << then.at(qsizetype(index)).toObject().value("offMs").toDouble() << " ms, "
                    << then.at(qsizetype(index)).toObject().value("certainty").toDouble() << ')';
            out << '\n';
        }
        out.flush();
    }
    return 0;
}
