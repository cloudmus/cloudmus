#include "Settings/InterfacePage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QGuiApplication>
#include <QLabel>
#include <QStyleHints>
#include <QVBoxLayout>

#include "Languages.h"
#include "Settings.h"
#include "Settings/PageWidgets.h"
#include "Snow.h"
#include "Spacing.h"
#include "ThemeCrossfade.h"
#include "Tokens.h"
#include "WindowGlass.h"

namespace Ui::Settings {

InterfacePage::InterfacePage(Config::Settings& settings, QObject* parent)
    : Page(parent)
    , settings_(settings)
{
}

QString InterfacePage::title() const { return tr("Interface"); }

QWidget* InterfacePage::createWidget(QWidget* parent)
{
    auto* widget = new QWidget(parent);
    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space2);

    using ColorScheme = Config::Settings::ColorScheme;
    colorSchemeCombo_ = addComboRow(layout, widget, tr("Theme"));
    colorSchemeCombo_->addItem(tr("Auto"), int(ColorScheme::System));
    colorSchemeCombo_->addItem(tr("Light"), int(ColorScheme::Light));
    colorSchemeCombo_->addItem(tr("Dark"), int(ColorScheme::Dark));
    colorSchemeCombo_->setCurrentIndex(colorSchemeCombo_->findData(int(settings_.colorScheme())));
    connect(colorSchemeCombo_, &QComboBox::currentIndexChanged, this, &Page::dirtyChanged);

    languageCombo_ = addComboRow(layout, widget, tr("Language"));
    languageCombo_->addItem(tr("Auto"), QString());
    // Each in its own language, so one can be found whatever is shown now.
    for (const I18n::Language& language : I18n::supportedLanguages())
        languageCombo_->addItem(language.nativeName, language.code);
    languageCombo_->setCurrentIndex(languageCombo_->findData(settings_.language()));
    connect(languageCombo_, &QComboBox::currentIndexChanged, this, &Page::dirtyChanged);

    layout->addSpacing(Theme::Spacing::space3);
    trackNotificationsCheck_
        = makeCheck(this, widget, tr("Show a notification when the track changes"), settings_.trackNotifications());
    layout->addWidget(trackNotificationsCheck_);

    // Out of season it would be a riddle, and there's nothing to switch.
    holidayCheck_ = makeCheck(this, widget, tr("Holiday mood"), settings_.holidayMood());
    holidayCheck_->setObjectName(QStringLiteral("holidayMood"));
    holidayCheck_->setVisible(Holiday::Snow::inSeason());
    layout->addWidget(holidayCheck_);

    glassCheck_ = makeCheck(this, widget, tr("Glass background: blur what's behind the window"), glassWanted());
    // Where the app can't ask for the blur itself, the window can still be
    // made see-through for a desktop extension to blur — said so, since
    // without one it's just see-through. Where it can't be translucent at
    // all, the window stays opaque whatever this says.
    using Integration::WindowGlass::Support;
    const Support glassSupport = Integration::WindowGlass::support();
    glassCheck_->setEnabled(glassSupport != Support::None);
    auto* glassHint = makeHint(widget);
    glassHint->setWordWrap(true);
    if (glassSupport == Support::SeeThrough)
        glassHint->setText(tr("For blur on GNOME, add \"cloudmus-qt\" to the Blur my Shell extension's applications."));
    else
        glassHint->setText(tr("Not supported by this desktop."));
    glassHint->setVisible(glassSupport != Support::Blur);
    layout->addWidget(glassCheck_);
    layout->addWidget(glassHint);
    return widget;
}

bool InterfacePage::glassWanted() const { return Theme::glassWanted(settings_.glassBackground()); }

bool InterfacePage::isDirty() const
{
    return colorSchemeCombo_
        && (colorSchemeCombo_->currentData().toInt() != int(settings_.colorScheme())
            || languageCombo_->currentData().toString() != settings_.language()
            || trackNotificationsCheck_->isChecked() != settings_.trackNotifications()
            || holidayCheck_->isChecked() != settings_.holidayMood() || glassCheck_->isChecked() != glassWanted());
}

Rpc::Task<bool> InterfacePage::apply()
{
    if (!colorSchemeCombo_)
        co_return true;
    const auto scheme = Config::Settings::ColorScheme(colorSchemeCombo_->currentData().toInt());
    if (scheme != settings_.colorScheme()) {
        settings_.setColorScheme(scheme);
        crossfadeThemeChange([scheme]() { applyColorScheme(scheme); });
    }
    // Only stored: the language is switched once the Settings window
    // closes — see Ui::MainWindow::showSettingsDialog().
    settings_.setLanguage(languageCombo_->currentData().toString());
    if (trackNotificationsCheck_->isChecked() != settings_.trackNotifications())
        settings_.setTrackNotifications(trackNotificationsCheck_->isChecked());
    // Only stored, as the language is.
    if (holidayCheck_->isChecked() != settings_.holidayMood())
        settings_.setHolidayMood(holidayCheck_->isChecked());
    // Stored only once the user goes against the default, so an untouched
    // setting keeps following the desktop's light/dark scheme.
    if (glassCheck_->isChecked() != glassWanted())
        settings_.setGlassBackground(glassCheck_->isChecked());
    co_return true;
}

void InterfacePage::applyColorScheme(Config::Settings::ColorScheme scheme)
{
    using ColorScheme = Config::Settings::ColorScheme;
    if (scheme == ColorScheme::System)
        Theme::setModeOverride(std::nullopt);
    else
        Theme::setModeOverride(scheme == ColorScheme::Dark ? Theme::Mode::Dark : Theme::Mode::Light);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    // Windows draws the title bar light or dark after Qt's color scheme,
    // which otherwise follows the system's — a white title bar over a dark
    // app. Setting it recolors every window's frame, open ones included.
    // On macOS it's the app's appearance: the title bar and the glass's
    // blur material (WindowGlassMac.mm) go by it. Not elsewhere: there the
    // scheme is also what Qt's platform theme and the desktop's decorations
    // go by, and those already look right.
    QGuiApplication::styleHints()->setColorScheme(scheme == ColorScheme::System ? Qt::ColorScheme::Unknown
            : scheme == ColorScheme::Dark                                       ? Qt::ColorScheme::Dark
                                                                                : Qt::ColorScheme::Light);
#endif
}

} // namespace Ui::Settings
