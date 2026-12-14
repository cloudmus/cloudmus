#pragma once

#include <QString>

namespace SignIn {

class BrowserSignIn;

// Gives it this platform's browser, if there's one.
void setUpBrowser(BrowserSignIn& signIn);

// What installs WebKitGTK on the Linux that has this /etc/os-release; empty
// for one not known.
QString webKitInstallCommand(const QString& osRelease);

} // namespace SignIn
