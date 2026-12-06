#include "render.h"

#include "core.h"

#include <windows.h>

#include <algorithm>
#include <cmath>

namespace hourvr {

namespace {

const int kSS = 2; // text is drawn at twice the size, then reduced (smoother edges)
const uint32_t kBackground = 0x0B0E12;
const uint32_t kRed = 0xFF2A2A;

struct Line {
    std::wstring text;
    int fontPx;  // nominal font height, canvas pixels
    int boxH;    // height reserved for the line
    uint32_t color;
    int weight;
    // Menu lines: "text" on the left (after a margin that holds the mark of the selected line),
    // "right" against the right edge, on a lighter band when selected.
    std::wstring right;
    bool selected = false;
    // The row of tabs of the menu: cells of equal width, the tab shown in the line's colour and
    // weight (on the lighter band when the row is selected), the others dimmed.
    std::vector<std::wstring> tabs;
    int activeTab = 0;
};

struct LinearColor {
    double r, g, b;
};

LinearColor toLinear(uint32_t rgb) {
    return {srgbToLinear(((rgb >> 16) & 0xFF) / 255.0), srgbToLinear(((rgb >> 8) & 0xFF) / 255.0),
            srgbToLinear((rgb & 0xFF) / 255.0)};
}

// Coverage of a rounded rectangle at a pixel centre (1 inside, 0 outside, smooth edge).
double roundRectCoverage(double px, double py, double x0, double y0, double w, double h, double radius) {
    const double cx = x0 + w / 2, cy = y0 + h / 2;
    const double qx = std::fabs(px - cx) - (w / 2 - radius), qy = std::fabs(py - cy) - (h / 2 - radius);
    const double ox = std::max(qx, 0.0), oy = std::max(qy, 0.0);
    const double dist = std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0) - radius;
    return std::max(0.0, std::min(1.0, 0.5 - dist));
}

class Canvas {
  public:
    Canvas(int w, int h) : m_w(w), m_h(h) {
        m_dc = CreateCompatibleDC(nullptr);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        if (m_dc) m_bitmap = CreateDIBSection(m_dc, &bi, DIB_RGB_COLORS, &m_bits, nullptr, 0);
        if (m_bitmap) {
            m_old = SelectObject(m_dc, m_bitmap);
            std::fill_n(static_cast<uint32_t*>(m_bits), static_cast<size_t>(w) * h, 0u);
            SetBkMode(m_dc, TRANSPARENT);
            SetTextColor(m_dc, RGB(255, 255, 255));
        }
    }
    ~Canvas() {
        if (m_old) SelectObject(m_dc, m_old);
        if (m_bitmap) DeleteObject(m_bitmap);
        if (m_dc) DeleteDC(m_dc);
    }
    bool ok() const { return m_bitmap != nullptr; }
    HDC dc() const { return m_dc; }
    // White text on black: any colour channel is the coverage.
    uint8_t coverage(int x, int y) const { return static_cast<const uint8_t*>(m_bits)[(static_cast<size_t>(y) * m_w + x) * 4 + 1]; }

  private:
    int m_w, m_h;
    HDC m_dc = nullptr;
    HBITMAP m_bitmap = nullptr;
    HGDIOBJ m_old = nullptr;
    void* m_bits = nullptr;
};

HFONT makeFont(const std::wstring& face, int pixelHeight, int weight) {
    // An unknown family name makes Windows fall back to a similar sans-serif font.
    return CreateFontW(-pixelHeight, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                       ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, face.empty() ? L"Segoe UI" : face.substr(0, 31).c_str());
}

int textWidth(HDC dc, HFONT font, const std::wstring& text) {
    const HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc, old);
    return size.cx;
}

bool renderLines(const std::vector<Line>& lines, const std::wstring& face, int canvasW, int canvasH, int padX, int padTop, int padBottom, int bgOpacity,
                 const PixelFormat& fmt, Bitmap& out) {
    Canvas canvas(canvasW * kSS, canvasH * kSS);
    if (!canvas.ok()) return false;

    // Layout and text.
    struct Cell {
        int x0, x1;
        LinearColor color;
        bool selected;
    };
    struct Band {
        int y0, y1;
        LinearColor color;
        bool selected;
        std::vector<Cell> cells; // parts of the line with their own colour
    };
    const int kMark = 46; // margin of the menu lines, canvas pixels
    std::vector<Band> bands;
    const int maxTextW = (canvasW - 2 * padX) * kSS;
    int widest = 0;
    int y = padTop;
    for (const auto& line : lines) {
        if (!line.tabs.empty()) {
            const int count = static_cast<int>(line.tabs.size());
            Band band{y, y + line.boxH, toLinear(line.color), false, {}};
            for (int i = 0; i < count; i++) {
                const bool active = i == line.activeTab;
                const int x0 = padX + (canvasW - 2 * padX) * i / count, x1 = padX + (canvasW - 2 * padX) * (i + 1) / count;
                HFONT tabFont = makeFont(face, line.fontPx * kSS, active ? line.weight : FW_NORMAL);
                if (!tabFont) return false;
                RECT rc{x0 * kSS, y * kSS, x1 * kSS, (y + line.boxH) * kSS};
                const HGDIOBJ oldFont = SelectObject(canvas.dc(), tabFont);
                DrawTextW(canvas.dc(), line.tabs[i].c_str(), static_cast<int>(line.tabs[i].size()), &rc,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
                SelectObject(canvas.dc(), oldFont);
                DeleteObject(tabFont);
                band.cells.push_back({x0, x1, toLinear(active ? line.color : 0x8E98A4), active && line.selected});
            }
            widest = maxTextW;
            bands.push_back(band);
            y += line.boxH;
            continue;
        }
        int fontPx = line.fontPx * kSS;
        HFONT font = makeFont(face, fontPx, line.weight);
        if (!font) return false;
        const bool columns = !line.right.empty();
        auto measure = [&](HFONT f) {
            int total = textWidth(canvas.dc(), f, line.text);
            if (columns) total += textWidth(canvas.dc(), f, line.right) + (kMark + 30) * kSS;
            return total;
        };
        int w = measure(font);
        if (w > maxTextW && w > 0) { // too long: shrink the font to fit
            DeleteObject(font);
            fontPx = std::max(8, fontPx * maxTextW / w);
            font = makeFont(face, fontPx, line.weight);
            if (!font) return false;
            w = std::min(maxTextW, measure(font));
        }
        widest = std::max(widest, columns ? maxTextW : w);
        const HGDIOBJ old = SelectObject(canvas.dc(), font);
        const UINT flags = DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP;
        if (columns) {
            RECT rc{padX * kSS, y * kSS, (canvasW - padX) * kSS, (y + line.boxH) * kSS};
            if (line.selected) DrawTextW(canvas.dc(), L"\x25BA", 1, &rc, DT_LEFT | flags);
            DrawTextW(canvas.dc(), line.right.c_str(), static_cast<int>(line.right.size()), &rc, DT_RIGHT | flags);
            rc.left += kMark * kSS;
            DrawTextW(canvas.dc(), line.text.c_str(), static_cast<int>(line.text.size()), &rc, DT_LEFT | flags);
        } else {
            RECT rc{0, y * kSS, canvasW * kSS, (y + line.boxH) * kSS};
            DrawTextW(canvas.dc(), line.text.c_str(), static_cast<int>(line.text.size()), &rc, DT_CENTER | flags);
        }
        SelectObject(canvas.dc(), old);
        DeleteObject(font);
        bands.push_back({y, y + line.boxH, toLinear(line.color), line.selected, {}});
        y += line.boxH;
    }
    GdiFlush();

    const int usedH = std::min(canvasH, y + padBottom);
    const int usedW = std::min(canvasW, (widest + kSS - 1) / kSS + 2 * padX);
    const int usedX = (canvasW - usedW) / 2;

    out.width = canvasW;
    out.height = canvasH;
    out.px.assign(static_cast<size_t>(canvasW) * canvasH * 4, 0);
    out.usedX = usedX;
    out.usedY = 0;
    out.usedW = usedW;
    out.usedH = usedH;

    // Linear -> stored value, through a table.
    static uint8_t encodeSrgb[4097];
    static bool tableReady = false;
    if (!tableReady) {
        for (int i = 0; i <= 4096; i++) encodeSrgb[i] = static_cast<uint8_t>(linearToSrgb(i / 4096.0) * 255.0 + 0.5);
        tableReady = true;
    }
    auto encode = [&](double linear) -> uint8_t {
        linear = std::max(0.0, std::min(1.0, linear));
        return fmt.srgb ? encodeSrgb[static_cast<int>(linear * 4096.0 + 0.5)] : static_cast<uint8_t>(linear * 255.0 + 0.5);
    };

    const LinearColor bgPlain = toLinear(kBackground), bgSelected = toLinear(0x2A3644);
    const double bgAlpha = bgOpacity / 100.0;
    const double radius = std::min(28.0, std::min(usedW, usedH) / 2.0);
    size_t band = 0;
    for (int py = 0; py < usedH; py++) {
        while (band + 1 < bands.size() && py >= bands[band].y1) band++;
        const bool inBand = !bands.empty() && py >= bands[band].y0 && py < bands[band].y1;
        const LinearColor lineText = bands.empty() ? LinearColor{1, 1, 1} : bands[band].color;
        const LinearColor lineBg = inBand && bands[band].selected ? bgSelected : bgPlain;
        uint8_t* row = &out.px[(static_cast<size_t>(py) * canvasW + usedX) * 4];
        for (int px = usedX; px < usedX + usedW; px++, row += 4) {
            int sum = 0;
            for (int sy = 0; sy < kSS; sy++)
                for (int sx = 0; sx < kSS; sx++) sum += canvas.coverage(px * kSS + sx, py * kSS + sy);
            const double cov = sum / (255.0 * kSS * kSS);
            LinearColor text = lineText, bg = lineBg;
            if (inBand)
                for (const Cell& cell : bands[band].cells)
                    if (px >= cell.x0 && px < cell.x1) {
                        text = cell.color;
                        if (cell.selected) bg = bgSelected;
                    }
            const double back = bgAlpha * roundRectCoverage(px + 0.5, py + 0.5, usedX, 0, usedW, usedH, radius) * (1.0 - cov);
            const double alpha = cov + back;
            if (alpha <= 0.0) continue;
            const uint8_t r = encode(text.r * cov + bg.r * back);
            const uint8_t g = encode(text.g * cov + bg.g * back);
            const uint8_t b = encode(text.b * cov + bg.b * back);
            row[0] = fmt.bgra ? b : r;
            row[1] = g;
            row[2] = fmt.bgra ? r : b;
            row[3] = static_cast<uint8_t>(alpha * 255.0 + 0.5);
        }
    }
    return true;
}

} // namespace

bool renderPanel(const PanelContent& c, const PixelFormat& fmt, Bitmap& out) {
    std::vector<Line> lines;
    lines.push_back({c.time, 230, 236, c.textColor, FW_SEMIBOLD});
    if (!c.date.empty()) lines.push_back({c.date, 60, 78, c.textColor, FW_NORMAL});
    if (!c.utc.empty()) lines.push_back({c.utc, 60, 78, c.textColor, FW_NORMAL});
    if (!c.alarm.empty()) lines.push_back({c.alarm, 60, 82, c.alarmRed ? kRed : c.textColor, FW_SEMIBOLD});
    if (!c.fps.empty()) lines.push_back({c.fps, 46, 62, c.textColor, FW_NORMAL});
    return renderLines(lines, c.font, kPanelWidth, kPanelHeight, 40, 8, 22, c.bgOpacity, fmt, out);
}

bool renderBanner(const std::wstring& text, const std::wstring& font, const PixelFormat& fmt, Bitmap& out) {
    std::vector<Line> lines;
    lines.push_back({text, 120, 170, kRed, FW_BOLD});
    return renderLines(lines, font, kBannerWidth, kBannerHeight, 48, 20, 20, 85, fmt, out);
}

bool renderMenu(const MenuView& menu, const PixelFormat& fmt, Bitmap& out) {
    std::vector<Line> lines;
    Line tabs{L"", 40, 74, 0xFFB000, FW_BOLD}; // four tabs side by side
    tabs.tabs = menu.tabs;
    tabs.activeTab = menu.tab;
    tabs.selected = menu.row == 0;
    lines.push_back(tabs);
    for (size_t i = 0; i < menu.items.size(); i++) {
        const bool selected = static_cast<int>(i) + 1 == menu.row;
        Line line{menu.items[i].first, 42, 58, selected ? 0xFFFFFFu : 0xC4CCD6u, selected ? FW_BOLD : FW_NORMAL};
        line.right = menu.items[i].second.empty() ? L" " : menu.items[i].second;
        line.selected = selected;
        lines.push_back(line);
    }
    lines.push_back({menu.help, 30, 50, 0xA8B2BE, FW_NORMAL});
    if (!menu.countdown.empty()) lines.push_back({menu.countdown, 26, 36, 0x7E8894, FW_NORMAL});
    // Always the same font: it has the arrows, whatever font was chosen for the clock.
    return renderLines(lines, L"Segoe UI", kMenuWidth, kMenuHeight, 36, 10, 10, 88, fmt, out);
}

} // namespace hourvr
