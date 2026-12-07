#pragma once

#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace SignIn {

// What a browser window is to open, and how.
struct Request {
    enum class Route {
        System,
        Direct,
        // The HTTP proxy at 127.0.0.1:proxyPort, and never past it.
        Proxy,
    };

    QUrl url;
    QString title;
    // An address starting with this isn't loaded but reported by reached().
    // Empty: none.
    QString doneUrlPrefix;
    Route route = Route::System;
    quint16 proxyPort = 0;
};

// A browser window the platform provides: it shows pages and says what it has
// come to, while Session decides what that means. Its session is its own —
// it starts with no cookies and leaves none behind. Deleting it closes the
// window.
class Engine : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    // Opens the window. Once.
    virtual void start(const Request& request) = 0;
    // Brings the window to the front.
    virtual void raise() = 0;
    // Answered by cookies().
    virtual void askCookies(const QStringList& urls) = 0;

    // What a window is called: where it is too, as the user is about to type
    // a password.
    static QString windowTitle(const QString& title, const QUrl& url)
    {
        return url.host().isEmpty() ? title : title + QStringLiteral(" \u2014 ") + url.host();
    }
    // A page, or what one is made of: not another app's link.
    static bool isPage(const QUrl& url)
    {
        static const QStringList schemes { QStringLiteral("https"), QStringLiteral("http"), QStringLiteral("about"),
            QStringLiteral("blob"), QStringLiteral("data") };
        return schemes.contains(url.scheme());
    }
    static QString couldNotOpen() { return tr("The sign-in window couldn't be opened."); }

signals:
    void pageFinished(const QUrl& url);
    void reached(const QString& url);
    // The Cookie header for each of the addresses asked about.
    void cookies(const QMap<QString, QString>& headers, const QString& userAgent);
    // The user closed the window.
    void closed();
    // It can't go on; nothing follows.
    void failed(const QString& error);
};

} // namespace SignIn
