#pragma once
#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>

namespace replay {
// Extracts a 32-bit straight-alpha ARGB GDI+ bitmap from an HICON without using Gdiplus::Bitmap::FromHICON
// (which ignores the 32-bit alpha channel in favor of the 1-bit mask and turns transparent pixels black).
inline std::unique_ptr<Gdiplus::Bitmap> bitmap_from_icon_rgba(HICON icon) {
    if (!icon) return nullptr;
    ICONINFO ii{};
    if (!GetIconInfo(icon, &ii)) return nullptr;
    BITMAP bm{};
    if (!ii.hbmColor || !GetObjectW(ii.hbmColor, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        if (ii.hbmColor) DeleteObject(ii.hbmColor);
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
        return nullptr;
    }
    const int w = bm.bmWidth, h = bm.bmHeight;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    std::vector<BYTE> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    const HDC dc = GetDC(nullptr);
    const int got = GetDIBits(dc, ii.hbmColor, 0, static_cast<UINT>(h), pixels.data(), &bmi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (!got) return nullptr;

    auto bmp = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
    Gdiplus::BitmapData bd{};
    Gdiplus::Rect rect(0, 0, w, h);
    if (bmp->LockBits(&rect, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &bd) != Gdiplus::Ok) return nullptr;
    for (int y = 0; y < h; ++y) {
        std::memcpy(static_cast<BYTE*>(bd.Scan0) + static_cast<size_t>(y) * static_cast<size_t>(bd.Stride),
                    pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4,
                    static_cast<size_t>(w) * 4);
    }
    bmp->UnlockBits(&bd);
    return bmp;
}

// Converts any GDI+ bitmap into a 32-bit straight-alpha Win32 HICON with an all-zero 1-bit mask,
// avoiding Gdiplus::Bitmap::GetHICON() alpha/mask artifacts in the Windows system tray.
inline HICON hicon_from_bitmap(Gdiplus::Bitmap& bmp) {
    const int w = static_cast<int>(bmp.GetWidth()), h = static_cast<int>(bmp.GetHeight());
    if (w <= 0 || h <= 0) return nullptr;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const HDC dc = GetDC(nullptr);
    const HBITMAP color = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    if (!color || !bits) {
        if (color) DeleteObject(color);
        return nullptr;
    }
    Gdiplus::BitmapData bd{};
    Gdiplus::Rect rect(0, 0, w, h);
    if (bmp.LockBits(&rect, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        for (int y = 0; y < h; ++y) {
            std::memcpy(static_cast<BYTE*>(bits) + static_cast<size_t>(y) * static_cast<size_t>(w) * 4,
                        static_cast<const BYTE*>(bd.Scan0) + static_cast<size_t>(y) * static_cast<size_t>(bd.Stride),
                        static_cast<size_t>(w) * 4);
        }
        bmp.UnlockBits(&bd);
    }
    const size_t mask_stride = static_cast<size_t>((w + 31) / 32) * 4;
    std::vector<BYTE> mask_bits(mask_stride * static_cast<size_t>(h), 0);
    const HBITMAP mask = CreateBitmap(w, h, 1, 1, mask_bits.data());
    HICON out = nullptr;
    if (mask) {
        ICONINFO ii{};
        ii.fIcon = TRUE;
        ii.hbmMask = mask;
        ii.hbmColor = color;
        out = CreateIconIndirect(&ii);
        DeleteObject(mask);
    }
    DeleteObject(color);
    return out;
}
}
