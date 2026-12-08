// The sign-in window on Windows: Microsoft Edge's WebView2, which the system
// has (part of Windows 11, and of an updated Windows 10). Its loader comes
// along as WebView2Loader.dll; the SDK's header is all the build needs.

#include <QCoreApplication>
#include <QDir>
#include <QLoggingCategory>
#include <QPointer>
#include <QTemporaryDir>
#include <QTimer>

#include <windows.h>

#include <WebView2.h>
#include <wrl/client.h>

#include <atomic>
#include <functional>

#include "BrowserSignIn.h"
#include "Engine.h"
#include "PlatformBrowser.h"

using Microsoft::WRL::ComPtr;

Q_DECLARE_LOGGING_CATEGORY(lcSignIn)

namespace SignIn {

namespace {

const GUID kIidUnknown = { 0x00000000, 0x0000, 0x0000, { 0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
// The first with windows that keep nothing (ICoreWebView2ControllerOptions).
constexpr const wchar_t* kOldestRuntime = L"104.0.1293.44";
constexpr const wchar_t* kWindowClass = L"CloudMusSignIn";
const QString kDataPrefix = QStringLiteral("cloudmus-signin-");

// What an object of ours needs of COM: a count, and the one interface it has.
template <typename Interface> class ComObject : public Interface {
public:
    explicit ComObject(const IID& iid)
        : iid_(iid)
    {
    }
    virtual ~ComObject() = default;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override
    {
        if (object == nullptr)
            return E_POINTER;
        if (!IsEqualGUID(riid, kIidUnknown) && !IsEqualGUID(riid, iid_)) {
            *object = nullptr;
            return E_NOINTERFACE;
        }
        *object = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG left = --references_;
        if (left == 0)
            delete this;
        return left;
    }

private:
    const IID iid_;
    std::atomic<ULONG> references_ { 0 };
};

// A WebView2 callback. It calls them on the thread that made it: the app's.
template <typename Interface, typename... Args> class Handler : public ComObject<Interface> {
public:
    Handler(const IID& iid, std::function<void(Args...)> callback)
        : ComObject<Interface>(iid)
        , callback_(std::move(callback))
    {
    }
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override
    {
        callback_(args...);
        return S_OK;
    }

private:
    std::function<void(Args...)> callback_;
};

const wchar_t* wide(const QString& text) { return reinterpret_cast<const wchar_t*>(text.utf16()); }

// Takes over a string WebView2 has given away.
QString taken(LPWSTR text)
{
    const QString result = QString::fromWCharArray(text != nullptr ? text : L"");
    CoTaskMemFree(text);
    return result;
}

HRESULT give(const QString& text, LPWSTR* value)
{
    const size_t size = (size_t(text.size()) + 1) * sizeof(wchar_t);
    *value = static_cast<LPWSTR>(CoTaskMemAlloc(size));
    if (*value == nullptr)
        return E_OUTOFMEMORY;
    memcpy(*value, text.utf16(), size);
    return S_OK;
}

class EnvironmentOptions : public ComObject<ICoreWebView2EnvironmentOptions> {
public:
    explicit EnvironmentOptions(QString arguments)
        : ComObject(IID_ICoreWebView2EnvironmentOptions)
        , arguments_(std::move(arguments))
    {
    }
    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* value) override { return give(arguments_, value); }
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* value) override { return give(QString(), value); }
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* value) override
    {
        return give(QString::fromWCharArray(kOldestRuntime), value);
    }
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* allow) override
    {
        *allow = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override { return E_NOTIMPL; }

private:
    const QString arguments_;
};

struct Loader {
    decltype(&CreateCoreWebView2EnvironmentWithOptions) create = nullptr;
    decltype(&GetAvailableCoreWebView2BrowserVersionString) version = nullptr;
};

const Loader& loader()
{
    static const Loader loaded = []() {
        Loader result;
        // By its full path: no other folder's file by that name.
        const QString path = QDir::toNativeSeparators(
            QCoreApplication::applicationDirPath() + QStringLiteral("/WebView2Loader.dll"));
        if (HMODULE library = LoadLibraryW(wide(path))) {
            result.create = reinterpret_cast<decltype(result.create)>(
                reinterpret_cast<void*>(GetProcAddress(library, "CreateCoreWebView2EnvironmentWithOptions")));
            result.version = reinterpret_cast<decltype(result.version)>(
                reinterpret_cast<void*>(GetProcAddress(library, "GetAvailableCoreWebView2BrowserVersionString")));
        }
        return result;
    }();
    return loaded;
}

// The browser's files can only go once its processes have: tries for a while.
// What's left even so (the app quit first) goes at the next sign-in.
void removeLater(const QString& path, int tries = 20)
{
    QTimer::singleShot(500, qApp, [path, tries]() {
        if (!QDir(path).removeRecursively() && tries > 0)
            removeLater(path, tries - 1);
    });
}

// The window is Windows' own, not Qt's: Qt's modal dialogs (Settings, where a
// sign-in may be started) would keep the user out of one of Qt's.
class WebView2Engine : public Engine {
public:
    WebView2Engine()
        : data_(QDir::tempPath() + QLatin1Char('/') + kDataPrefix + QStringLiteral("XXXXXX"))
    {
        data_.setAutoRemove(false);
    }

    ~WebView2Engine() override
    {
        if (controller_)
            controller_->Close();
        if (window_ != nullptr) {
            SetWindowLongPtrW(window_, GWLP_USERDATA, 0);
            DestroyWindow(window_);
        }
        if (data_.isValid())
            removeLater(data_.path());
    }

    void start(const Request& request) override
    {
        request_ = request;
        if (!data_.isValid() || loader().create == nullptr || !createWindow()) {
            fail("setting up", E_FAIL);
            return;
        }
        QString arguments;
        if (request.route == Request::Route::Direct)
            arguments = QStringLiteral("--no-proxy-server");
        else if (request.route == Request::Route::Proxy)
            // Nothing past it: not even what isn't a page (WebRTC).
            arguments = QStringLiteral("--proxy-server=http://127.0.0.1:%1 --proxy-bypass-list=<-loopback> "
                                       "--force-webrtc-ip-handling-policy=disable_non_proxied_udp")
                            .arg(request.proxyPort);
        ComPtr<EnvironmentOptions> options = new EnvironmentOptions(arguments);
        using Created = Handler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, HRESULT,
            ICoreWebView2Environment*>;
        ComPtr<Created> created = new Created(IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
            [self = QPointer(this)](HRESULT result, ICoreWebView2Environment* environment) {
                if (self)
                    self->createController(result, environment);
            });
        const QString data = QDir::toNativeSeparators(data_.path());
        if (const HRESULT result = loader().create(nullptr, wide(data), options.Get(), created.Get()); FAILED(result))
            fail("starting WebView2", result);
    }

    void raise() override
    {
        if (window_ == nullptr)
            return;
        if (IsIconic(window_))
            ShowWindow(window_, SW_RESTORE);
        SetForegroundWindow(window_);
    }

    void askCookies(const QStringList& urls) override
    {
        ComPtr<ICoreWebView2_2> view;
        ComPtr<ICoreWebView2CookieManager> manager;
        if (!view_ || FAILED(view_->QueryInterface(IID_ICoreWebView2_2, &view))
            || FAILED(view->get_CookieManager(&manager)))
            return;
        // Each question's answers apart from an earlier one's.
        auto headers = std::make_shared<QMap<QString, QString>>();
        const qsizetype wanted = QSet<QString>(urls.cbegin(), urls.cend()).size();
        for (const QString& url : urls) {
            using Got = Handler<ICoreWebView2GetCookiesCompletedHandler, HRESULT, ICoreWebView2CookieList*>;
            ComPtr<Got> got = new Got(IID_ICoreWebView2GetCookiesCompletedHandler,
                [self = QPointer(this), headers, wanted, url](HRESULT, ICoreWebView2CookieList* list) {
                    if (!self)
                        return;
                    headers->insert(url, header(list));
                    if (headers->size() == wanted)
                        emit self->cookies(*headers, self->userAgent_);
                });
            manager->GetCookies(wide(url), got.Get());
        }
    }

private:
    static QString header(ICoreWebView2CookieList* list)
    {
        QStringList pairs;
        UINT count = 0;
        if (list != nullptr)
            list->get_Count(&count);
        for (UINT i = 0; i < count; ++i) {
            ComPtr<ICoreWebView2Cookie> cookie;
            LPWSTR name = nullptr;
            LPWSTR value = nullptr;
            if (FAILED(list->GetValueAtIndex(i, &cookie)))
                continue;
            cookie->get_Name(&name);
            cookie->get_Value(&value);
            const QString named = taken(name); // both, whatever the order of a + b
            pairs.append(named + QLatin1Char('=') + taken(value));
        }
        return pairs.join(QStringLiteral("; "));
    }

    bool createWindow()
    {
        HINSTANCE module = GetModuleHandleW(nullptr);
        static const bool registered = [module]() {
            WNDCLASSEXW windowClass = { };
            windowClass.cbSize = sizeof windowClass;
            windowClass.lpfnWndProc = &WebView2Engine::windowProc;
            windowClass.hInstance = module;
            windowClass.hIcon = LoadIconW(module, MAKEINTRESOURCEW(1)); // resources/cloudmus.rc.in
            windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)); // IDC_ARROW
            windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
            windowClass.lpszClassName = kWindowClass;
            return RegisterClassExW(&windowClass) != 0;
        }();
        if (!registered)
            return false;
        window_ = CreateWindowExW(0, kWindowClass, wide(request_.title), WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
            CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr, module, nullptr);
        if (window_ == nullptr)
            return false;
        SetWindowLongPtrW(window_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        const UINT dpi = GetDpiForWindow(window_);
        SetWindowPos(window_, nullptr, 0, 0, MulDiv(900, dpi, 96), MulDiv(750, dpi, 96), SWP_NOMOVE | SWP_NOZORDER);
        ShowWindow(window_, SW_SHOWNORMAL);
        SetForegroundWindow(window_);
        return true;
    }

    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        auto* self = reinterpret_cast<WebView2Engine*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self != nullptr) {
            switch (message) {
                case WM_SIZE:
                    self->fitView();
                    return 0;
                case WM_SETFOCUS:
                    if (self->controller_)
                        self->controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
                    return 0;
                case WM_DPICHANGED: {
                    const auto* rect = reinterpret_cast<const RECT*>(lParam);
                    SetWindowPos(window, nullptr, rect->left, rect->top, rect->right - rect->left,
                        rect->bottom - rect->top, SWP_NOZORDER | SWP_NOACTIVATE);
                    return 0;
                }
                case WM_CLOSE:
                    // Gone with this engine; not from inside its own window's call.
                    ShowWindow(window, SW_HIDE);
                    QMetaObject::invokeMethod(self, &Engine::closed, Qt::QueuedConnection);
                    return 0;
            }
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    void fitView()
    {
        RECT bounds;
        if (controller_ && GetClientRect(window_, &bounds))
            controller_->put_Bounds(bounds);
    }

    void createController(HRESULT result, ICoreWebView2Environment* environment)
    {
        ComPtr<ICoreWebView2Environment10> newer;
        ComPtr<ICoreWebView2ControllerOptions> options;
        if (FAILED(result) || environment == nullptr
            || FAILED(result = environment->QueryInterface(IID_ICoreWebView2Environment10, &newer))
            || FAILED(result = newer->CreateCoreWebView2ControllerOptions(&options))
            // Nothing is kept: no cookies on the disk.
            || FAILED(result = options->put_IsInPrivateModeEnabled(TRUE))) {
            fail("starting WebView2", result);
            return;
        }
        using Created = Handler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, HRESULT,
            ICoreWebView2Controller*>;
        ComPtr<Created> created = new Created(IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
            [self = QPointer(this)](HRESULT result, ICoreWebView2Controller* controller) {
                if (self)
                    self->open(result, controller);
                else if (controller != nullptr)
                    controller->Close();
            });
        result = newer->CreateCoreWebView2ControllerWithOptions(window_, options.Get(), created.Get());
        if (FAILED(result))
            fail("opening a page", result);
    }

    void open(HRESULT result, ICoreWebView2Controller* controller)
    {
        if (FAILED(result) || controller == nullptr || FAILED(result = controller->get_CoreWebView2(&view_))) {
            fail("opening a page", result);
            return;
        }
        controller_ = controller;
        fitView();

        ComPtr<ICoreWebView2Settings> settings;
        ComPtr<ICoreWebView2Settings2> newer;
        LPWSTR agent = nullptr;
        if (SUCCEEDED(view_->get_Settings(&settings))
            && SUCCEEDED(settings->QueryInterface(IID_ICoreWebView2Settings2, &newer))
            && SUCCEEDED(newer->get_UserAgent(&agent)))
            userAgent_ = taken(agent);

        EventRegistrationToken token;
        using Starting = Handler<ICoreWebView2NavigationStartingEventHandler, ICoreWebView2*,
            ICoreWebView2NavigationStartingEventArgs*>;
        ComPtr<Starting> starting = new Starting(IID_ICoreWebView2NavigationStartingEventHandler,
            [self = QPointer(this)](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) {
                if (self)
                    self->navigating(args);
            });
        view_->add_NavigationStarting(starting.Get(), &token);

        using Completed = Handler<ICoreWebView2NavigationCompletedEventHandler, ICoreWebView2*,
            ICoreWebView2NavigationCompletedEventArgs*>;
        ComPtr<Completed> completed = new Completed(IID_ICoreWebView2NavigationCompletedEventHandler,
            [self = QPointer(this)](ICoreWebView2* view, ICoreWebView2NavigationCompletedEventArgs*) {
                LPWSTR source = nullptr;
                if (!self || FAILED(view->get_Source(&source)))
                    return;
                const QUrl url(taken(source));
                SetWindowTextW(self->window_, wide(windowTitle(self->request_.title, url)));
                emit self->pageFinished(url);
            });
        view_->add_NavigationCompleted(completed.Get(), &token);

        using NewWindow = Handler<ICoreWebView2NewWindowRequestedEventHandler, ICoreWebView2*,
            ICoreWebView2NewWindowRequestedEventArgs*>;
        ComPtr<NewWindow> newWindow = new NewWindow(IID_ICoreWebView2NewWindowRequestedEventHandler,
            // A window of its own opens in this one.
            [](ICoreWebView2* view, ICoreWebView2NewWindowRequestedEventArgs* args) {
                LPWSTR uri = nullptr;
                args->put_Handled(TRUE);
                if (SUCCEEDED(args->get_Uri(&uri)))
                    view->Navigate(wide(taken(uri)));
            });
        view_->add_NewWindowRequested(newWindow.Get(), &token);

        using Failed
            = Handler<ICoreWebView2ProcessFailedEventHandler, ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*>;
        ComPtr<Failed> failed = new Failed(IID_ICoreWebView2ProcessFailedEventHandler,
            [self = QPointer(this)](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) {
                COREWEBVIEW2_PROCESS_FAILED_KIND kind;
                if (self && SUCCEEDED(args->get_ProcessFailedKind(&kind))
                    && kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED)
                    self->fail("showing a page", E_FAIL);
            });
        view_->add_ProcessFailed(failed.Get(), &token);

        SetWindowTextW(window_, wide(windowTitle(request_.title, request_.url)));
        view_->Navigate(wide(request_.url.toString(QUrl::FullyEncoded)));
        controller_->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }

    void navigating(ICoreWebView2NavigationStartingEventArgs* args)
    {
        LPWSTR uri = nullptr;
        if (FAILED(args->get_Uri(&uri)))
            return;
        const QString address = taken(uri);
        if (!request_.doneUrlPrefix.isEmpty() && address.startsWith(request_.doneUrlPrefix)) {
            args->put_Cancel(TRUE);
            QMetaObject::invokeMethod(
                this, [this, address]() { emit reached(address); }, Qt::QueuedConnection);
        } else if (!isPage(QUrl(address))) {
            args->put_Cancel(TRUE);
        }
    }

    void fail(const char* doing, HRESULT result)
    {
        qCWarning(lcSignIn).nospace() << "WebView2, " << doing << ": 0x" << Qt::hex << quint32(result);
        QMetaObject::invokeMethod(
            this, [this]() { emit failed(couldNotOpen()); }, Qt::QueuedConnection);
    }

    Request request_;
    QTemporaryDir data_; // the browser's own files
    HWND window_ = nullptr;
    ComPtr<ICoreWebView2Controller> controller_;
    ComPtr<ICoreWebView2> view_;
    QString userAgent_;
};

} // namespace

void setUpBrowser(BrowserSignIn& signIn)
{
    LPWSTR version = nullptr;
    if (loader().version == nullptr || FAILED(loader().version(nullptr, &version)) || version == nullptr) {
        qCInfo(lcSignIn) << "no WebView2 here";
        return;
    }
    qCInfo(lcSignIn).noquote() << "WebView2" << taken(version);
    // What earlier runs couldn't remove. One still in use stays.
    const QDir temp = QDir::temp();
    for (const QString& name : temp.entryList({ kDataPrefix + QLatin1Char('*') }, QDir::Dirs))
        QDir(temp.filePath(name)).removeRecursively();
    signIn.setBrowser({ []() { return std::make_unique<WebView2Engine>(); }, true });
}

} // namespace SignIn
