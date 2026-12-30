#include "StyleSheet.h"

#include <QApplication>
#include <QPalette>

#include "Icons.h"
#include "Metrics.h"
#include "Radius.h"
#include "Spacing.h"
#include "Tokens.h"

namespace Theme {

namespace {

// RULE FOR EVERY BLOCK BELOW: never write a bare Qt widget-class selector
// (`QSlider { ... }`, `QDialog { ... }`, `QToolBar { ... }`, ...).
// Theme::applyGlobalStyleSheet() installs this stylesheet at the
// QApplication level, which applies process-wide to literally every
// QWidget with no subtree opt-out — including widgets built by native/
// system dialogs this app invokes but doesn't own (QFileDialog,
// QColorDialog, QPrintDialog, ...), which are expected to stay fully
// native-looking. A bare type selector matches those too if they happen
// to use the same Qt widget class internally (confirmed in practice:
// QFileDialog's file list is a QTreeView, its bookmark sidebar a
// QListView, its zoom control a QSlider — all types this app also styles
// for its own UI). Always scope instead, by:
//   - `#objectName` for one specific widget instance (e.g. #sidebarView,
//     #trackListView) — set via `widget->setObjectName(...)` at construction.
//   - `[property="value"]` for a named category of instances that should
//     share one look (e.g. `variant` on buttons, `themed` on dialogs/
//     progress bars) — set via `widget->setProperty(...)`.
// The one deliberate exception is QMenu (`panelsBlock()` below): every
// QMenu in the app, including ones Qt constructs internally like
// QLineEdit's context menu, is SUPPOSED to be themed — see
// Theme::CloudMusStyle's class doc for why that one needs to be universal.
//
// The equivalent rule for FONTS (QApplication::setFont() in main.cpp,
// which has no scoping mechanism at all, not even this one) is
// Theme::useSystemFont() (Typography.h) — call it on any native dialog
// instance this app constructs itself.

QString hex(const QColor& c) { return c.name(QColor::HexRgb); }

// hex(), or rgba() for a partly transparent color (Theme::glass()).
QString css(const QColor& c)
{
    if (c.alpha() == 255)
        return hex(c);
    return QStringLiteral("rgba(%1, %2, %3, %4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(c.alphaF(), 0, 'f', 3);
}

// With glass on, the main window itself paints the glass tint behind
// everything (Ui::MainWindow::paintEvent()); the chrome in it — sidebar, toolbar —
// is then transparent over it instead of painting its own, so the tint
// isn't stacked twice.
QString chromeBackground(const QColor& c) { return glassEnabled() ? QStringLiteral("transparent") : hex(c); }

QString buttonsBlock(const Palette& p)
{
    // QToolButton too (MainWindow's hamburger menu button) — same Icon
    // Button treatment as the QPushButton transport controls beside it.
    // Transparent at rest — background only appears on hover/press
    // (surface-300/400) — per the design system's Icon Button spec.
    // "play" (the accent-filled play/pause button) is the one
    // exception: it keeps a permanent accent fill, never transparent.
    //
    // Radius is each button's own exact half-dimension, not the
    // abstract Radius::full=999 token — matching the design system's
    // own QSS examples (e.g. "border-radius: 16px /* radius-full */"
    // for a 32px button), because Qt's style-sheet engine, unlike a
    // browser, does NOT clamp an oversized border-radius down to 50%:
    // a literal 999px radius silently fails to round the corners at
    // all under Fusion, rendering as its own small native corner
    // instead. "play" defaults to the 36px Icon Button radius (18) —
    // NowPlayingBar's accent-filled play/pause button is that size —
    // and #heroPlayButton below overrides it to 20 for HeroPanel's
    // bigger 40px one.
    //
    // "border: 0px solid transparent", not "border: none": Qt Style
    // Sheets only computes rounded corners against the *border* box, so
    // "none" (no border box at all) skips the radius math too.
    return QStringLiteral(R"(QPushButton[variant="icon"], QToolButton[variant="icon"] {
    background: transparent;
    border: 0px solid transparent;
    border-radius: %1px;
}
QPushButton[variant="icon"]:hover, QToolButton[variant="icon"]:hover { background: %2; }
QPushButton[variant="icon"]:pressed, QPushButton[variant="icon"]:checked,
QToolButton[variant="icon"]:pressed, QToolButton[variant="icon"]:checked { background: %3; }
QToolButton[variant="icon"]::menu-indicator { image: none; }
/* A QSS-styled QToolButton never asks the style for a focus rect, so its ring
   is a border. Safe as a plain :focus: tool buttons take Tab focus only, never
   a mouse click's, so this is keyboard-only like the ring on the others. */
QToolButton[variant="icon"]:focus { border: %8px solid %9; }
QPushButton[variant="icon"][filled="true"], QToolButton[variant="icon"][filled="true"] { background: %2; }
QPushButton[variant="icon"][filled="true"]:hover, QToolButton[variant="icon"][filled="true"]:hover { background: %3; }
QPushButton[variant="icon"][compact="true"], QToolButton[variant="icon"][compact="true"] { border-radius: 10px; }
/* Last of the icon rules so it wins over hover/pressed/checked/filled: a
   disabled button shows no highlight at all. */
QPushButton[variant="icon"]:disabled, QToolButton[variant="icon"]:disabled,
QPushButton[variant="icon"][filled="true"]:disabled, QToolButton[variant="icon"][filled="true"]:disabled {
    background: transparent;
}
QPushButton[variant="play"] {
    background: %4;
    border: 0px solid transparent;
    border-radius: %1px;
}
QPushButton[variant="play"]:hover { background: %5; }
QPushButton[variant="play"]:pressed { background: %6; }
QPushButton[variant="play"]:disabled { background: %3; }
#heroPlayButton { border-radius: %7px; })")
        .arg(QString::number(Metrics::iconButtonSize / 2), css(hoverFill(p.surface100)),
            css(selectedFill(p.surface100)), hex(p.accent), hex(p.accentHover), hex(p.accentPressed))
        .arg(QString::number(Metrics::playButtonSize / 2))
        .arg(QString::number(Metrics::focusRingWidth), hex(p.accent));
}

// The buttons over the introduction's generated background
// (Ui::IntroductionOverlay): white on it in either scheme.
QString introductionBlock()
{
    const Palette& p = palette(Mode::Dark);
    return QStringLiteral(R"(QPushButton[variant="aura"], QPushButton[variant="auraQuiet"] {
    background: rgba(255, 255, 255, 56);
    color: white;
    border: 0px solid transparent;
    border-radius: %1px;
    padding: %2px %3px;
}
QPushButton[variant="aura"]:hover { background: rgba(255, 255, 255, 82); }
QPushButton[variant="aura"]:pressed { background: rgba(255, 255, 255, 107); }
QPushButton[variant="aura"][accent="true"] { background: %4; color: %7; }
QPushButton[variant="aura"][accent="true"]:hover { background: %5; }
QPushButton[variant="aura"][accent="true"]:pressed { background: %6; }
QPushButton[variant="auraQuiet"] { background: transparent; }
QPushButton[variant="auraQuiet"]:hover { background: rgba(255, 255, 255, 36); }
QPushButton[variant="auraQuiet"]:pressed { background: rgba(255, 255, 255, 56); })")
        .arg(QString::number(Radius::md), QString::number(Spacing::space3), QString::number(Spacing::space4),
            hex(p.accent), hex(p.accentHover), hex(p.accentPressed), hex(p.onAccent));
}

QString textButtonsBlock(const Palette& p)
{
    // "border: 0px solid transparent", not "border: none": see the comment in
    // buttonsBlock() explaining why "none" skips the radius math.
    return QStringLiteral(R"(QPushButton[variant="primary"] {
    background: %1;
    color: %2;
    border: 0px solid transparent;
    border-radius: %3px;
    padding: %4px %5px;
}
QPushButton[variant="primary"]:hover { background: %6; }
QPushButton[variant="primary"]:pressed { background: %7; }
QPushButton[variant="primary"]:disabled { background: %11; color: %13; }
QPushButton[variant="secondary"] {
    background: %8;
    color: %9;
    border: 1px solid %10;
    border-radius: %3px;
    padding: %4px %5px;
}
/* Icon-only: equal padding on all sides, so with no text the button is square. */
QPushButton[variant="secondary"][iconOnly="true"] { padding: %4px; }
QPushButton[variant="secondary"]:hover { background: %11; }
QPushButton[variant="secondary"]:disabled { background: %8; color: %13; }
/* A choice among a few: a pill, the chosen one filled. The radius is under half
   the height, see buttonsBlock(). */
QPushButton[variant="chip"] {
    background: %11;
    color: %9;
    border: 0px solid transparent;
    border-radius: 12px;
    padding: %4px %14px;
}
QPushButton[variant="chip"]:hover { background: %15; }
QPushButton[variant="chip"]:checked { background: %1; color: %2; }
/* A filter that is on at rest: calm, so that two or three of them don't pull
   the eye off the results. On is a filled neutral pill; off is an outline with
   dimmed text. The ring is a border, as a QSS-styled button asks the style for
   no focus rect; the padding gives up what the thicker border takes. */
QPushButton[variant="filterChip"] {
    background: %11;
    color: %9;
    border: 1px solid %11;
    border-radius: 12px;
    padding: %4px %14px;
}
QPushButton[variant="filterChip"]:hover { background: %15; border-color: %15; }
QPushButton[variant="filterChip"]:!checked { background: transparent; color: %13; border-color: %10; }
QPushButton[variant="filterChip"]:!checked:hover { background: %8; color: %12; border-color: %12; }
QPushButton[variant="filterChip"]:focus {
    border: %16px solid %1;
    padding: %17px %18px;
}
QPushButton[variant="tab"] {
    background: transparent;
    color: %12;
    border: 0px solid transparent;
    border-bottom: 2px solid transparent;
    padding: %4px 0px;
}
QPushButton[variant="tab"]:hover { color: %9; }
QPushButton[variant="tab"]:checked { color: %9; border-bottom: 2px solid %1; })")
        // Compact vertical padding (space1): dialog buttons were reading
        // oversized next to the 13px text they carry.
        .arg(hex(p.accent), hex(p.onAccent), QString::number(Radius::sm), QString::number(Spacing::space1),
            QString::number(Spacing::space4), hex(p.accentHover), hex(p.accentPressed), hex(p.surface200), hex(p.ink))
        .arg(hex(p.border), hex(p.surface300), hex(p.inkSecondary), hex(p.inkTertiary), QString::number(Spacing::space3),
            hex(p.surface400))
        .arg(QString::number(Metrics::focusRingWidth), QString::number(Spacing::space1 + 1 - Metrics::focusRingWidth),
            QString::number(Spacing::space3 + 1 - Metrics::focusRingWidth));
}

// A label outside any dialog that isn't the main text of its page.
QString labelsBlock(const Palette& p)
{
    return QStringLiteral("QLabel[secondary=\"true\"] { color: %1; }").arg(hex(p.inkSecondary));
}

QString toolBarBlock(const Palette& p)
{
    // Fusion paints QToolBar with its own native panel/gradient by default
    // (a visibly different shade from the surface-100 panels around it,
    // unlike Breeze, which happened to blend it in) — pin it to the same
    // panel-background token as everything else, flat, no separator/
    // handle bevel, so the bottom transport bar reads as part of the
    // window chrome instead of a distinct native toolbar. A hairline
    // border-top (design system's `border` token) is the one exception —
    // it's what visually separates the transport bar from the content
    // above it in the design mockup.
    return QStringLiteral(R"(QToolBar#transportToolBar {
    background: %1;
    border: none;
    border-top: 1px solid %2;
    spacing: 0px;
}
QToolBar#transportToolBar::separator { background: transparent; width: 0px; height: 0px; }
QToolBar#transportToolBar::handle { width: 0px; height: 0px; })")
        .arg(chromeBackground(p.surface100), hex(p.border));
}

QString panelsBlock(const Palette& p)
{
    // Background/border/radius are NOT set here:
    // Theme::CloudMusStyle now paints QMenu's whole
    // panel (PE_PanelMenu) with genuine rounding —
    // a plain QSS border-radius only draws a rounded
    // shape inside a still-rectangular opaque window
    // (confirmed in practice), it doesn't actually
    // mask the widget. The hovered item's fill is
    // CloudMusStyle's too (see its drawControl()).
    //
    // "border: 0px solid transparent", not "border: none" — see
    // buttonsBlock()'s comment on why not "none".
    return QStringLiteral(R"(#toastLabel {
    background: %1;
    color: %2;
    border: 0px solid transparent;
    border-radius: %3px;
    padding: %4px %5px;
}
QMenu { color: %2; }
/* The color above reaches every item, the ones that can't be chosen too. A
   color alone leaves the painting to Theme::CloudMusStyle. */
QMenu::item:disabled { color: %8; }
QMenu QCheckBox, QMenu QRadioButton { color: %2; spacing: %4px; }
QMenu QCheckBox:disabled, QMenu QRadioButton:disabled { color: %8; }
#transportSeparator { color: %6; }
#secondaryLabel { color: %7; }
#sectionLabel { color: %8; })")
        .arg(hex(p.surface400), hex(p.ink), QString::number(Radius::sm), QString::number(Spacing::space2),
            QString::number(Spacing::space3))
        .arg(hex(p.border), hex(p.inkSecondary), hex(p.inkTertiary));
}

// Scoped to [themed="true"] (the busyIndicator_ instances and the cache
// meter opt in via setProperty), not a bare QProgressBar type selector — see
// this file's top-of-namespace rule comment.
//
// A meter's radius is its exact half-height, for the same reason as the
// buttons' in buttonsBlock(): QSS doesn't clamp an oversized radius.
QString progressBarBlock(const Palette& p)
{
    return QStringLiteral(R"(QProgressBar[themed="true"] {
    background: %1;
    border: none;
}
QProgressBar[themed="true"]::chunk { background: %2; }
QProgressBar[themed="true"][nearlyFull="true"]::chunk { background: %3; }
QProgressBar[themed="true"][level="true"]::chunk { background: %5; }
QProgressBar[themed="true"][meter="true"],
QProgressBar[themed="true"][meter="true"]::chunk { border-radius: %4px; })")
        .arg(hex(p.surface300), hex(p.accent), hex(p.danger))
        .arg(QString::number(Metrics::meterHeight / 2), hex(p.inkSecondary));
}

QString sidebarTreeBlock(const Palette& p)
{
    // Scoped to #sidebarView, NOT a bare QTreeView type selector — a
    // QFileDialog's detail-view file listing is a QTreeView too, and a
    // bare-type rule here was painting its background the same as our own
    // sidebar, inside a dialog meant to stay fully native.
    //
    // NavItemDelegate::paint() already fully draws the selected row's
    // background/text itself, but Fusion separately paints its own
    // native "current item" indicator using QPalette::Highlight/
    // HighlightedText, which QSS never touched — left at its default,
    // that renders as a stray blue sliver over our surface-400 fill.
    // selection-background-color/selection-color map straight onto
    // those two palette roles. The row's highlight is one translucent fill
    // painted by Ui::SidebarTreeView::drawRow(), so Qt's own must paint
    // nothing — a second translucent layer would double up.
    //
    // No ::branch rules: the chevrons rotate as a row opens and closes,
    // which a static image can't do — Theme::CloudMusStyle paints them.
    return QStringLiteral(R"(QTreeView#sidebarView {
    background: %1;
    border: none;
    outline: 0;
    selection-background-color: %2;
    selection-color: %3;
})")
        .arg(chromeBackground(p.surface100), QStringLiteral("transparent"), hex(p.accent));
}

// trackListView_ is otherwise fully unstyled (TrackRowDelegate self-paints
// every row, but the QListView's own background behind/around them was
// never touched) — left at Qt's default Fusion palette background, a
// light gray visibly mismatched against the rest of this dark-themed
// app. surface0 per the design mockup (pixel-sampled directly — the main
// content area and this list are both #14100D, while the sidebar/toolbar
// chrome is the lighter #1C1714 = surface100).
//
// Scoped to #trackListView, NOT a bare QListView type selector — same
// "a native dialog uses this widget type too" reasoning as
// sidebarTreeBlock()'s #sidebarView scoping (QFileDialog's bookmark
// sidebar is a QListView).
QString trackListBlock(const Palette& p)
{
    // With glass: a light layer of the content tone over the window's
    // chrome-toned glass, so the list still reads a step darker without
    // shading it as much as the chrome.
    QColor background = p.surface0;
    if (glassEnabled())
        background.setAlphaF(kContentGlassLayer);
    return QStringLiteral(R"(QListView#trackListView { background: %1; border: none; outline: 0; })")
        .arg(css(background));
}

// Covers QLineEdit (and the multi-line QTextEdit/QPlainTextEdit, a text
// browser included — their inner margin is the document's) app-wide by widget TYPE (so any future one — dialog or
// not — gets the design system's look for free). QCheckBox is scoped to
// themed dialogs: in menus its indicator is drawn by Theme::CloudMusStyle
// instead, which a matching ::indicator rule here would override. The dialog
// window background itself is scoped to `QDialog[themed="true"]`, NOT
// a bare `QDialog` selector: QDialog is also the base class of QFileDialog
// (and QColorDialog/QFontDialog/etc.), so a bare-type rule was bleeding
// into the native folder picker — half-restyled (our dark background) but
// still built from dozens of native-icon-laden widgets we don't own and
// don't want to reskin. `themed` is the same "opt in via a dynamic
// property" convention buttons already use for `variant` — every CUSTOM
// app dialog (Ui::SettingsDialog, Ui::AboutDialog, and any future one)
// calls `setProperty("themed", true)` in its constructor; native/system
// dialogs never set it and stay fully native as intended.
// The controls in one (checkboxes, combo and spin boxes, hints) go by
// `themedControls`, which a popup panel that has some sets as well.
//
// surface100 (the same "chrome" tone as the toolbar/sidebar) for the
// dialog's own window background: a utility window like Settings/About
// reads closer to the app's chrome than to main content (surface0).
// Fields/checkbox sit one tone up at surface200, the same "raised
// control" treatment the secondary button variant already uses.
QString dialogsBlock(const Palette& p)
{
    const QString checkIcon = iconAssetPath(QStringLiteral("check"), IconColor::OnAccent, 12);
    const QString disabledCheckIcon = iconAssetPath(QStringLiteral("check"), IconColor::InkTertiary, 12);

    return QStringLiteral(R"(QDialog[themed="true"] { background: %1; color: %2; }
QLineEdit, QTextEdit, QPlainTextEdit {
    background: %3;
    border: 1px solid %4;
    border-radius: %5px;
    color: %2;
    selection-background-color: %8;
    selection-color: %9;
}
QLineEdit { padding: %6px %7px; }
QLineEdit:focus, QTextEdit:focus, QPlainTextEdit:focus { border: 1px solid %8; }
QLineEdit[variant="filter"] { padding: %7px %7px; border-radius: %12px; }
/* A field that can't be used sinks back into the surface under it. */
QLineEdit:disabled, QTextEdit:disabled, QPlainTextEdit:disabled { background: %1; color: %13; }
*[themedControls="true"] QCheckBox { spacing: %7px; color: %2; }
*[themedControls="true"] QCheckBox::indicator {
    width: 16px; height: 16px;
    border-radius: %5px;
    border: 1px solid %10;
    background: %3;
}
*[themedControls="true"] QCheckBox::indicator:hover { border-color: %8; }
*[themedControls="true"] QCheckBox::indicator:checked {
    background: %8;
    border-color: %8;
    image: url("%11");
}
/* Last of the check box rules so they win over hover/checked: no accent on a
   box that can't be toggled. */
*[themedControls="true"] QCheckBox:disabled { color: %13; }
*[themedControls="true"] QCheckBox::indicator:disabled { background: %1; border-color: %4; }
*[themedControls="true"] QCheckBox::indicator:checked:disabled {
    background: %14;
    border-color: %4;
    image: url("%15");
})")
        .arg(hex(p.surface100), hex(p.ink), hex(p.surface200), hex(p.border), QString::number(Radius::sm),
            QString::number(Spacing::space1), QString::number(Spacing::space2), hex(p.accent), hex(p.onAccent))
        .arg(hex(p.borderStrong), checkIcon, QString::number(Radius::md), hex(p.inkTertiary), hex(p.surface300),
            disabledCheckIcon);
}

// Ui::SettingsDialog: its sidebar sits on the dialog's own chrome tone
// (surface100, like the main window's sidebar) and the scrolling column of
// settings on the content tone (surface0, like the track list) — the same
// split as the main window. Scoped by objectName for the same reason as
// #sidebarView/#trackListView. The About dialog's person cards
// (#personCard) are raised a tone, as a settings card is outlined.
QString settingsBlock(const Palette& p)
{
    return QStringLiteral(R"(QListView#settingsSidebar {
    background: %1;
    border: none;
    outline: 0;
    padding-top: %4px;
    selection-background-color: %2;
    selection-color: %3;
}
QScrollArea#settingsPages { background: %5; border: none; }
QFrame#settingsSubCard { border: 1px solid %6; border-radius: %7px; }
QFrame#personCard { background: %8; border: 1px solid %6; border-radius: %7px; })")
        .arg(hex(p.surface100), css(selectedFill(p.surface100)), hex(p.accent), QString::number(Spacing::space2),
            hex(p.surface0), hex(p.border), QString::number(Radius::md), hex(p.surface200));
}

// Drop-down lists and number fields in themed dialogs, in the same
// raised-field look as QLineEdit (dialogsBlock()); a number field's
// stepper is two flat chevrons stacked at its right edge.
// combobox-popup: 0 opens the list below the field like a menu, instead
// of Fusion's list centered over the current item. The ::item rules only
// take effect with a QStyledItemDelegate set on the combo — its default
// delegate ignores QSS.
QString comboBoxBlock(const Palette& p)
{
    const QString arrow = iconAssetPath(QStringLiteral("expand_more"), IconColor::InkSecondary, 16);
    const QString stepUp = iconAssetPath(QStringLiteral("expand_less"), IconColor::InkSecondary, 12);
    const QString stepDown = iconAssetPath(QStringLiteral("expand_more"), IconColor::InkSecondary, 12);
    const QString disabledArrow = iconAssetPath(QStringLiteral("expand_more"), IconColor::Disabled, 16);
    const QString disabledStepUp = iconAssetPath(QStringLiteral("expand_less"), IconColor::Disabled, 12);
    const QString disabledStepDown = iconAssetPath(QStringLiteral("expand_more"), IconColor::Disabled, 12);

    return QStringLiteral(R"(*[themedControls="true"] QComboBox {
    background: %1;
    border: 1px solid %2;
    border-radius: %3px;
    padding: %4px %5px;
    color: %6;
    combobox-popup: 0;
}
*[themedControls="true"] QComboBox:hover { border-color: %7; }
*[themedControls="true"] QComboBox:focus, *[themedControls="true"] QComboBox:on { border-color: %8; }
*[themedControls="true"] QComboBox::drop-down {
    subcontrol-origin: padding;
    subcontrol-position: center right;
    width: 24px;
    border: none;
}
*[themedControls="true"] QComboBox::down-arrow { image: url("%9"); width: 16px; height: 16px; }
*[themedControls="true"] QComboBox QAbstractItemView {
    background: %1;
    border: 1px solid %2;
    color: %6;
    outline: 0;
    padding: %4px;
}
*[themedControls="true"] QComboBox QAbstractItemView::item {
    min-height: 28px;
    padding: 0px %5px;
    border-radius: %3px;
}
*[themedControls="true"] QComboBox QAbstractItemView::item:hover { background: %10; }
*[themedControls="true"] QComboBox QAbstractItemView::item:selected { background: %11; color: %8; }
*[themedControls="true"] QLabel[hint="true"] { color: %12; }
*[themedControls="true"] QLabel[error="true"] { color: %8; }
*[themedControls="true"] QAbstractSpinBox {
    background: %1;
    border: 1px solid %2;
    border-radius: %3px;
    padding: %4px %5px;
    padding-right: 24px;
    color: %6;
}
*[themedControls="true"] QAbstractSpinBox:hover { border-color: %7; }
*[themedControls="true"] QAbstractSpinBox:focus { border-color: %8; }
*[themedControls="true"] QAbstractSpinBox::up-button, *[themedControls="true"] QAbstractSpinBox::down-button {
    subcontrol-origin: border;
    width: 20px;
    margin-right: 1px;
    border: none;
    background: transparent;
}
*[themedControls="true"] QAbstractSpinBox::up-button {
    subcontrol-position: top right;
    margin-top: 1px;
    border-top-right-radius: %3px;
}
*[themedControls="true"] QAbstractSpinBox::down-button {
    subcontrol-position: bottom right;
    margin-bottom: 1px;
    border-bottom-right-radius: %3px;
}
*[themedControls="true"] QAbstractSpinBox::up-button:hover, *[themedControls="true"] QAbstractSpinBox::down-button:hover {
    background: %10;
}
*[themedControls="true"] QAbstractSpinBox::up-button:pressed,
*[themedControls="true"] QAbstractSpinBox::down-button:pressed { background: %11; }
*[themedControls="true"] QAbstractSpinBox::up-arrow { image: url("%13"); width: 12px; height: 12px; }
*[themedControls="true"] QAbstractSpinBox::down-arrow { image: url("%14"); width: 12px; height: 12px; }
/* Disabled, after everything they override: the same sunken field as a
   disabled QLineEdit (dialogsBlock()), fainter arrows, and no hover. A spin
   box's arrow is also "off" at the end of its range. */
*[themedControls="true"] QComboBox:disabled, *[themedControls="true"] QAbstractSpinBox:disabled {
    background: %15;
    border-color: %2;
    color: %16;
}
*[themedControls="true"] QComboBox::down-arrow:disabled { image: url("%17"); }
*[themedControls="true"] QAbstractSpinBox::up-arrow:disabled, *[themedControls="true"] QAbstractSpinBox::up-arrow:off {
    image: url("%18");
}
*[themedControls="true"] QAbstractSpinBox::down-arrow:disabled,
*[themedControls="true"] QAbstractSpinBox::down-arrow:off { image: url("%19"); }
*[themedControls="true"] QAbstractSpinBox::up-button:disabled, *[themedControls="true"] QAbstractSpinBox::up-button:off,
*[themedControls="true"] QAbstractSpinBox::down-button:disabled,
*[themedControls="true"] QAbstractSpinBox::down-button:off { background: transparent; }
*[themedControls="true"] QLabel[hint="true"]:disabled, *[themedControls="true"] QLabel[error="true"]:disabled {
    color: %16;
})")
        .arg(hex(p.surface200), hex(p.border), QString::number(Radius::sm), QString::number(Spacing::space1),
            QString::number(Spacing::space2), hex(p.ink), hex(p.borderStrong), hex(p.accent), arrow)
        .arg(hex(p.surface300), hex(p.surface400), hex(p.inkSecondary), stepUp, stepDown)
        .arg(hex(p.surface100), hex(p.inkTertiary), disabledArrow, disabledStepUp, disabledStepDown);
}

} // namespace

QString buildStyleSheet(Mode mode)
{
    const Palette& p = palette(mode);
    // No scrollbar QSS block anymore: the app's only two scrollable views
    // (sidebarView_, trackListView_) both use Ui::OverlayScrollBar, which
    // hides the real QScrollBar entirely and paints its own floating
    // handle — a QSS rule for QScrollBar would never be reached.
    return buttonsBlock(p) + textButtonsBlock(p) + introductionBlock() + toolBarBlock(p) + panelsBlock(p)
        + progressBarBlock(p) + sidebarTreeBlock(p) + trackListBlock(p) + dialogsBlock(p) + settingsBlock(p)
        + comboBoxBlock(p) + labelsBlock(p);
}

// For whatever the stylesheet leaves to QPalette (text selection,
// placeholders, disabled text, widgets painting with palette() roles):
// otherwise that's the desktop's palette, which is the wrong one when the
// user picked the other scheme (setModeOverride()).
QPalette buildPalette(Mode mode)
{
    const Palette& p = palette(mode);
    QPalette result;
    result.setColor(QPalette::Window, p.surface0);
    result.setColor(QPalette::WindowText, p.ink);
    result.setColor(QPalette::Base, p.surface100);
    result.setColor(QPalette::AlternateBase, p.surface200);
    result.setColor(QPalette::Text, p.ink);
    result.setColor(QPalette::Button, p.surface200);
    result.setColor(QPalette::ButtonText, p.ink);
    result.setColor(QPalette::BrightText, p.onAccent);
    result.setColor(QPalette::ToolTipBase, p.surfaceRaised);
    result.setColor(QPalette::ToolTipText, p.ink);
    result.setColor(QPalette::PlaceholderText, p.inkTertiary);
    result.setColor(QPalette::Highlight, p.accent);
    result.setColor(QPalette::HighlightedText, p.onAccent);
    result.setColor(QPalette::Link, p.accent);
    result.setColor(QPalette::LinkVisited, p.accentPressed);
    result.setColor(QPalette::Light, p.surface400);
    result.setColor(QPalette::Midlight, p.surface300);
    result.setColor(QPalette::Mid, p.borderStrong);
    result.setColor(QPalette::Dark, p.border);
    for (const QPalette::ColorRole role : { QPalette::WindowText, QPalette::Text, QPalette::ButtonText })
        result.setColor(QPalette::Disabled, role, p.inkTertiary);
    return result;
}

void applyGlobalStyleSheet(QApplication& app)
{
    const auto apply = [&app]() {
        QApplication::setPalette(buildPalette(currentMode()));
        app.setStyleSheet(buildStyleSheet(currentMode()));
    };
    apply();
    QObject::connect(&notifier(), &Notifier::changed, &app, apply);
}

} // namespace Theme
