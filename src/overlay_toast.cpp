#include "overlay_toast.hpp"
#include "icon_util.hpp"
#include "platform.hpp"
#include "theme_palette.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <objidl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>

namespace replay {
namespace {
constexpr wchar_t toast_class_name[] = L"OBSReplay.OverlayToast";
constexpr UINT_PTR anim_timer_id = 1;
constexpr int logical_pad = 6;
constexpr int logical_card_width = 334;
constexpr int logical_card_height = 66;
constexpr int logical_width = logical_card_width + logical_pad * 2;
constexpr int logical_height = logical_card_height + logical_pad * 2;
constexpr int logical_margin = 16;
constexpr int hold_ms = 3400;
constexpr int fade_in_ms = 180;
constexpr int fade_out_ms = 240;

Gdiplus::Color gdip(COLORREF c, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(c), GetGValue(c), GetBValue(c));
}

void add_round_rect(Gdiplus::GraphicsPath& path, Gdiplus::REAL x, Gdiplus::REAL y, Gdiplus::REAL w, Gdiplus::REAL h, Gdiplus::REAL r) {
    const Gdiplus::REAL d = r * 2.0f;
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

UINT monitor_dpi(HMONITOR monitor) {
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static const Fn fn = []() -> Fn {
        if (const HMODULE mod = LoadLibraryW(L"shcore.dll")) {
            return reinterpret_cast<Fn>(GetProcAddress(mod, "GetDpiForMonitor"));
        }
        return nullptr;
    }();
    UINT x = 96, y = 96;
    if (fn && SUCCEEDED(fn(monitor, 0 /* MDT_EFFECTIVE_DPI */, &x, &y)) && x > 0) return x;
    return 96;
}

bool window_covers_monitor(HWND fg, const RECT& mon) {
    if (!fg || !IsWindowVisible(fg)) return false;
    RECT r{};
    if (!GetWindowRect(fg, &r)) return false;
    return r.left <= mon.left && r.top <= mon.top && r.right >= mon.right && r.bottom >= mon.bottom;
}
}

struct OverlayToast::Impl {
    enum class Phase { hidden, fade_in, hold, fade_out };
    HWND hwnd = nullptr;
    ULONG_PTR gdip_token = 0;
    bool gdip_ready = false;
    bool class_registered = false;
    HBITMAP dib = nullptr;
    void* dib_bits = nullptr;
    int dib_w = 0, dib_h = 0;
    int target_x = 0, target_y = 0;
    int dpi = 96;
    Phase phase = Phase::hidden;
    std::chrono::steady_clock::time_point phase_started{};
    OverlayToastData current;

    int px(int logical) const { return MulDiv(logical, dpi, 96); }

    Impl() {
        Gdiplus::GdiplusStartupInput input;
        gdip_ready = Gdiplus::GdiplusStartup(&gdip_token, &input, nullptr) == Gdiplus::Ok;
    }

    ~Impl() {
        if (hwnd) {
            KillTimer(hwnd, anim_timer_id);
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        free_dib();
        if (class_registered) UnregisterClassW(toast_class_name, GetModuleHandleW(nullptr));
        if (gdip_ready) Gdiplus::GdiplusShutdown(gdip_token);
    }

    void free_dib() {
        if (dib) { DeleteObject(dib); dib = nullptr; dib_bits = nullptr; dib_w = 0; dib_h = 0; }
    }

    bool ensure_window() {
        if (hwnd) return true;
        const HINSTANCE mod = GetModuleHandleW(nullptr);
        if (!class_registered) {
            WNDCLASSEXW wc{sizeof(wc)};
            wc.lpfnWndProc = wnd_proc;
            wc.hInstance = mod;
            wc.lpszClassName = toast_class_name;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            class_registered = RegisterClassExW(&wc) != 0;
            if (!class_registered) return false;
        }
        hwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
            toast_class_name, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, mod, this);
        if (!hwnd) return false;
        // Prevent Windows 11 DWM from painting a rectangular frame, shadow, or corner mask around our layered surface.
        const int ncrp = 1 /* DWMNCRP_DISABLED */;
        DwmSetWindowAttribute(hwnd, 2 /* DWMWA_NCRENDERING_POLICY */, &ncrp, sizeof(ncrp));
        const BOOL no_transitions = TRUE;
        DwmSetWindowAttribute(hwnd, 3 /* DWMWA_TRANSITIONS_FORCEDISABLED */, &no_transitions, sizeof(no_transitions));
        const int corners = 1 /* DWMWCP_DONOTROUND */;
        DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corners, sizeof(corners));
        return true;
    }

    void render_bitmap() {
        if (!gdip_ready) return;
        const int w = px(logical_width), h = px(logical_height);
        if (w != dib_w || h != dib_h || !dib) {
            free_dib();
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w;
            bmi.bmiHeader.biHeight = -h;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            const HDC screen = GetDC(nullptr);
            dib = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &dib_bits, nullptr, 0);
            ReleaseDC(nullptr, screen);
            if (!dib || !dib_bits) { free_dib(); return; }
            dib_w = w; dib_h = h;
        }
        std::memset(dib_bits, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        Gdiplus::Bitmap surface(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(dib_bits));
        Gdiplus::Graphics g(&surface);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

        const auto& c = theme_palette(current.theme);
        const auto real = [&](int v) { return static_cast<Gdiplus::REAL>(px(v)); };
        const Gdiplus::REAL cx = real(logical_pad);
        const Gdiplus::REAL cy = real(logical_pad);
        const Gdiplus::REAL cw = real(logical_card_width);
        const Gdiplus::REAL ch = real(logical_card_height);
        const Gdiplus::REAL radius = real(12);

        // Soft per-pixel alpha drop shadow within the transparent padding around the rounded pill.
        for (int s = 3; s >= 1; --s) {
            const Gdiplus::REAL spread = real(s);
            Gdiplus::GraphicsPath shadow;
            add_round_rect(shadow, cx - spread * 0.5f, cy + spread * 0.4f, cw + spread, ch + spread, radius + spread * 0.5f);
            Gdiplus::SolidBrush shadow_brush(Gdiplus::Color(static_cast<BYTE>(22 - s * 5), 0, 0, 0));
            g.FillPath(&shadow_brush, &shadow);
        }

        Gdiplus::GraphicsPath card;
        add_round_rect(card, cx, cy, cw, ch, radius);
        Gdiplus::SolidBrush fill(gdip(c.card, 240));
        g.FillPath(&fill, &card);
        Gdiplus::Pen border(gdip(current.success ? c.line : c.red, current.success ? 215 : 210), 1.2f);
        g.DrawPath(&border, &card);

        // App icon (lossless 32-bit RGBA) with clean status dot on the left.
        const int icon_size = px(28);
        const int icon_x = px(logical_pad + 14);
        const int icon_y = px(logical_pad) + (px(logical_card_height) - icon_size) / 2;
        if (HICON app_icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, icon_size, icon_size, LR_DEFAULTCOLOR))) {
            std::unique_ptr<Gdiplus::Bitmap> bmp = bitmap_from_icon_rgba(app_icon);
            if (bmp) g.DrawImage(bmp.get(), icon_x, icon_y, icon_size, icon_size);
            DestroyIcon(app_icon);
        }

        const Gdiplus::REAL dot_d = real(10);
        const Gdiplus::REAL dot_x = static_cast<Gdiplus::REAL>(icon_x + icon_size) - dot_d + real(2);
        const Gdiplus::REAL dot_y = static_cast<Gdiplus::REAL>(icon_y + icon_size) - dot_d + real(2);
        Gdiplus::SolidBrush dot_ring(gdip(c.card, 255));
        Gdiplus::SolidBrush dot_fill(gdip(current.success ? c.green : c.red, 255));
        g.FillEllipse(&dot_ring, dot_x - 1.5f, dot_y - 1.5f, dot_d + 3.0f, dot_d + 3.0f);
        g.FillEllipse(&dot_fill, dot_x, dot_y, dot_d, dot_d);

        // Text stack: title + detail.
        const Gdiplus::REAL text_left = static_cast<Gdiplus::REAL>(icon_x + icon_size) + real(13);
        const Gdiplus::REAL text_width = (cx + cw) - text_left - real(14);
        Gdiplus::FontFamily family(L"Segoe UI");
        Gdiplus::Font title_font(&family, real(13), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font detail_font(&family, real(12), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush title_brush(gdip(c.text));
        Gdiplus::SolidBrush detail_brush(gdip(c.dim));

        Gdiplus::StringFormat fmt;
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);

        if (!current.detail.empty()) {
            g.DrawString(current.title.c_str(), -1, &title_font, Gdiplus::RectF(text_left, cy + real(12), text_width, real(20)), &fmt, &title_brush);
            g.DrawString(current.detail.c_str(), -1, &detail_font, Gdiplus::RectF(text_left, cy + real(33), text_width, real(20)), &fmt, &detail_brush);
        } else {
            g.DrawString(current.title.c_str(), -1, &title_font, Gdiplus::RectF(text_left, cy, text_width, ch), &fmt, &title_brush);
        }
    }

    void assert_topmost(bool show_now) {
        if (!hwnd) return;
        UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE;
        if (show_now && !IsWindowVisible(hwnd)) flags |= SWP_SHOWWINDOW;
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, flags);
    }

    void present(BYTE alpha, int y_offset) {
        if (!hwnd || !dib) return;
        const HDC screen = GetDC(nullptr);
        const HDC mem = CreateCompatibleDC(screen);
        const HGDIOBJ old = SelectObject(mem, dib);
        POINT dst{target_x, target_y + y_offset};
        SIZE sz{dib_w, dib_h};
        POINT src{0, 0};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
        UpdateLayeredWindow(hwnd, screen, &dst, &sz, mem, &src, 0, &blend, ULW_ALPHA);
        SelectObject(mem, old);
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        assert_topmost(true);
    }

    void compute_position() {
        const HWND fg = GetForegroundWindow();
        const HMONITOR mon = fg ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST) : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        dpi = static_cast<int>(monitor_dpi(mon));
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(mon, &info);
        const RECT& bounds = window_covers_monitor(fg, info.rcMonitor) ? info.rcMonitor : info.rcWork;
        const int w = px(logical_width), h = px(logical_height), m = px(logical_margin) - px(logical_pad);
        const bool left = current.position == "top-left" || current.position == "bottom-left";
        const bool bottom = current.position == "bottom-left" || current.position == "bottom-right";
        target_x = left ? (bounds.left + m) : (bounds.right - w - m);
        target_y = bottom ? (bounds.bottom - h - m) : (bounds.top + m);
    }

    void show(const OverlayToastData& data) {
        if (headless_mode()) return;
        if (!ensure_window()) return;
        current = data;
        compute_position();
        render_bitmap();
        if (!dib) return;
        phase_started = std::chrono::steady_clock::now();
        if (current.animate) {
            phase = Phase::fade_in;
            const int slide = (current.position.starts_with("bottom") ? 1 : -1) * px(10);
            present(1, slide);
            SetTimer(hwnd, anim_timer_id, 16, nullptr);
        } else {
            phase = Phase::hold;
            present(255, 0);
            SetTimer(hwnd, anim_timer_id, 50, nullptr);
        }
    }

    void hide() {
        if (!hwnd) return;
        KillTimer(hwnd, anim_timer_id);
        phase = Phase::hidden;
        ShowWindow(hwnd, SW_HIDE);
    }

    void on_timer() {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - phase_started).count();
        const int slide_dir = current.position.starts_with("bottom") ? 1 : -1;
        if (phase == Phase::fade_in) {
            const double t = std::clamp(static_cast<double>(elapsed) / fade_in_ms, 0.0, 1.0);
            const double ease = 1.0 - std::pow(1.0 - t, 3.0);
            const BYTE alpha = static_cast<BYTE>(std::lround(ease * 255.0));
            const int offset = static_cast<int>(std::lround((1.0 - ease) * px(10))) * slide_dir;
            present(alpha, offset);
            if (t >= 1.0) {
                phase = Phase::hold;
                phase_started = std::chrono::steady_clock::now();
                SetTimer(hwnd, anim_timer_id, 50, nullptr);
            }
        } else if (phase == Phase::hold) {
            // Re-assert topmost Z-order so fullscreen/borderless or other topmost apps never bury the toast.
            assert_topmost(false);
            if (elapsed >= hold_ms) {
                if (!current.animate) { hide(); return; }
                phase = Phase::fade_out;
                phase_started = std::chrono::steady_clock::now();
                SetTimer(hwnd, anim_timer_id, 16, nullptr);
            }
        } else if (phase == Phase::fade_out) {
            const double t = std::clamp(static_cast<double>(elapsed) / fade_out_ms, 0.0, 1.0);
            const double ease = t * t;
            const BYTE alpha = static_cast<BYTE>(std::lround((1.0 - ease) * 255.0));
            const int offset = static_cast<int>(std::lround(ease * px(8))) * slide_dir;
            present(alpha, offset);
            if (t >= 1.0) hide();
        }
    }

    static LRESULT CALLBACK wnd_proc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_CREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(wnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return 0;
        }
        auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(wnd, GWLP_USERDATA));
        if (!self) return DefWindowProcW(wnd, msg, wp, lp);
        if (msg == WM_TIMER && wp == anim_timer_id) { self->on_timer(); return 0; }
        if (msg == WM_ERASEBKGND) return 1;
        if (msg == WM_PAINT) { PAINTSTRUCT ps; BeginPaint(wnd, &ps); EndPaint(wnd, &ps); return 0; }
        if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if (msg == WM_NCHITTEST) return HTTRANSPARENT;
        return DefWindowProcW(wnd, msg, wp, lp);
    }
};

OverlayToast::OverlayToast() : impl_(std::make_unique<Impl>()) {}
OverlayToast::~OverlayToast() = default;
void OverlayToast::show(const OverlayToastData& data) { impl_->show(data); }
void OverlayToast::hide() { impl_->hide(); }
}
