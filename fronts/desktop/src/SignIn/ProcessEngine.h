#pragma once

#include <QByteArray>
#include <QProcess>
#include <QSet>

#include "Engine.h"

namespace SignIn {

// A browser window in a process of its own: cloudmus-signin-webkit
// (signin-webkit/main.cpp, which has the conversation's words).
class ProcessEngine : public Engine {
    Q_OBJECT

public:
    explicit ProcessEngine(const QString& program, QStringList arguments = {}, QObject* parent = nullptr);
    ~ProcessEngine() override;

    // The environment for a program of the host's: without what the AppImage
    // has set for itself.
    static QProcessEnvironment hostEnvironment(QProcessEnvironment environment);

    void start(const Request& request) override;
    void raise() override;
    void askCookies(const QStringList& urls) override;

private:
    void say(const QByteArray& what, const QString& value = {});
    void read();
    void handle(const QByteArray& line);
    void fail();

    QProcess process_;
    QString userAgent_;
    QSet<QString> asked_; // cookies not answered yet
    QMap<QString, QString> headers_;
    bool over_ = false;
};

} // namespace SignIn
