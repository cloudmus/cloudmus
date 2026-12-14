#pragma once

#include <QList>
#include <QPointer>

#include "Settings.h"
#include "Settings/Page.h"

class QVBoxLayout;

namespace ViewModel {
class SourceSettings;
}

namespace Ui {
class ToastNotifier;
}

namespace Ui::Settings {

class ProxyEditor;
struct RestartRequests;

// The user's list of named proxies (HTTP or SOCKS5), which each source's
// page then picks from — some services are only reachable through one.
// Saving restarts the running sources whose proxy changed or went away.
class NetworkPage : public Page {
    Q_OBJECT

public:
    // savesAsYouType: the dialog applies on its own, so a proxy still being
    // filled in is left for later rather than refused.
    NetworkPage(Config::Settings& settings, ViewModel::SourceSettings& sourceSettings, ToastNotifier& toasts,
        RestartRequests& restarts, bool savesAsYouType, QObject* parent = nullptr);

    QString id() const override { return QStringLiteral("network"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("public"); }
    int estimatedHeight() const override { return 120 + 190 * int(settings_.proxies().size()); }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

    // The list as currently edited — saved or not yet. Before
    // createWidget(), the saved one.
    QList<Config::ProxyConfig> draft() const;
    // What of it can be saved: a proxy without a host is left out if new,
    // and stays as saved otherwise.
    QList<Config::ProxyConfig> saveable() const;

signals:
    // Any edit, addition or removal: the sources' pages keep their
    // Connection choices in step with the list being edited.
    void draftChanged();

private:
    ProxyEditor* addEditor(const Config::ProxyConfig& proxy);

    Config::Settings& settings_;
    ViewModel::SourceSettings& sourceSettings_;
    ToastNotifier& toasts_;
    RestartRequests& restarts_;
    const bool savesAsYouType_;

    QPointer<QWidget> widget_;
    QVBoxLayout* editorsLayout_ = nullptr;
    QList<ProxyEditor*> editors_;
};

} // namespace Ui::Settings
