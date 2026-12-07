// cloudmus-signin-webkit: the sign-in window on Linux, in the system's
// WebKitGTK. A process of its own, started by SignIn::ProcessEngine: GTK and
// WebKit stay out of the Qt app, and the host's libraries out of the AppImage's.
//
// They are loaded at run time, not linked: which of them a system has differs,
// and the AppImage's build image is too old to have the newer. So no headers
// of theirs either; everything is declared here, as little as it takes.
//
// It's told what to do on stdin and answers on stdout, a line each, the first
// word saying what it is (the other end: src/SignIn/ProcessEngine.cpp):
//   title <text> | url <address> | prefix <address> | proxy direct|<address>
//   open             shows the window, once the above are given
//   raise
//   cookies <address>
// and
//   agent <User-Agent>             once open
//   page <address>                 a page has finished loading
//   reached <address>              one starting with the prefix; not loaded
//   cookies <address>\t<header>
//   closed
// The end of stdin ends it. `--check` only says, by its exit code, whether
// there's a WebKitGTK to use.

#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

struct GList {
    void* data;
    GList* next;
    GList* prev;
};

using gpointer = void*;
using gboolean = int;

void* library = nullptr;
// The GTK 4 one (webkitgtk-6.0); the others are GTK 3.
bool gtk4 = false;
bool missing = false;

// A function of the library's, or of one it's linked to.
template <typename F>
F* find(const char* name, bool optional = false)
{
    auto* function = reinterpret_cast<F*>(dlsym(library, name));
    if (function == nullptr && !optional) {
        fprintf(stderr, "cloudmus-signin-webkit: no %s\n", name);
        missing = true;
    }
    return function;
}

// All versions.
gpointer (*g_main_loop_new)(gpointer, gboolean);
void (*g_main_loop_run)(gpointer);
void (*g_main_loop_quit)(gpointer);
unsigned (*g_unix_fd_add)(int, int, gboolean (*)(int, int, gpointer), gpointer);
unsigned long (*g_signal_connect_data)(gpointer, const char*, void (*)(), gpointer, gpointer, int);
gpointer (*g_object_new)(size_t, const char*, ...);
void (*g_list_free_full)(GList*, void (*)(gpointer));
void (*gtk_window_set_title)(gpointer, const char*);
void (*gtk_window_set_default_size)(gpointer, int, int);
void (*gtk_window_present)(gpointer);
const char* (*webkit_web_view_get_uri)(gpointer);
void (*webkit_web_view_load_uri)(gpointer, const char*);
void (*webkit_web_view_stop_loading)(gpointer);
gpointer (*webkit_web_view_get_settings)(gpointer);
const char* (*webkit_settings_get_user_agent)(gpointer);
size_t (*webkit_web_view_get_type)();
gpointer (*webkit_navigation_policy_decision_get_navigation_action)(gpointer);
gpointer (*webkit_navigation_action_get_request)(gpointer);
const char* (*webkit_uri_request_get_uri)(gpointer);
void (*webkit_policy_decision_ignore)(gpointer);
gpointer (*webkit_network_proxy_settings_new)(const char*, const char* const*);
void (*webkit_cookie_manager_get_cookies)(
    gpointer, const char*, gpointer, void (*)(gpointer, gpointer, gpointer), gpointer);
GList* (*webkit_cookie_manager_get_cookies_finish)(gpointer, gpointer, gpointer);
const char* (*soup_cookie_get_name)(gpointer);
const char* (*soup_cookie_get_value)(gpointer);
void (*soup_cookie_free)(gpointer);
// GTK 4.
gboolean (*gtk4_init_check)();
gpointer (*gtk4_window_new)();
void (*gtk4_window_set_child)(gpointer, gpointer);
gpointer (*webkit_network_session_new_ephemeral)();
gpointer (*webkit_network_session_get_cookie_manager)(gpointer);
void (*webkit_network_session_set_proxy_settings)(gpointer, int, gpointer);
// GTK 3.
gboolean (*gtk3_init_check)(int*, char***);
gpointer (*gtk3_window_new)(int);
void (*gtk3_container_add)(gpointer, gpointer);
void (*gtk3_widget_show_all)(gpointer);
gpointer (*webkit_web_context_new_ephemeral)();
gpointer (*webkit_web_context_get_cookie_manager)(gpointer);
void (*webkit_web_context_set_network_proxy_settings)(gpointer, int, gpointer);
gpointer (*webkit_web_context_get_website_data_manager)(gpointer);
// Since 2.32, in place of the context's.
void (*webkit_website_data_manager_set_network_proxy_settings)(gpointer, int, gpointer);

template <typename F>
void load(F*& function, const char* name, bool optional = false)
{
    function = find<F>(name, optional);
}
#define LOAD(name) load(name, #name)

bool loadLibrary()
{
    // 4.1 first: what most systems have, and what's been tried the most.
    for (const char* name : { "libwebkit2gtk-4.1.so.0", "libwebkitgtk-6.0.so.4", "libwebkit2gtk-4.0.so.37" }) {
        library = dlopen(name, RTLD_NOW | RTLD_GLOBAL);
        if (library != nullptr) {
            gtk4 = strstr(name, "-6.0") != nullptr;
            fprintf(stderr, "cloudmus-signin-webkit: %s\n", name);
            break;
        }
    }
    if (library == nullptr)
        return false;
    LOAD(g_main_loop_new);
    LOAD(g_main_loop_run);
    LOAD(g_main_loop_quit);
    LOAD(g_unix_fd_add);
    LOAD(g_signal_connect_data);
    LOAD(g_object_new);
    LOAD(g_list_free_full);
    LOAD(gtk_window_set_title);
    LOAD(gtk_window_set_default_size);
    LOAD(gtk_window_present);
    LOAD(webkit_web_view_get_uri);
    LOAD(webkit_web_view_load_uri);
    LOAD(webkit_web_view_stop_loading);
    LOAD(webkit_web_view_get_settings);
    LOAD(webkit_settings_get_user_agent);
    LOAD(webkit_web_view_get_type);
    LOAD(webkit_navigation_policy_decision_get_navigation_action);
    LOAD(webkit_navigation_action_get_request);
    LOAD(webkit_uri_request_get_uri);
    LOAD(webkit_policy_decision_ignore);
    LOAD(webkit_network_proxy_settings_new);
    LOAD(webkit_cookie_manager_get_cookies);
    LOAD(webkit_cookie_manager_get_cookies_finish);
    LOAD(soup_cookie_get_name);
    LOAD(soup_cookie_get_value);
    LOAD(soup_cookie_free);
    if (gtk4) {
        load(gtk4_init_check, "gtk_init_check");
        load(gtk4_window_new, "gtk_window_new");
        load(gtk4_window_set_child, "gtk_window_set_child");
        LOAD(webkit_network_session_new_ephemeral);
        LOAD(webkit_network_session_get_cookie_manager);
        LOAD(webkit_network_session_set_proxy_settings);
    } else {
        load(gtk3_init_check, "gtk_init_check");
        load(gtk3_window_new, "gtk_window_new");
        load(gtk3_container_add, "gtk_container_add");
        load(gtk3_widget_show_all, "gtk_widget_show_all");
        LOAD(webkit_web_context_new_ephemeral);
        LOAD(webkit_web_context_get_cookie_manager);
        LOAD(webkit_web_context_get_website_data_manager);
        load(webkit_website_data_manager_set_network_proxy_settings,
            "webkit_website_data_manager_set_network_proxy_settings", true);
        load(webkit_web_context_set_network_proxy_settings, "webkit_web_context_set_network_proxy_settings",
            webkit_website_data_manager_set_network_proxy_settings != nullptr);
    }
    return !missing;
}

FILE* out = nullptr;
gpointer loop = nullptr;
gpointer view = nullptr;
gpointer window = nullptr;
gpointer cookieManager = nullptr;
std::string title, url, prefix, proxy, input;

bool startsWith(const std::string& text, const std::string& start) { return text.compare(0, start.size(), start) == 0; }

void say(const char* what, const std::string& value = {})
{
    fprintf(out, "%s %s\n", what, value.c_str());
    fflush(out);
}

std::string hostOf(const std::string& address)
{
    const size_t start = address.find("://");
    if (start == std::string::npos)
        return {};
    std::string host = address.substr(start + 3);
    host = host.substr(0, host.find_first_of("/?#"));
    const size_t user = host.rfind('@');
    return user == std::string::npos ? host : host.substr(user + 1);
}

// Where it is goes in the title: the user is about to type a password.
void showTitle()
{
    const char* at = view != nullptr ? webkit_web_view_get_uri(view) : nullptr;
    const std::string host = hostOf(at != nullptr ? at : url);
    gtk_window_set_title(window, (host.empty() ? title : title + " \xE2\x80\x94 " + host).c_str());
}

// Signal handlers.

void loadChanged(gpointer, int event, gpointer)
{
    const char* at = webkit_web_view_get_uri(view);
    const std::string address = at != nullptr ? at : "";
    if (event == 2) // committed
        showTitle();
    else if (event == 3 && !address.empty()) // finished
        say("page", address);
}

gboolean decidePolicy(gpointer, gpointer decision, int type, gpointer)
{
    if (type > 1) // a response, not a navigation (0) or a new window (1)
        return 0;
    gpointer action = webkit_navigation_policy_decision_get_navigation_action(decision);
    const char* to = webkit_uri_request_get_uri(webkit_navigation_action_get_request(action));
    const std::string address = to != nullptr ? to : "";
    if (!prefix.empty() && startsWith(address, prefix)) {
        webkit_policy_decision_ignore(decision);
        webkit_web_view_stop_loading(view);
        say("reached", address);
        return 1;
    }
    const bool page = startsWith(address, "https:") || startsWith(address, "http:");
    if (type == 1) {
        // A window of its own opens in this one.
        webkit_policy_decision_ignore(decision);
        if (page)
            webkit_web_view_load_uri(view, address.c_str());
        return 1;
    }
    // Pages only, and what they are made of: not another app's links.
    if (page || startsWith(address, "about:") || startsWith(address, "blob:") || startsWith(address, "data:"))
        return 0;
    webkit_policy_decision_ignore(decision);
    return 1;
}

gboolean closeRequested(gpointer, gpointer)
{
    g_main_loop_quit(loop);
    return 0;
}

void destroyed(gpointer, gpointer) { g_main_loop_quit(loop); }

void gotCookies(gpointer source, gpointer result, gpointer user)
{
    auto* address = static_cast<std::string*>(user);
    GList* const list = webkit_cookie_manager_get_cookies_finish(source, result, nullptr);
    std::string header;
    for (GList* node = list; node != nullptr; node = node->next) {
        const char* value = soup_cookie_get_value(node->data);
        header += (header.empty() ? "" : "; ") + std::string(soup_cookie_get_name(node->data)) + "="
            + (value != nullptr ? value : "");
    }
    g_list_free_full(list, soup_cookie_free);
    say("cookies", *address + "\t" + header);
    delete address;
}

void open()
{
    if (window != nullptr)
        return;
    // Default, no proxy, custom: WebKitNetworkProxyMode.
    const int proxyMode = proxy.empty() ? 0 : proxy == "direct" ? 1 : 2;
    gpointer proxySettings = proxyMode == 2 ? webkit_network_proxy_settings_new(proxy.c_str(), nullptr) : nullptr;
    if (gtk4) {
        gpointer session = webkit_network_session_new_ephemeral();
        webkit_network_session_set_proxy_settings(session, proxyMode, proxySettings);
        cookieManager = webkit_network_session_get_cookie_manager(session);
        view = g_object_new(webkit_web_view_get_type(), "network-session", session, nullptr);
        window = gtk4_window_new();
        gtk4_window_set_child(window, view);
        g_signal_connect_data(
            window, "close-request", reinterpret_cast<void (*)()>(closeRequested), nullptr, nullptr, 0);
    } else {
        gpointer context = webkit_web_context_new_ephemeral();
        if (webkit_website_data_manager_set_network_proxy_settings != nullptr)
            webkit_website_data_manager_set_network_proxy_settings(
                webkit_web_context_get_website_data_manager(context), proxyMode, proxySettings);
        else
            webkit_web_context_set_network_proxy_settings(context, proxyMode, proxySettings);
        cookieManager = webkit_web_context_get_cookie_manager(context);
        view = g_object_new(webkit_web_view_get_type(), "web-context", context, nullptr);
        window = gtk3_window_new(0);
        gtk3_container_add(window, view);
        g_signal_connect_data(window, "destroy", reinterpret_cast<void (*)()>(destroyed), nullptr, nullptr, 0);
    }
    g_signal_connect_data(view, "load-changed", reinterpret_cast<void (*)()>(loadChanged), nullptr, nullptr, 0);
    g_signal_connect_data(view, "decide-policy", reinterpret_cast<void (*)()>(decidePolicy), nullptr, nullptr, 0);
    gtk_window_set_default_size(window, 900, 750);
    showTitle();
    if (!gtk4)
        gtk3_widget_show_all(window);
    gtk_window_present(window);
    const char* agent = webkit_settings_get_user_agent(webkit_web_view_get_settings(view));
    say("agent", agent != nullptr ? agent : "");
    webkit_web_view_load_uri(view, url.c_str());
}

void handle(const std::string& line)
{
    const size_t space = line.find(' ');
    const std::string what = line.substr(0, space);
    const std::string value = space == std::string::npos ? "" : line.substr(space + 1);
    if (what == "title")
        title = value;
    else if (what == "url")
        url = value;
    else if (what == "prefix")
        prefix = value;
    else if (what == "proxy")
        proxy = value;
    else if (what == "open")
        open();
    else if (what == "raise" && window != nullptr)
        gtk_window_present(window);
    else if (what == "cookies" && cookieManager != nullptr)
        webkit_cookie_manager_get_cookies(cookieManager, value.c_str(), nullptr, gotCookies, new std::string(value));
}

gboolean readInput(int fd, int, gpointer)
{
    char buffer[4096];
    const ssize_t count = read(fd, buffer, sizeof buffer);
    if (count <= 0) {
        // The app is done with it, or gone: not the user's closing it.
        g_main_loop_quit(loop);
        _exit(0);
    }
    input.append(buffer, size_t(count));
    size_t end;
    while ((end = input.find('\n')) != std::string::npos) {
        const std::string line = input.substr(0, end);
        input.erase(0, end + 1);
        handle(line);
    }
    return 1;
}

} // namespace

int main(int argc, char** argv)
{
    if (!loadLibrary())
        return 1;
    if (argc > 1 && strcmp(argv[1], "--check") == 0)
        return 0;
    // Stdout is for the app alone: what the libraries print goes to stderr.
    out = fdopen(fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3), "w");
    dup2(STDERR_FILENO, STDOUT_FILENO);
    // Drawn without the GPU's buffers, which leave the window blank with some
    // drivers (NVIDIA's); a sign-in page needs no speed.
    setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", 0);
    if (gtk4 ? !gtk4_init_check() : !gtk3_init_check(nullptr, nullptr)) {
        fprintf(stderr, "cloudmus-signin-webkit: no display\n");
        return 1;
    }
    loop = g_main_loop_new(nullptr, 0);
    g_unix_fd_add(STDIN_FILENO, 1 | 8 | 16, readInput, nullptr); // in, error, hang-up
    g_main_loop_run(loop);
    say("closed");
    return 0;
}
