#pragma once

#include "metrics.h"

#include <objbase.h>
#include <uiautomation.h>
#include <wrl/client.h>

#include <cstdint>
#include <optional>
#include <vector>

inline constexpr wchar_t overlayWindowClass[] = L"ScrapperTaskbarOverlay";

// Wyświetla nieaktywne okno warstwowe wyłącznie wewnątrz głównego paska zadań.
// Geometrię kontrolek odczytuje z Explorera przez UI Automation.
class TaskbarView {
public:
    TaskbarView();
    ~TaskbarView();

    TaskbarView(const TaskbarView&) = delete;
    TaskbarView& operator=(const TaskbarView&) = delete;

    void update(HWND window, const Metrics& metrics);
    void refreshLayout();
    void restoreZOrder(HWND window);

private:
    bool readControls(HWND taskbar, const RECT& area);
    bool prepareDrawing(int dpi, int lineHeight);
    bool show(HWND window, const RECT& area, const Metrics& metrics, int lineHeight);
    void hide(HWND window);

    Microsoft::WRL::ComPtr<IUIAutomation> automation_;
    Microsoft::WRL::ComPtr<IUIAutomationCondition> visibleElements_;
    Microsoft::WRL::ComPtr<IUIAutomationCacheRequest> cache_;
    std::vector<RECT> controls_;
    std::vector<RECT> pendingControls_;
    HWND lastTaskbar_{};
    RECT lastBarArea_{};
    ULONGLONG nextLayoutCheck_{};
    ULONGLONG lastLayoutRead_{};
    bool layoutReady_{};

    HANDLE interFont_{};
    HDC drawing_{};
    HFONT font_{};
    HBITMAP bitmap_{};
    std::uint32_t* pixels_{};
    SIZE bitmapSize_{};
    int fontHeight_{};
    int textWidth_{};

    bool shown_{};
    RECT lastArea_{};
    Metrics lastMetrics_{};
    COLORREF lastColor_{};
    int lastFontHeight_{};
};
