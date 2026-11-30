#pragma once
#include <windows.h>
#include <map>
#include <string>

namespace replay {
// Colours of each theme, from frontend/app.css (Original) and frontend/themes.css. Keep them in step with those files.
struct ThemePalette {
    COLORREF card, raise, line, text, dim, accent, green, warning, red;
};

inline constexpr COLORREF rgb_hex(unsigned value) {
    return RGB((value >> 16) & 255, (value >> 8) & 255, value & 255);
}

inline const ThemePalette& theme_palette(const std::string& theme) {
    static const std::map<std::string, ThemePalette> palettes{
        {"original", {rgb_hex(0x121924), rgb_hex(0x1f2a38), rgb_hex(0x344254), rgb_hex(0xf5f7fc), rgb_hex(0x8e9db2), rgb_hex(0x6bb6ff), rgb_hex(0x70dfad), rgb_hex(0xd3bd8b), rgb_hex(0xee8293)}},
        {"mono",     {rgb_hex(0x161616), rgb_hex(0x262626), rgb_hex(0x3e3e3e), rgb_hex(0xf2f2f2), rgb_hex(0x9c9c9c), rgb_hex(0xffffff), rgb_hex(0x70dfad), rgb_hex(0xd3bd8b), rgb_hex(0xee8293)}},
        {"light",    {rgb_hex(0xffffff), rgb_hex(0xe4e8ee), rgb_hex(0x8a94a3), rgb_hex(0x0e151f), rgb_hex(0x566173), rgb_hex(0x0061ba), rgb_hex(0x17734a), rgb_hex(0x875600), rgb_hex(0xbe2d47)}},
        {"rose",     {rgb_hex(0x1e1619), rgb_hex(0x31252a), rgb_hex(0x4b3c42), rgb_hex(0xfaf6f7), rgb_hex(0xa7969d), rgb_hex(0xf48eb6), rgb_hex(0x6fe0b4), rgb_hex(0xdccd6c), rgb_hex(0xff916b)}},
        {"amethyst", {rgb_hex(0x191721), rgb_hex(0x292734), rgb_hex(0x413e4f), rgb_hex(0xf7f6fb), rgb_hex(0x9c99ac), rgb_hex(0xb6a1f5), rgb_hex(0x70dfad), rgb_hex(0xd3bd8b), rgb_hex(0xee8293)}},
        {"ember",    {rgb_hex(0x1d1713), rgb_hex(0x2f2722), rgb_hex(0x493f38), rgb_hex(0xf9f6f5), rgb_hex(0xa59992), rgb_hex(0xfb9363), rgb_hex(0x62dfb9), rgb_hex(0xe2d35f), rgb_hex(0xf47fae)}}};
    const auto found = palettes.find(theme);
    return found == palettes.end() ? palettes.at("original") : found->second;
}
}
