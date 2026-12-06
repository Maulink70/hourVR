// hourVR - draws the clock panel, the alarm banner and the adjustment menu into CPU bitmaps (GDI text).
#pragma once

#include <cstdint>
#include <string>
#include <utility>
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
    std::wstring utc;   // empty: no UTC line
    std::wstring alarm; // empty: no alarm line
    std::wstring fps;   // empty: no line with the frames per second
    bool alarmRed = false;
    uint32_t textColor = 0xFFFFFF;
    int bgOpacity = 60;
    std::wstring font; // font family name

    bool operator==(const PanelContent& o) const {
        return time == o.time && date == o.date && utc == o.utc && alarm == o.alarm && fps == o.fps && alarmRed == o.alarmRed &&
               textColor == o.textColor && bgOpacity == o.bgOpacity && font == o.font;
    }
};

const int kPanelWidth = 1024, kPanelHeight = 576; // room for the five lines
const int kBannerWidth = 1024, kBannerHeight = 256;
const int kMenuWidth = 1024, kMenuHeight = 576;

// The adjustment menu: the row of tabs, the options of the tab shown with their values, a help line.
struct MenuView {
    std::vector<std::wstring> tabs;
    int tab = 0;
    std::vector<std::pair<std::wstring, std::wstring>> items;
    int row = 0; // 0: the row of tabs is selected; 1 and more: an option
    std::wstring help;
    std::wstring countdown; // small line at the very bottom

    bool operator==(const MenuView& o) const {
        return tabs == o.tabs && tab == o.tab && items == o.items && row == o.row && help == o.help && countdown == o.countdown;
    }
};

bool renderPanel(const PanelContent& content, const PixelFormat& fmt, Bitmap& out);
bool renderBanner(const std::wstring& text, const std::wstring& font, const PixelFormat& fmt, Bitmap& out);
bool renderMenu(const MenuView& menu, const PixelFormat& fmt, Bitmap& out);

} // namespace hourvr
