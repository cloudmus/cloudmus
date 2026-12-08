#include "AuthCard.h"

#include <QElapsedTimer>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "CopyButton.h"
#include "FlowLayout.h"
#include "FrameClock.h"
#include "Icons.h"
#include "Metrics.h"
#include "MiniHtml.h"
#include "OverlayScrollBar.h"
#include "PasswordReveal.h"
#include "QrCodeView.h"
#include "SmoothScroller.h"
#include "Spacing.h"
#include "TabOrder.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {
namespace {
class BusySpinner : public QWidget {
public:
    explicit BusySpinner(QWidget* parent)
        : QWidget(parent)
        , ticker_(this)
    {
        // A square glyph beside the action button.
        setFixedSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize);
        connect(&ticker_, &AmbientTicker::frame, this, qOverload<>(&QWidget::update));
    }

protected:
    void showEvent(QShowEvent* event) override
    {
        QWidget::showEvent(event);
        clock_.start();
        ticker_.start();
    }
    void hideEvent(QHideEvent* event) override
    {
        ticker_.stop();
        QWidget::hideEvent(event);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        QPen pen(Theme::palette().accent, 2);
        pen.setCapStyle(Qt::RoundCap);
        painter.setPen(pen);
        painter.drawArc(
            QRectF(rect()).adjusted(2, 2, -2, -2), 90 * 16 - int(clock_.elapsed() % 900 * 360 * 16 / 900), -270 * 16);
    }

private:
    AmbientTicker ticker_;
    QElapsedTimer clock_;
};
} // namespace

namespace {

const QString kBrowser = QStringLiteral("browser");
const QString kCode = QStringLiteral("code");
const QString kForm = QStringLiteral("form");
constexpr int kMultilineFieldMinHeight = 140;

QLabel* makeText(QWidget* parent, Theme::TextStyle style)
{
    auto* label = new QLabel(parent);
    label->setFont(Theme::font(style));
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    label->hide();
    return label;
}

QPushButton* makeButton(QWidget* parent, const char* variant, const char* name)
{
    auto* button = new QPushButton(parent);
    button->setObjectName(QLatin1String(name));
    button->setProperty("variant", variant);
    button->setFont(Theme::font(Theme::TextStyle::Button));
    button->hide();
    return button;
}

void setInk(QWidget* widget, const QColor& color)
{
    QPalette palette = widget->palette();
    palette.setColor(QPalette::WindowText, color);
    widget->setPalette(palette);
}

void showText(QLabel* label, const QString& text)
{
    label->setText(text);
    label->setVisible(!text.isEmpty());
}

} // namespace

AuthCard::AuthCard(QWidget* parent)
    : Card(parent)
{
    auto* heading = makeText(this, Theme::TextStyle::Title);
    heading->setText(tr("Sign in to see the playlists"));
    heading->show();
    errorLabel_ = makeText(this, Theme::TextStyle::Body);
    errorLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    waysRow_ = new QWidget(this);
    auto* ways = new FlowLayout(waysRow_);
    ways->setSpacing(Theme::Spacing::space2);
    waysRow_->hide();
    recommendedLabel_ = makeText(this, Theme::TextStyle::Caption);
    recommendedLabel_->setText(tr("★ Recommended for this device"));

    messageLabel_ = makeText(this, Theme::TextStyle::Body);
    messageLabel_->setTextInteractionFlags(Qt::TextBrowserInteraction | Qt::TextSelectableByMouse);
    messageLabel_->setOpenExternalLinks(true);

    codeLabel_ = new QLabel(this);
    codeLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    codeLabel_->hide();

    copyCodeButton_ = new CopyButton(this);
    copyCodeButton_->setSource([this]() { return codeLabel_->text(); });
    copyCodeButton_->hide();

    auto* codeRow = new QHBoxLayout;
    codeRow->setSpacing(Theme::Spacing::space2);
    codeRow->addWidget(codeLabel_);
    codeRow->addWidget(copyCodeButton_);
    codeRow->addStretch(1);

    formWidget_ = new QWidget(this);
    auto* formLayout = new QVBoxLayout(formWidget_);
    formLayout->setContentsMargins(0, 0, 0, 0);
    formLayout->setSpacing(Theme::Spacing::space2);
    formWidget_->hide();

    actionButton_ = makeButton(this, "primary", "signInAction");
    connect(actionButton_, &QPushButton::clicked, this, &AuthCard::act);

    busyIndicator_ = new BusySpinner(this);
    busyIndicator_->hide();
    auto* buttonRow = new QHBoxLayout;
    buttonRow->setSpacing(Theme::Spacing::space2);
    buttonRow->addWidget(actionButton_);
    buttonRow->addWidget(busyIndicator_);
    buttonRow->addStretch(1);

    // For opening the address on a phone rather than typing it.
    qrCode_ = new QrCodeView(this);
    qrCode_->hide();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(
        Theme::Spacing::space4, Theme::Spacing::space4, Theme::Spacing::space4, Theme::Spacing::space4);
    layout->setSpacing(Theme::Spacing::space3);
    layout->addWidget(heading);
    layout->addWidget(errorLabel_);
    layout->addWidget(waysRow_);
    layout->addWidget(recommendedLabel_);
    layout->addWidget(messageLabel_);
    layout->addLayout(codeRow);
    layout->addWidget(formWidget_);
    layout->addLayout(buttonRow);
    layout->addWidget(qrCode_, 0, Qt::AlignLeft);

    Theme::followTheme(this, [this, heading]() {
        setInk(heading, Theme::palette().ink);
        setInk(messageLabel_, Theme::palette().ink);
        setInk(codeLabel_, Theme::palette().accent);
        setInk(recommendedLabel_, Theme::palette().inkSecondary);
        setInk(errorLabel_, Theme::palette().danger);
        refresh(); // the links' color
    });
}

void AuthCard::setSource(const QString& sourceId, const QString& sourceName)
{
    if (sourceId_ != sourceId) {
        chosen_.clear();
        clearForm();
    }
    sourceId_ = sourceId;
    sourceName_ = sourceName;
}

void AuthCard::showState(const Rpc::AuthStates::State& state, const SignIn::BrowserSignIn::Offer& browser)
{
    state_ = state;
    browser_ = browser;
    refresh();
    show();
}

void AuthCard::setBusy(bool busy)
{
    busy_ = busy;
    refresh();
}

QStringList AuthCard::ways() const
{
    QStringList ways;
    for (const QString& kind : state_.kinds()) {
        if (kind == kCode || kind == kForm || (kind == kBrowser && browser_.available))
            ways.append(kind);
    }
    // One that takes installing something first: after those that don't.
    if (browser_.installable)
        ways.append(kBrowser);
    return ways;
}

void AuthCard::showWays(const QStringList& ways, const QString& selected)
{
    if (ways != shownWays_) {
        shownWays_ = ways;
        qDeleteAll(wayButtons_);
        wayButtons_.clear();
        for (const QString& way : ways) {
            auto* button = makeButton(waysRow_, "chip", "");
            button->setObjectName(QStringLiteral("authWay_") + way);
            const QString name = way == kBrowser ? tr("In the browser")
                : way == kCode                   ? tr("With a code")
                                                 : tr("Manually");
            button->setText(way == ways.first() ? QStringLiteral("★ ") + name : name);
            button->setCheckable(true);
            connect(button, &QPushButton::clicked, this, [this, way]() {
                chosen_ = way;
                refresh();
            });
            waysRow_->layout()->addWidget(button);
            button->show();
            wayButtons_.append(button);
        }
        chainTabOrder(this);
    }
    for (qsizetype i = 0; i < ways.size(); ++i)
        wayButtons_[i]->setChecked(ways[i] == selected);
    waysRow_->setVisible(ways.size() > 1);
    recommendedLabel_->setVisible(ways.size() > 1);
}

void AuthCard::refresh()
{
    const QStringList ways = this->ways();
    selected_ = ways.contains(chosen_) ? chosen_ : ways.value(0);
    showWays(ways, selected_);
    const std::optional<AuthMethod> method = state_.method({ selected_ });

    // Back with the next answer of the source's: it took the ways with it.
    errorLabel_->setText(state_.errorMessage);
    errorLabel_->setVisible(!state_.errorMessage.isEmpty());

    // A code stands out; a command is a line to copy.
    QFont codeFont(QStringLiteral("monospace"));
    if (selected_ == kCode) {
        codeFont.setBold(true);
        codeFont.setPointSize(codeFont.pointSize() + 3);
    }
    codeLabel_->setFont(codeFont);

    QString message;
    bool rich = false;
    QString action;
    copyCodeButton_->setToolTip(tr("Copy code"));
    codeLabel_->clear();
    qrCode_->setVisible(selected_ == kCode);
    if (selected_ == kBrowser && !browser_.available) {
        message = browser_.installCommand.isEmpty() ? tr("To sign in in the browser, install WebKitGTK 4.1.")
                                                    : tr("To sign in in the browser, install WebKitGTK:");
        copyCodeButton_->setToolTip(tr("Copy command"));
        codeLabel_->setText(browser_.installCommand);
    } else if (selected_ == kBrowser) {
        message = browser_.open ? tr("Finish signing in in the window that has opened.")
                                : tr("Sign in on the service's own page, in a window that opens.");
        action = browser_.open ? tr("Show the window") : tr("Sign in");
    } else if (selected_ == kCode) {
        const QString url = method->url.value_or(QString());
        // Accent-colored inline: a rich-text link otherwise takes the
        // palette's stock blue, foreign to the app's theme.
        const QString link = QStringLiteral("<a href=\"%1\" style=\"color: %2\">%1</a>")
                                 .arg(url.toHtmlEscaped(), Theme::palette().accent.name());
        // Worded as the mobile front's sign-in card.
        message = tr("Open %1 on any device and enter this code:").arg(link);
        rich = true;
        codeLabel_->setText(method->code.value_or(QString()));
        qrCode_->setContent(url);
    } else if (selected_ == kForm) {
        action = tr("Submit");
        showForm(method->fields.value_or(QList<AuthField>()));
    } else if (busy_) {
        message = tr("Getting %1 ready to sign in…").arg(sourceName_);
    } else {
        action = tr("Try again");
    }
    // The source's own instructions (docs/protocol.md §10), over ours.
    if (const QString own = method ? method->message.value_or(QString()) : QString(); !own.isEmpty()) {
        message = miniHtmlToRichText(own, Theme::palette().accent);
        rich = true;
    }
    // Not AutoText: an arbitrary text isn't to be taken for markup.
    messageLabel_->setTextFormat(rich ? Qt::RichText : Qt::PlainText);
    showText(messageLabel_, message);
    codeLabel_->setVisible(!codeLabel_->text().isEmpty());
    copyCodeButton_->setVisible(!codeLabel_->text().isEmpty());
    copyCodeButton_->setAccessibleName(copyCodeButton_->toolTip());
    formWidget_->setVisible(selected_ == kForm);

    const bool open = selected_ == kBrowser && browser_.open;
    actionButton_->setText(action);
    actionButton_->setVisible(!action.isEmpty());
    actionButton_->setEnabled(!busy_);
    busyIndicator_->setVisible((busy_ && selected_ != kCode) || open);
}

void AuthCard::act()
{
    if (selected_ == kBrowser) {
        emit browserRequested();
    } else if (selected_ == kForm) {
        QJsonObject values;
        for (auto it = fieldEdits_.constBegin(); it != fieldEdits_.constEnd(); ++it)
            values.insert(it.key(), it.value()->text());
        for (auto it = multilineFieldEdits_.constBegin(); it != multilineFieldEdits_.constEnd(); ++it)
            values.insert(it.key(), it.value()->toPlainText());
        emit submitRequested(values);
    } else {
        emit retryRequested();
    }
}

void AuthCard::clearForm()
{
    qDeleteAll(fieldEdits_);
    fieldEdits_.clear();
    qDeleteAll(multilineFieldEdits_);
    multilineFieldEdits_.clear();
    shownFields_ = {};
}

void AuthCard::showForm(const QList<AuthField>& fields)
{
    // The same fields again keep what's typed in them.
    QJsonArray description;
    for (const AuthField& field : fields)
        description.append(field.toJson());
    if (description == shownFields_)
        return;
    clearForm();
    shownFields_ = description;
    for (const AuthField& field : fields) {
        const QString caption = field.label.value_or(QString());
        if (field.multiline.value_or(false)) {
            // Long pasted text (raw request headers, say): squished onto one
            // line the user couldn't see what they pasted before submitting
            // something this sensitive.
            auto* edit = new QPlainTextEdit(formWidget_);
            edit->setPlaceholderText(caption.isEmpty() ? tr("Paste here") : caption);
            edit->setMinimumHeight(kMultilineFieldMinHeight);
            SmoothScroller::attach(edit);
            OverlayScrollBar::attach(edit);
            formWidget_->layout()->addWidget(edit);
            multilineFieldEdits_.insert(field.name, edit);
        } else {
            auto* edit = new QLineEdit(formWidget_);
            if (field.secret)
                addPasswordReveal(edit);
            edit->setPlaceholderText(caption.isEmpty() ? field.name : caption);
            formWidget_->layout()->addWidget(edit);
            fieldEdits_.insert(field.name, edit);
        }
    }
    chainTabOrder(this); // the fields were created after the buttons
}

} // namespace Ui
