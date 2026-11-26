#include "metrics.h"
#include "resource.h"
#include "startup.h"
#include "taskbar.h"

#include <shellapi.h>
#include <windowsx.h>

#include <string_view>

namespace {

constexpr UINT_PTR refreshTimer = 1;
constexpr UINT refreshPeriodMs = 1'000;
constexpr UINT trayCallback = WM_APP + 1;
constexpr UINT windowOrderChanged = WM_APP + 2;
constexpr UINT trayIconId = 1;
constexpr UINT exitCommand = 1;

struct Application {
    MetricsSampler sampler;
    TaskbarView view;
    Metrics metrics;
    UINT taskbarCreated;
    HICON trayIcon{};
    bool trayAdded{};
    bool trayVersion4{};
};

// Zdarzenia WinEvent trafiają do wątku, na którym zarejestrowano nasłuch.
thread_local HWND observedOverlay{};

void CALLBACK onWindowOrderChanged(HWINEVENTHOOK, DWORD event, HWND window, LONG objectId,
    LONG childId, DWORD, DWORD) {
    if (!observedOverlay || childId != CHILDID_SELF) {
        return;
    }

    if (event == EVENT_OBJECT_REORDER) {
        // Zmiana kolejności okien najwyższego poziomu jest zdarzeniem klienta pulpitu.
        const bool windowContainer = objectId == OBJID_WINDOW || objectId == OBJID_CLIENT;
        if (!windowContainer || (window != GetDesktopWindow()
            && window != FindWindowW(L"Shell_TrayWnd", nullptr))) {
            return;
        }
    } else if (objectId != OBJID_WINDOW) {
        return;
    }
    PostMessageW(observedOverlay, windowOrderChanged, 0, 0);
}

NOTIFYICONDATAW trayData(HWND window) {
    NOTIFYICONDATAW info{};
    info.cbSize = sizeof(info);
    info.hWnd = window;
    info.uID = trayIconId;
    return info;
}

// Ikonę przywracamy po restarcie Explorera oraz ponawiamy rejestrację, gdy pasek jeszcze startuje.
void ensureTrayIcon(HWND window, Application& app) {
    if (app.trayAdded || !app.trayIcon) {
        return;
    }
    auto info = trayData(window);
    info.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    info.uCallbackMessage = trayCallback;
    info.hIcon = app.trayIcon;
    wcscpy_s(info.szTip, L"Scrapper");
    app.trayAdded = Shell_NotifyIconW(NIM_ADD, &info) != FALSE;
    if (app.trayAdded) {
        info.uVersion = NOTIFYICON_VERSION_4;
        app.trayVersion4 = Shell_NotifyIconW(NIM_SETVERSION, &info) != FALSE;
    }
}

void showTrayMenu(HWND window, POINT point) {
    const HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    if (AppendMenuW(menu, MF_STRING, exitCommand, L"Zakończ")) {
        SetForegroundWindow(window);
        const UINT command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
            point.x, point.y, 0, window, nullptr);
        PostMessageW(window, WM_NULL, 0, 0);
        if (command == exitCommand) {
            PostMessageW(window, WM_CLOSE, 0, 0);
        }
    }
    DestroyMenu(menu);
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }

    auto* app = reinterpret_cast<Application*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (app && message == WM_TIMER && wParam == refreshTimer) {
        ensureTrayIcon(window, *app);
        app->metrics = app->sampler.sample();
        app->view.update(window, app->metrics);
        return 0;
    }

    if (app && message == windowOrderChanged) {
        app->view.restoreZOrder(window);
        return 0;
    }

    if (app && message == trayCallback) {
        const UINT event = LOWORD(lParam);
        if (app->trayVersion4 ? event == WM_CONTEXTMENU : event == WM_RBUTTONUP) {
            POINT point{};
            if (app->trayVersion4) {
                point = {GET_X_LPARAM(wParam), GET_Y_LPARAM(wParam)};
                showTrayMenu(window, point);
            } else if (GetCursorPos(&point)) {
                showTrayMenu(window, point);
            }
        }
        return 0;
    }

    if (app && app->taskbarCreated != 0 && message == app->taskbarCreated) {
        auto info = trayData(window);
        Shell_NotifyIconW(NIM_DELETE, &info);
        app->trayAdded = false;
        ensureTrayIcon(window, *app);
        app->view.refreshLayout();
        return 0;
    }

    if (app && (message == WM_DISPLAYCHANGE || message == WM_DPICHANGED
        || message == WM_SETTINGCHANGE || message == WM_THEMECHANGED)) {
        // Rozkład przeliczamy przy najbliższej próbce, kiedy Explorer zakończy zmianę.
        app->view.refreshLayout();
    }

    if (message == WM_DESTROY) {
        if (app && app->trayAdded) {
            auto info = trayData(window);
            Shell_NotifyIconW(NIM_DELETE, &info);
        }
        KillTimer(window, refreshTimer);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

int runMonitor(HINSTANCE instance) {
    Application app{.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated")};
    app.trayIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_SCRAPPER),
        IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    WNDCLASSEXW windowClass{
        .cbSize = sizeof(windowClass),
        .lpfnWndProc = windowProc,
        .hInstance = instance,
        .hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_SCRAPPER)),
        .lpszClassName = overlayWindowClass,
    };
    if (!RegisterClassExW(&windowClass)) {
        return 1;
    }

    const HWND window = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        overlayWindowClass, L"Scrapper", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, &app);
    if (!window) {
        return 1;
    }
    if (!SetTimer(window, refreshTimer, refreshPeriodMs, nullptr)) {
        DestroyWindow(window);
        return 1;
    }

    ensureTrayIcon(window, app);
    app.metrics = app.sampler.sample();
    app.view.update(window, app.metrics);

    // Kliknięcie paska może przenieść go nad nakładkę pomiędzy próbkami.
    observedOverlay = window;
    constexpr DWORD hookFlags = WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS;
    const HWINEVENTHOOK foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, onWindowOrderChanged, 0, 0, hookFlags);
    const HWINEVENTHOOK reorderHook = SetWinEventHook(EVENT_OBJECT_REORDER, EVENT_OBJECT_REORDER,
        nullptr, onWindowOrderChanged, 0, 0, hookFlags);

    MSG message{};
    int result = 0;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    observedOverlay = nullptr;
    if (reorderHook) {
        UnhookWinEvent(reorderHook);
    }
    if (foregroundHook) {
        UnhookWinEvent(foregroundHook);
    }
    if (result == -1) {
        DestroyWindow(window);
        return 1;
    }
    return static_cast<int>(message.wParam);
}

void showAutostartError(HRESULT status) {
    wchar_t text[160]{};
    swprintf_s(text, L"Nie udało się zmienić autostartu (kod 0x%08lX).",
        static_cast<unsigned long>(status));
    MessageBoxW(nullptr, text, L"Scrapper", MB_OK | MB_ICONERROR);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return 1;
    }
    const std::wstring_view option = argc == 2 ? std::wstring_view{argv[1]} : std::wstring_view{};
    const bool enableAutostart = option == L"--enable-autostart";
    const bool disableAutostart = option == L"--disable-autostart";
    const bool stop = option == L"--stop";
    LocalFree(argv);

    if (stop) {
        const HWND window = FindWindowW(overlayWindowClass, nullptr);
        return !window || PostMessageW(window, WM_CLOSE, 0, 0) ? 0 : 1;
    }
    if (argc != 1 && !enableAutostart && !disableAutostart) {
        MessageBoxW(nullptr, L"Dostępne opcje: --enable-autostart, --disable-autostart, --stop",
            L"Scrapper", MB_OK | MB_ICONINFORMATION);
        return 2;
    }

    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com)) {
        return 1;
    }

    int result = 0;
    if (enableAutostart || disableAutostart) {
        const HRESULT status = setAutostart(enableAutostart);
        if (FAILED(status)) {
            showAutostartError(status);
            result = 1;
        }
    } else {
        const HANDLE singleton = CreateMutexW(nullptr, FALSE, L"Local\\ScrapperTaskbarMonitor");
        if (!singleton) {
            result = 1;
        } else {
            if (GetLastError() != ERROR_ALREADY_EXISTS) {
                result = runMonitor(instance);
            }
            CloseHandle(singleton);
        }
    }
    CoUninitialize();
    return result;
}
