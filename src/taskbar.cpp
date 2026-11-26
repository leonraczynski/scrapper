#include "taskbar.h"
#include "resource.h"

#include <dwmapi.h>

#include <algorithm>
#include <array>
#include <cwchar>
#include <iterator>

namespace {

using Microsoft::WRL::ComPtr;

bool isTaskbarAboveOverlay(HWND taskbar, HWND overlay) {
    // Explorer może ponownie podnieść pasek, mimo że nakładka nadal ma WS_EX_TOPMOST.
    for (HWND window = GetWindow(overlay, GW_HWNDPREV); window;
        window = GetWindow(window, GW_HWNDPREV)) {
        if (window == taskbar) {
            return true;
        }
    }
    return false;
}

bool isTaskbarControl(CONTROLTYPEID type) {
    switch (type) {
    case UIA_ButtonControlTypeId:
    case UIA_CheckBoxControlTypeId:
    case UIA_ComboBoxControlTypeId:
    case UIA_EditControlTypeId:
    case UIA_HyperlinkControlTypeId:
    case UIA_ListItemControlTypeId:
    case UIA_MenuItemControlTypeId:
    case UIA_SplitButtonControlTypeId:
    case UIA_TabItemControlTypeId:
    case UIA_TextControlTypeId:
        return true;
    default:
        return false;
    }
}

bool isFullscreenOnMonitor(HWND taskbar, HMONITOR monitor, const RECT& bounds) {
    const HWND active = GetForegroundWindow();
    if (!active || active == taskbar || active == GetShellWindow()
        || active == GetDesktopWindow() || MonitorFromWindow(active, MONITOR_DEFAULTTONULL) != monitor) {
        return false;
    }

    RECT window{};
    if (FAILED(DwmGetWindowAttribute(active, DWMWA_EXTENDED_FRAME_BOUNDS, &window, sizeof(window)))
        && !GetWindowRect(active, &window)) {
        return false;
    }
    return window.left <= bounds.left && window.top <= bounds.top
        && window.right >= bounds.right && window.bottom >= bounds.bottom;
}

// Zachowuje odstęp od kontrolek paska. Gdy po lewej brak miejsca, widok pozostaje ukryty.
std::optional<LONG> leftmostGap(const RECT& bar, const std::vector<RECT>& controls,
    int textWidth, int padding) {
    LONG left = bar.left + padding;
    const LONG limit = bar.left + (bar.right - bar.left) / 2;
    for (const auto& control : controls) {
        if (left + textWidth <= control.left - padding) {
            break;
        }
        left = std::max(left, control.right + padding);
    }
    return left + textWidth <= limit ? std::optional{left} : std::nullopt;
}

COLORREF taskbarTextColor() {
    HIGHCONTRASTW contrast{sizeof(contrast)};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0)
        && (contrast.dwFlags & HCF_HIGHCONTRASTON)) {
        return GetSysColor(COLOR_WINDOWTEXT);
    }

    DWORD light = 0;
    DWORD bytes = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &bytes);
    return light ? RGB(16, 16, 16) : RGB(255, 255, 255);
}

} // namespace

// Rejestruje zasób tylko w tym procesie, bez instalowania czcionki w systemie.
TaskbarView::TaskbarView() {
    const HMODULE module = GetModuleHandleW(nullptr);
    const HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(IDR_INTER_REGULAR), RT_RCDATA);
    if (resource) {
        const HGLOBAL data = LoadResource(module, resource);
        if (void* font = data ? LockResource(data) : nullptr) {
            DWORD fontCount = 0;
            interFont_ = AddFontMemResourceEx(font, SizeofResource(module, resource), nullptr, &fontCount);
        }
    }
}

TaskbarView::~TaskbarView() {
    if (drawing_) {
        DeleteDC(drawing_);
    }
    if (bitmap_) {
        DeleteObject(bitmap_);
    }
    if (font_) {
        DeleteObject(font_);
    }
    if (interFont_) {
        RemoveFontMemResourceEx(interFont_);
    }
}

void TaskbarView::refreshLayout() {
    nextLayoutCheck_ = 0;
}

// Pobiera geometrię zbiorczo, żeby nie wykonywać osobnego wywołania COM dla każdej właściwości.
bool TaskbarView::readControls(HWND taskbar, const RECT& area) {
    pendingControls_.clear();
    if (!cache_) {
        ComPtr<IUIAutomation> automation;
        ComPtr<IUIAutomationCondition> visible;
        ComPtr<IUIAutomationCacheRequest> cache;
        if (FAILED(CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(automation.GetAddressOf())))) {
            return false;
        }

        ComPtr<IUIAutomation2> automation2;
        if (SUCCEEDED(automation.As(&automation2))) {
            automation2->put_ConnectionTimeout(300);
            automation2->put_TransactionTimeout(300);
        }

        VARIANT offscreen{};
        offscreen.vt = VT_BOOL;
        offscreen.boolVal = VARIANT_FALSE;
        if (FAILED(automation->CreatePropertyCondition(UIA_IsOffscreenPropertyId, offscreen, &visible))
            || FAILED(automation->CreateCacheRequest(&cache))
            || FAILED(cache->put_AutomationElementMode(AutomationElementMode_None))
            || FAILED(cache->AddProperty(UIA_ControlTypePropertyId))
            || FAILED(cache->AddProperty(UIA_BoundingRectanglePropertyId))) {
            return false;
        }
        automation_ = std::move(automation);
        visibleElements_ = std::move(visible);
        cache_ = std::move(cache);
    }

    ComPtr<IUIAutomationElement> root;
    ComPtr<IUIAutomationElementArray> elements;
    if (FAILED(automation_->ElementFromHandle(taskbar, &root))
        || FAILED(root->FindAllBuildCache(TreeScope_Descendants, visibleElements_.Get(), cache_.Get(), &elements))
        || !elements) {
        return false;
    }

    int length = 0;
    if (FAILED(elements->get_Length(&length))) {
        return false;
    }

    for (int index = 0; index < length; ++index) {
        ComPtr<IUIAutomationElement> element;
        CONTROLTYPEID type{};
        RECT bounds{};
        RECT clipped{};
        if (SUCCEEDED(elements->GetElement(index, &element))
            && SUCCEEDED(element->get_CachedControlType(&type)) && isTaskbarControl(type)
            && SUCCEEDED(element->get_CachedBoundingRectangle(&bounds))
            && IntersectRect(&clipped, &bounds, &area)) {
            pendingControls_.push_back(clipped);
        }
    }
    if (pendingControls_.empty()) {
        return false;
    }
    std::ranges::sort(pendingControls_, {}, &RECT::left);
    controls_.swap(pendingControls_);
    return true;
}

bool TaskbarView::prepareDrawing(int dpi, int lineHeight) {
    const int height = std::min(MulDiv(12, dpi, 96), lineHeight - 1);
    if (!drawing_) {
        drawing_ = CreateCompatibleDC(nullptr);
        if (!drawing_) {
            return false;
        }
        SetBkMode(drawing_, TRANSPARENT);
        SetTextColor(drawing_, RGB(255, 255, 255));
    }
    if (font_ && fontHeight_ == height) {
        return true;
    }

    const HFONT font = CreateFontW(-height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
        DEFAULT_PITCH, interFont_ ? L"Inter" : L"Segoe UI");
    if (!font) {
        return false;
    }
    const HGDIOBJ previous = SelectObject(drawing_, font);
    if (!previous) {
        DeleteObject(font);
        return false;
    }

    SIZE extent{};
    constexpr wchar_t widest[] = L"RAM 100%";
    if (!GetTextExtentPoint32W(drawing_, widest, static_cast<int>(std::size(widest) - 1), &extent)) {
        SelectObject(drawing_, previous);
        DeleteObject(font);
        return false;
    }
    if (font_) {
        DeleteObject(font_);
    }
    font_ = font;
    fontHeight_ = height;
    textWidth_ = extent.cx + MulDiv(3, dpi, 96);
    return true;
}

void TaskbarView::update(HWND window, const Metrics& metrics) {
    const HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    const HMONITOR monitor = MonitorFromWindow(taskbar, MONITOR_DEFAULTTONULL);
    MONITORINFO monitorInfo{sizeof(monitorInfo)};
    RECT bar{};
    RECT visibleBar{};
    if (!taskbar || !IsWindowVisible(taskbar) || !GetWindowRect(taskbar, &bar)
        || !monitor || !GetMonitorInfoW(monitor, &monitorInfo)
        || !IntersectRect(&visibleBar, &bar, &monitorInfo.rcMonitor) || !EqualRect(&visibleBar, &bar)
        || bar.bottom != monitorInfo.rcMonitor.bottom || bar.right - bar.left <= bar.bottom - bar.top
        || isFullscreenOnMonitor(taskbar, monitor, monitorInfo.rcMonitor)) {
        hide(window);
        return;
    }

    const int dpi = static_cast<int>(GetDpiForWindow(taskbar));
    const int lineHeight = std::min<int>(MulDiv(15, dpi, 96), (bar.bottom - bar.top) / 3);
    if (dpi <= 0 || lineHeight < MulDiv(11, dpi, 96) || !prepareDrawing(dpi, lineHeight)) {
        hide(window);
        return;
    }

    const auto now = GetTickCount64();
    if (taskbar != lastTaskbar_ || !EqualRect(&lastBarArea_, &bar)) {
        layoutReady_ = false;
        lastTaskbar_ = taskbar;
        lastBarArea_ = bar;
        nextLayoutCheck_ = 0;
    }
    if (now >= nextLayoutCheck_) {
        if (readControls(taskbar, bar)) {
            layoutReady_ = true;
            lastLayoutRead_ = now;
            nextLayoutCheck_ = now + 2'000;
        } else {
            // Krótki błąd UI Automation nie unieważnia ostatniego znanego układu.
            layoutReady_ = layoutReady_ && now - lastLayoutRead_ <= 10'000;
            nextLayoutCheck_ = now + 1'000;
        }
    }
    const auto left = leftmostGap(bar, controls_, textWidth_, MulDiv(8, dpi, 96));
    if (!layoutReady_ || !left) {
        hide(window);
        return;
    }

    const int height = lineHeight * (metrics.gpu ? 3 : 2);
    const LONG top = bar.top + (bar.bottom - bar.top - height) / 2;
    const RECT area{*left, top, *left + textWidth_, top + height};
    if (!show(window, area, metrics, lineHeight)) {
        hide(window);
        return;
    }
    restoreZOrder(window);
}

// Reaguje na zmianę kolejności okien bez przeliczania geometrii i przerysowywania tekstu.
void TaskbarView::restoreZOrder(HWND window) {
    if (shown_ && lastTaskbar_ && IsWindowVisible(window) && IsWindowVisible(lastTaskbar_)
        && isTaskbarAboveOverlay(lastTaskbar_, window)) {
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

// Rysuje białą maskę wygładzonych glifów i zmienia ją w piksele z alfą premultiplikowaną.
bool TaskbarView::show(HWND window, const RECT& area, const Metrics& metrics, int lineHeight) {
    const COLORREF color = taskbarTextColor();
    const bool visible = shown_ && IsWindowVisible(window);
    if (visible && EqualRect(&area, &lastArea_) && color == lastColor_
        && fontHeight_ == lastFontHeight_ && metrics == lastMetrics_) {
        return true;
    }

    SIZE size{area.right - area.left, area.bottom - area.top};
    if (!bitmap_ || size.cx != bitmapSize_.cx || size.cy != bitmapSize_.cy) {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size.cx;
        info.bmiHeader.biHeight = -size.cy;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* pixels = nullptr;
        const HBITMAP bitmap = CreateDIBSection(drawing_, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!bitmap) {
            return false;
        }
        if (!SelectObject(drawing_, bitmap)) {
            DeleteObject(bitmap);
            return false;
        }
        if (bitmap_) {
            DeleteObject(bitmap_);
        }
        bitmap_ = bitmap;
        bitmapSize_ = size;
        pixels_ = static_cast<std::uint32_t*>(pixels);
    }

    const auto pixelCount = static_cast<std::size_t>(size.cx) * size.cy;
    std::fill_n(pixels_, pixelCount, 0u);
    const std::array values{metrics.cpu, metrics.ram, metrics.gpu};
    constexpr std::array labels{L"CPU", L"RAM", L"GPU"};
    const int rowCount = metrics.gpu ? 3 : 2;
    for (int row = 0; row < rowCount; ++row) {
        wchar_t text[12]{};
        if (values[row]) {
            swprintf_s(text, L"%ls %d%%", labels[row], *values[row]);
        } else {
            swprintf_s(text, L"%ls --", labels[row]);
        }
        RECT line{0, row * lineHeight, size.cx, (row + 1) * lineHeight};
        DrawTextW(drawing_, text, -1, &line, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    GdiFlush();

    for (std::size_t index = 0; index < pixelCount; ++index) {
        const std::uint32_t alpha = pixels_[index] & 0xff;
        pixels_[index] = (alpha << 24)
            | ((GetRValue(color) * alpha / 255) << 16)
            | ((GetGValue(color) * alpha / 255) << 8)
            | (GetBValue(color) * alpha / 255);
    }

    POINT origin{area.left, area.top};
    POINT source{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (!UpdateLayeredWindow(window, nullptr, &origin, &size, drawing_, &source, 0, &blend, ULW_ALPHA)) {
        return false;
    }
    if (!visible && !SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW)) {
        return false;
    }
    shown_ = true;
    lastArea_ = area;
    lastColor_ = color;
    lastFontHeight_ = fontHeight_;
    lastMetrics_ = metrics;
    return true;
}

void TaskbarView::hide(HWND window) {
    if (shown_) {
        ShowWindow(window, SW_HIDE);
        shown_ = false;
    }
}
