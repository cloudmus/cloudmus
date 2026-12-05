// macOS only — see QuitKeyMac.h. Built with ARC (see CMakeLists.txt's
// Apple block).

#import <AppKit/AppKit.h>

#include "QuitKeyMac.h"

#include <QGuiApplication>
#include <QObject>

#include "HoldToQuit.h"

namespace {

// kVK_ANSI_Q, the physical Q key: Carbon's Events.h defines it, which
// AppKit no longer pulls in. Cmd+Q's equivalent matches by key, not by
// character, on every layout AppKit ships.
constexpr unsigned short kAnsiQKey = 12;

} // namespace

@interface QuitKeyMonitor : NSObject {
@private
    Ui::HoldToQuit* _holdToQuit; // not owned; outlives us (see QuitKeyMac.h)
    id _keyMonitor;
    QMetaObject::Connection _deactivated;
}

- (instancetype)initWithHoldToQuit:(Ui::HoldToQuit*)holdToQuit;
- (NSEvent*)handleEvent:(NSEvent*)event;

@end

@implementation QuitKeyMonitor

- (instancetype)initWithHoldToQuit:(Ui::HoldToQuit*)holdToQuit
{
    if ((self = [super init])) {
        _holdToQuit = holdToQuit;
        // A local monitor sees events as they pass through NSApp's
        // sendEvent, before AppKit matches key equivalents against the
        // menu bar: returning nil from the handler takes the event out
        // of that matching, so the Quit item never fires from the key.
        __weak QuitKeyMonitor* weakSelf = self;
        _keyMonitor = [NSEvent
            addLocalMonitorForEventsMatchingMask:(NSEventMaskKeyDown | NSEventMaskKeyUp | NSEventMaskFlagsChanged)
            handler:^NSEvent*(NSEvent* event) {
                QuitKeyMonitor* const strongSelf = weakSelf;
                return strongSelf ? [strongSelf handleEvent:event] : event;
            }];
        // The app going inactive (a click in another app — the key-up
        // will never arrive): the hold is over, hint and all.
        Ui::HoldToQuit* const hold = holdToQuit;
        _deactivated = QObject::connect(qApp, &QGuiApplication::applicationStateChanged,
            [hold](Qt::ApplicationState state) {
                if (state != Qt::ApplicationActive)
                    hold->cancel();
            });
    }
    return self;
}

- (void)dealloc
{
    [NSEvent removeMonitor:_keyMonitor];
    QObject::disconnect(_deactivated);
}

- (NSEvent*)handleEvent:(NSEvent*)event
{
    const NSEventType type = event.type;
    if (type == NSEventTypeKeyDown || type == NSEventTypeKeyUp) {
        if (event.keyCode != kAnsiQKey)
            return event;
        // Command and nothing else: Cmd+Shift+Q and friends belong to
        // whatever else they might mean, and pass on through.
        const NSUInteger modifiers
            = event.modifierFlags & NSEventModifierFlagDeviceIndependentFlagsMask;
        if (type == NSEventTypeKeyDown) {
            if (modifiers == NSEventModifierFlagCommand && !event.isARepeat)
                _holdToQuit->pressed();
            // Swallowed whether it repeated or not: as a key equivalent
            // it would quit at once, which is exactly what the hold is
            // here to avoid.
            if (modifiers == NSEventModifierFlagCommand)
                return nil;
            return event;
        }
        // Key up: only the one from our hold, Command still down —
        // Command itself going up first is caught below (FlagsChanged),
        // and a plain typed q's key-up belongs to whoever typed it.
        if (modifiers & NSEventModifierFlagCommand) {
            _holdToQuit->released();
            return nil;
        }
        return event;
    }
    if (type == NSEventTypeFlagsChanged) {
        // Command released — the q's key-up can be eaten by the menu
        // tracking that opened on the key-down. Either way the hold is
        // over. The event itself still passes on: every other shortcut
        // tracks modifiers through it.
        if (!(event.modifierFlags & NSEventModifierFlagCommand))
            _holdToQuit->released();
    }
    return event;
}

@end

namespace Integration {

class QuitKeyMac::Private {
public:
    explicit Private(Ui::HoldToQuit& holdToQuit)
        : monitor([[QuitKeyMonitor alloc] initWithHoldToQuit:&holdToQuit])
    {
    }

    ~Private() { monitor = nil; } // releases it (ARC) and removes the monitor

private:
    QuitKeyMonitor* monitor;
};

QuitKeyMac::QuitKeyMac(Ui::HoldToQuit& holdToQuit)
    : d(new Private(holdToQuit))
{
}

QuitKeyMac::~QuitKeyMac() { delete d; }

} // namespace Integration
