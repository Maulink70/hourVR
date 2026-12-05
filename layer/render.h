// hourVR - draws the clock panel, the alarm banner and the adjustment menu into CPU bitmaps (GDI text).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace hourvr {

struct PixelFormat {
    bool bgra = false; // byte order of the target texture
    bool srgb = true;  // false: the target stores linear values
};

struct Bitmap {
    int width = 0, height = 0;
    std::vector<uint8_t> px; // 4 bytes per pixel, premultiplied alpha
    // Part of the canvas that holds the drawing.
    int usedX = 0, usedY = 0, usedW = 0, usedH = 0;
};

struct PanelContent {
    std::wstring time;
    std::wstring date;  // empty: no date line
    std::wstring alarm; // empty: no alarm line
    bool alarmRed = false;
    uint32_t textColor = 0xFFFFFF;
    int bgOpacity = 60;
    std::wstring font; // font family name

    bool operator==(const PanelContent& o) const {
        return time == o.time && date == o.date && alarm == o.alarm && alarmRed == o.alarmRed && textColor == o.textColor &&
               bgOpacity == o.bgOpacity && font == o.font;
    }
};

const int kPanelWidth = 1024, kPanelHeight = 512;
const int kBannerWidth = 1024, kBannerHeight = 256;
const int kMenuWidth = 1024, kMenuHeight = 384;

bool renderPanel(const PanelContent& content, const PixelFormat& fmt, Bitmap& out);
bool renderBanner(const std::wstring& text, const std::wstring& font, const PixelFormat& fmt, Bitmap& out);
// The adjustment menu: a title, the two values of the page, a help line (see menuLines).
bool renderMenu(const std::vector<std::wstring>& lines, const PixelFormat& fmt, Bitmap& out);

} // namespace hourvr
