#include "Settings/PrivacyPage.h"

#include <QCheckBox>
#include <QVBoxLayout>

#include "Analytics.h"
#include "Settings.h"
#include "Settings/PageWidgets.h"
#include "Spacing.h"

namespace Ui::Settings {

PrivacyPage::PrivacyPage(Config::Settings& settings, App::Analytics& analytics, QObject* parent)
    : Page(parent)
    , settings_(settings)
    , analytics_(analytics)
{
}

QString PrivacyPage::title() const { return tr("Privacy"); }

QWidget* PrivacyPage::createWidget(QWidget* parent)
{
    auto* widget = new QWidget(parent);
    analyticsCheck_
        = makeCheck(this, widget, tr("Send usage statistics to Google Analytics"), settings_.analyticsEnabled());
    crashReportsCheck_
        = makeCheck(this, widget, tr("Send crash reports to Sentry"), settings_.crashReportsEnabled());
    // Sentry is started once, at launch.
    crashReportsCheck_->setToolTip(tr("Applies after the app restarts."));

    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space2);
    layout->addWidget(analyticsCheck_);
    layout->addWidget(crashReportsCheck_);
    return widget;
}

bool PrivacyPage::isDirty() const
{
    return analyticsCheck_
        && (analyticsCheck_->isChecked() != settings_.analyticsEnabled()
            || crashReportsCheck_->isChecked() != settings_.crashReportsEnabled());
}

Rpc::Task<bool> PrivacyPage::apply()
{
    if (!analyticsCheck_)
        co_return true;
    if (analyticsCheck_->isChecked() != settings_.analyticsEnabled())
        analytics_.setEnabled(analyticsCheck_->isChecked());
    if (crashReportsCheck_->isChecked() != settings_.crashReportsEnabled())
        settings_.setCrashReportsEnabled(crashReportsCheck_->isChecked());
    co_return true;
}

} // namespace Ui::Settings
