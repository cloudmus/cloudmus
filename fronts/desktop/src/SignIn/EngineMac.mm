// The sign-in window on macOS: the system's WKWebView.

#include <QCoreApplication>
#include <QLoggingCategory>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QPointer>

#include "BrowserSignIn.h"
#include "Engine.h"
#include "PlatformBrowser.h"

#import <AppKit/AppKit.h>
#import <Network/Network.h>
#import <WebKit/WebKit.h>

// Built with ARC (see CMakeLists.txt).

Q_DECLARE_LOGGING_CATEGORY(lcSignIn)

// Usable over the app's modal dialogs (Settings, where a sign-in may be
// started), and with the keys for editing: those are an Edit menu's, which
// the app has none of.
@interface CloudMusSignInWindow : NSWindow
@end

@implementation CloudMusSignInWindow

- (BOOL)worksWhenModal
{
    return YES;
}

- (BOOL)performKeyEquivalent:(NSEvent*)event
{
    const NSEventModifierFlags flags = event.modifierFlags & NSEventModifierFlagDeviceIndependentFlagsMask
        & ~NSEventModifierFlagCapsLock;
    if (flags == NSEventModifierFlagCommand) {
        NSDictionary<NSString*, NSString*>* const actions = @{
            @"x" : @"cut:",
            @"c" : @"copy:",
            @"v" : @"paste:",
            @"a" : @"selectAll:",
            @"z" : @"undo:",
            @"w" : @"performClose:",
        };
        NSString* const action = actions[event.charactersIgnoringModifiers.lowercaseString];
        if (action && [NSApp sendAction:NSSelectorFromString(action) to:nil from:self])
            return YES;
    }
    return [super performKeyEquivalent:event];
}

@end

@interface CloudMusSignInDelegate : NSObject <WKNavigationDelegate, WKUIDelegate, NSWindowDelegate>
// Whether to go there.
@property (nonatomic, copy) BOOL (^onNavigating)(NSURL* url);
@property (nonatomic, copy) void (^onFinished)(NSURL* url);
@property (nonatomic, copy) void (^onFailed)(NSError* error);
@property (nonatomic, copy) void (^onClosed)(void);
@end

@implementation CloudMusSignInDelegate

- (void)webView:(WKWebView*)webView
    decidePolicyForNavigationAction:(WKNavigationAction*)action
                    decisionHandler:(void (^)(WKNavigationActionPolicy))decisionHandler
{
    const BOOL go = !self.onNavigating || self.onNavigating(action.request.URL);
    decisionHandler(go ? WKNavigationActionPolicyAllow : WKNavigationActionPolicyCancel);
}

- (void)webView:(WKWebView*)webView didFinishNavigation:(WKNavigation*)navigation
{
    if (self.onFinished)
        self.onFinished(webView.URL);
}

- (void)webView:(WKWebView*)webView
    didFailProvisionalNavigation:(WKNavigation*)navigation
                       withError:(NSError*)error
{
    if (self.onFailed)
        self.onFailed(error);
}

// A window of its own opens in this one.
- (WKWebView*)webView:(WKWebView*)webView
    createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration
               forNavigationAction:(WKNavigationAction*)action
                    windowFeatures:(WKWindowFeatures*)features
{
    [webView loadRequest:action.request];
    return nil;
}

- (void)windowWillClose:(NSNotification*)notification
{
    if (self.onClosed)
        self.onClosed();
}

@end

namespace SignIn {

namespace {

    // Which of the browser's cookies it would send where.
    class CookieJar : public QNetworkCookieJar {
    public:
        explicit CookieJar(NSArray<NSHTTPCookie*>* from)
        {
            QList<QNetworkCookie> all;
            for (NSHTTPCookie* from_ in from) {
                QNetworkCookie cookie(QString::fromNSString(from_.name).toUtf8(), QString::fromNSString(from_.value).toUtf8());
                cookie.setDomain(QString::fromNSString(from_.domain));
                cookie.setPath(QString::fromNSString(from_.path));
                cookie.setSecure(from_.secure);
                all.append(cookie);
            }
            setAllCookies(all);
        }

        QString header(const QUrl& url) const
        {
            QStringList pairs;
            for (const QNetworkCookie& cookie : cookiesForUrl(url))
                pairs.append(QString::fromUtf8(cookie.name() + '=' + cookie.value()));
            return pairs.join(QStringLiteral("; "));
        }
    };

    // The window is AppKit's own: Qt's modal dialogs would keep the user out
    // of one of Qt's.
    class WebKitEngine : public Engine {
    public:
        ~WebKitEngine() override
        {
            delegate_.onNavigating = nil;
            delegate_.onFinished = nil;
            delegate_.onFailed = nil;
            delegate_.onClosed = nil;
            view_.navigationDelegate = nil;
            view_.UIDelegate = nil;
            [view_ stopLoading];
            window_.delegate = nil;
            [window_ close];
        }

        void start(const Request& request) override
        {
            request_ = request;
            WKWebViewConfiguration* const configuration = [[WKWebViewConfiguration alloc] init];
            // Nothing is kept.
            WKWebsiteDataStore* const store = WKWebsiteDataStore.nonPersistentDataStore;
            configuration.websiteDataStore = store;
            // The browser's own User-Agent lacks what Safari's ends with, which
            // marks an embedded one: some sign-in pages (Google's) refuse those.
            configuration.applicationNameForUserAgent = @"Version/18.6 Safari/605.1.15";
            if (request.route == Request::Route::Proxy && !setProxy(store, request.proxyPort)) {
                // Nothing may go past the proxy.
                QMetaObject::invokeMethod(
                    this, [this]() { emit failed(couldNotOpen()); }, Qt::QueuedConnection);
                return;
            }

            const NSRect frame = NSMakeRect(0, 0, 900, 750);
            window_ = [[CloudMusSignInWindow alloc]
                initWithContentRect:frame
                          styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                          | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable
                            backing:NSBackingStoreBuffered
                              defer:NO];
            window_.releasedWhenClosed = NO;
            view_ = [[WKWebView alloc] initWithFrame:frame configuration:configuration];
            delegate_ = [[CloudMusSignInDelegate alloc] init];
            const QPointer<WebKitEngine> self(this);
            delegate_.onNavigating = ^BOOL(NSURL* url) {
                return !self || self->mayGo(QString::fromNSString(url.absoluteString));
            };
            delegate_.onFinished = ^(NSURL* url) {
                if (!self)
                    return;
                self->shown_ = true;
                const QUrl at = QUrl::fromNSURL(url);
                self->window_.title = windowTitle(self->request_.title, at).toNSString();
                emit self->pageFinished(at);
            };
            delegate_.onFailed = ^(NSError* error) {
                // One that fails later on can be tried again in its page.
                if (!self || self->shown_ || error.code == NSURLErrorCancelled)
                    return;
                emit self->failed(QString::fromNSString(error.localizedDescription));
            };
            delegate_.onClosed = ^{
                // Gone with this engine; not from inside its own window's call.
                if (self)
                    QMetaObject::invokeMethod(self.data(), &Engine::closed, Qt::QueuedConnection);
            };
            view_.navigationDelegate = delegate_;
            view_.UIDelegate = delegate_;
            window_.delegate = delegate_;
            window_.contentView = view_;
            window_.title = windowTitle(request.title, request.url).toNSString();
            [window_ center];
            raise();
            [view_ loadRequest:[NSURLRequest requestWithURL:request.url.toNSURL()]];
        }

        void raise() override
        {
            [window_ deminiaturize:nil];
            [window_ makeKeyAndOrderFront:nil];
            [window_ makeFirstResponder:view_];
        }

        void askCookies(const QStringList& urls) override
        {
            const QPointer<WebKitEngine> self(this);
            WKHTTPCookieStore* const store = view_.configuration.websiteDataStore.httpCookieStore;
            // A copy: a block captures a reference as a reference, and the
            // caller's list is gone before WebKit answers.
            const QStringList asked = urls;
            [view_ evaluateJavaScript:@"navigator.userAgent"
                    completionHandler:^(id agent, NSError*) {
                        const QString userAgent = [agent isKindOfClass:NSString.class]
                            ? QString::fromNSString((NSString*)agent)
                            : QString();
                        [store getAllCookies:^(NSArray<NSHTTPCookie*>* all) {
                            if (!self)
                                return;
                            const CookieJar jar(all);
                            QMap<QString, QString> headers;
                            for (const QString& url : asked)
                                headers.insert(url, jar.header(QUrl(url)));
                            emit self->cookies(headers, userAgent);
                        }];
                    }];
        }

    private:
        static bool setProxy(WKWebsiteDataStore* store, quint16 port)
        {
            if (@available(macOS 14.0, *)) {
                nw_endpoint_t endpoint = nw_endpoint_create_host("127.0.0.1", QByteArray::number(port).constData());
                store.proxyConfigurations = @[ nw_proxy_config_create_http_connect(endpoint, nil) ];
                return true;
            }
            return false;
        }

        bool mayGo(const QString& address)
        {
            if (request_.doneUrlPrefix.isEmpty() || !address.startsWith(request_.doneUrlPrefix))
                return isPage(QUrl(address));
            QMetaObject::invokeMethod(
                this, [this, address]() { emit reached(address); }, Qt::QueuedConnection);
            return false;
        }

        Request request_;
        CloudMusSignInWindow* window_ = nil;
        WKWebView* view_ = nil;
        CloudMusSignInDelegate* delegate_ = nil;
        // A page has been there.
        bool shown_ = false;
    };

} // namespace

void setUpBrowser(BrowserSignIn& signIn)
{
    bool takesProxy = false;
    if (@available(macOS 14.0, *))
        takesProxy = true;
    signIn.setBrowser({ []() { return std::make_unique<WebKitEngine>(); }, takesProxy });
}

} // namespace SignIn
