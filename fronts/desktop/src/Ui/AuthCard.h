#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>

#include "AuthStates.h"
#include "BrowserSignIn.h"
#include "Card.h"

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;

namespace Ui {

class CircularLoader;

class CopyButton;
class QrCodeView;

// Signing in to a source, by the methods it offers (docs/protocol.md §10), as
// the mobile front's SignInCard does: those that can be carried out here are
// offered to choose from, the best one marked and chosen to begin with. In a
// browser window (SignIn::BrowserSignIn), with a code to enter on a web page —
// its address as a QR code too — or by a form.
class AuthCard : public Card {
    Q_OBJECT

public:
    explicit AuthCard(QWidget* parent = nullptr);

    // Another source starts the card over.
    void setSource(const QString& sourceId, const QString& sourceName);
    // Shows it, with what there is to sign in by now.
    void showState(const Rpc::AuthStates::State& state, const SignIn::BrowserSignIn::Offer& browser = {});
    // A request of the user's is on its way: nothing to press meanwhile.
    void setBusy(bool busy);

signals:
    void submitRequested(QJsonObject fields);
    // Ask the source for the ways to sign in, again.
    void retryRequested();
    // Sign in in a browser window, or bring the one there is to the front.
    void browserRequested();

private:
    // What can be chosen, the best first: "browser", "code", "form".
    QStringList ways() const;
    void showWays(const QStringList& ways, const QString& selected);
    void refresh();
    void act();
    void showForm(const QList<AuthField>& fields);
    void clearForm();

    QString sourceId_;
    QString sourceName_;
    Rpc::AuthStates::State state_;
    SignIn::BrowserSignIn::Offer browser_;
    bool busy_ = false;
    QString chosen_; // by the user; empty until they do
    QString selected_; // in effect; empty with no way to sign in

    QLabel* errorLabel_ = nullptr;
    QWidget* waysRow_ = nullptr;
    QStringList shownWays_;
    QList<QPushButton*> wayButtons_;
    QLabel* recommendedLabel_ = nullptr;
    QLabel* messageLabel_ = nullptr;
    QLabel* codeLabel_ = nullptr; // or the command that installs a browser
    CopyButton* copyCodeButton_ = nullptr;
    QrCodeView* qrCode_ = nullptr;
    QWidget* formWidget_ = nullptr;
    QJsonArray shownFields_;
    QHash<QString, QLineEdit*> fieldEdits_;
    QHash<QString, QPlainTextEdit*> multilineFieldEdits_;
    QPushButton* actionButton_ = nullptr;
    CircularLoader* busyIndicator_ = nullptr;
};

} // namespace Ui
