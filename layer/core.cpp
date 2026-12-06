#include "core.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace hourvr {

namespace {

const double kPi = 3.14159265358979323846;

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) b--;
    return s.substr(a, b - a);
}

bool parseInt(const std::string& s, int& out) {
    const std::string t = trim(s);
    if (t.empty()) return false;
    char* end = nullptr;
    const long v = std::strtol(t.c_str(), &end, 10);
    if (end == t.c_str() || *end != '\0') return false;
    out = static_cast<int>(v);
    return true;
}

bool parseDouble(const std::string& s, double& out) {
    std::string t = trim(s);
    std::replace(t.begin(), t.end(), ',', '.');
    if (t.empty()) return false;
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (end == t.c_str() || *end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

int clampInt(int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); }
double clampD(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }

std::string fmtDouble(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return buf;
}

struct KeyName {
    const char* name;
    int vk;
};
const KeyName kKeyNames[] = {
    {"Back", 0x08},     {"Tab", 0x09},      {"Enter", 0x0D},    {"Return", 0x0D},   {"Pause", 0x13},
    {"Escape", 0x1B},   {"Space", 0x20},    {"PageUp", 0x21},   {"Prior", 0x21},    {"PageDown", 0x22},
    {"Next", 0x22},     {"End", 0x23},      {"Home", 0x24},     {"Left", 0x25},     {"Up", 0x26},
    {"Right", 0x27},    {"Down", 0x28},     {"PrintScreen", 0x2C}, {"Insert", 0x2D}, {"Delete", 0x2E},
    {"Multiply", 0x6A}, {"Add", 0x6B},      {"Subtract", 0x6D}, {"Decimal", 0x6E},  {"Divide", 0x6F},
    {"Scroll", 0x91},
};

} // namespace

std::string toLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ---------------------------------------------------------------------------------------------
// Ini
// ---------------------------------------------------------------------------------------------
void Ini::parse(const std::string& text) {
    m_sections.clear();
    std::string src = text;
    if (src.size() >= 3 && static_cast<unsigned char>(src[0]) == 0xEF && static_cast<unsigned char>(src[1]) == 0xBB &&
        static_cast<unsigned char>(src[2]) == 0xBF) {
        src.erase(0, 3);
    }
    std::istringstream in(src);
    std::string line;
    std::string current;
    while (std::getline(in, line)) {
        const std::string t = trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        if (t.front() == '[' && t.back() == ']') {
            current = toLower(trim(t.substr(1, t.size() - 2)));
            if (!find(current)) m_sections.push_back({current, {}});
            continue;
        }
        const size_t eq = t.find('=');
        if (eq == std::string::npos) continue;
        set(current, trim(t.substr(0, eq)), trim(t.substr(eq + 1)));
    }
}

std::string Ini::serialize() const {
    std::string out;
    for (const auto& s : m_sections) {
        if (!out.empty()) out += "\r\n";
        if (!s.name.empty()) out += "[" + s.name + "]\r\n";
        for (const auto& e : s.entries) out += e.first + "=" + e.second + "\r\n";
    }
    return out;
}

const Ini::Section* Ini::find(const std::string& name) const {
    const std::string n = toLower(name);
    for (const auto& s : m_sections)
        if (s.name == n) return &s;
    return nullptr;
}

Ini::Section* Ini::find(const std::string& name) {
    return const_cast<Section*>(static_cast<const Ini*>(this)->find(name));
}

bool Ini::has(const std::string& section, const std::string& key) const {
    const Section* s = find(section);
    if (!s) return false;
    const std::string k = toLower(key);
    for (const auto& e : s->entries)
        if (toLower(e.first) == k) return true;
    return false;
}

std::string Ini::get(const std::string& section, const std::string& key, const std::string& def) const {
    const Section* s = find(section);
    if (!s) return def;
    const std::string k = toLower(key);
    for (const auto& e : s->entries)
        if (toLower(e.first) == k) return e.second;
    return def;
}

void Ini::set(const std::string& section, const std::string& key, const std::string& value) {
    Section* s = find(section);
    if (!s) {
        m_sections.push_back({toLower(section), {}});
        s = &m_sections.back();
    }
    const std::string k = toLower(key);
    for (auto& e : s->entries) {
        if (toLower(e.first) == k) {
            e.second = value;
            return;
        }
    }
    s->entries.emplace_back(key, value);
}

void Ini::removeSection(const std::string& section) {
    const std::string n = toLower(section);
    m_sections.erase(std::remove_if(m_sections.begin(), m_sections.end(), [&](const Section& s) { return s.name == n; }),
                     m_sections.end());
}

std::vector<std::string> Ini::sections() const {
    std::vector<std::string> out;
    for (const auto& s : m_sections) out.push_back(s.name);
    return out;
}

// ---------------------------------------------------------------------------------------------
// Hotkeys
// ---------------------------------------------------------------------------------------------
bool parseHotkey(const std::string& text, Hotkey& out) {
    Hotkey hk;
    std::string rest = trim(text);
    if (rest.empty()) {
        out = hk; // no key
        return true;
    }
    std::vector<std::string> parts;
    size_t start = 0;
    while (true) {
        const size_t plus = rest.find('+', start);
        if (plus == std::string::npos) {
            parts.push_back(trim(rest.substr(start)));
            break;
        }
        parts.push_back(trim(rest.substr(start, plus - start)));
        start = plus + 1;
    }
    for (const auto& raw : parts) {
        const std::string p = toLower(raw);
        if (p.empty()) return false;
        if (p == "ctrl" || p == "control") {
            hk.ctrl = true;
        } else if (p == "alt") {
            hk.alt = true;
        } else if (p == "shift" || p == "maj") {
            hk.shift = true;
        } else {
            if (hk.vk != 0) return false; // two main keys
            int vk = 0;
            if (p.size() == 1 && ((p[0] >= 'a' && p[0] <= 'z') || (p[0] >= '0' && p[0] <= '9'))) {
                vk = std::toupper(static_cast<unsigned char>(p[0]));
            } else if (p.size() == 2 && p[0] == 'd' && p[1] >= '0' && p[1] <= '9') {
                vk = p[1]; // .NET names the digit keys D0..D9
            } else if (p.size() >= 2 && p[0] == 'f' && parseInt(p.substr(1), vk) && vk >= 1 && vk <= 24) {
                vk = 0x70 + vk - 1;
            } else if (p.size() == 7 && p.compare(0, 6, "numpad") == 0 && p[6] >= '0' && p[6] <= '9') {
                vk = 0x60 + (p[6] - '0');
            } else if (p.size() > 2 && p.compare(0, 2, "vk") == 0 && parseInt(p.substr(2), vk) && vk > 0 && vk < 256) {
                // explicit virtual-key code
            } else {
                vk = 0;
                for (const auto& k : kKeyNames) {
                    if (toLower(k.name) == p) {
                        vk = k.vk;
                        break;
                    }
                }
                if (vk == 0) return false;
            }
            hk.vk = vk;
        }
    }
    if (hk.vk == 0) return false;
    out = hk;
    return true;
}

std::string formatHotkey(const Hotkey& hk) {
    if (hk.vk == 0) return "";
    std::string s;
    if (hk.ctrl) s += "Ctrl+";
    if (hk.alt) s += "Alt+";
    if (hk.shift) s += "Shift+";
    if ((hk.vk >= 'A' && hk.vk <= 'Z')) {
        s += static_cast<char>(hk.vk);
    } else if (hk.vk >= '0' && hk.vk <= '9') {
        s += "D";
        s += static_cast<char>(hk.vk);
    } else if (hk.vk >= 0x70 && hk.vk <= 0x87) {
        s += "F" + std::to_string(hk.vk - 0x70 + 1);
    } else if (hk.vk >= 0x60 && hk.vk <= 0x69) {
        s += "NumPad" + std::to_string(hk.vk - 0x60);
    } else {
        const char* name = nullptr;
        for (const auto& k : kKeyNames) {
            if (k.vk == hk.vk) {
                name = k.name;
                break;
            }
        }
        s += name ? std::string(name) : "VK" + std::to_string(hk.vk);
    }
    return s;
}

bool parsePadButton(const std::string& text, PadButton& out) {
    PadButton b;
    const std::string t = trim(text);
    if (t.empty()) {
        out = b; // no button
        return true;
    }
    const size_t first = t.find('|');
    const size_t second = first == std::string::npos ? std::string::npos : t.find('|', first + 1);
    if (first == std::string::npos || first == 0) return false;
    b.device = trim(t.substr(0, first));
    const std::string number = second == std::string::npos ? t.substr(first + 1) : t.substr(first + 1, second - first - 1);
    if (!parseInt(trim(number), b.button) || b.button < 0 || b.button > 255 || b.device.empty()) return false;
    if (second != std::string::npos) b.name = trim(t.substr(second + 1));
    out = b;
    return true;
}

std::string formatPadButton(const PadButton& b) {
    if (!b.valid()) return "";
    std::string name;
    for (char c : b.name) name += (c == '|' || c == '\r' || c == '\n') ? ' ' : c;
    return b.device + "|" + std::to_string(b.button) + "|" + trim(name);
}

int KeyRepeat::poll(bool down, int64_t nowMs) {
    if (!down) {
        m_down = false;
        return 0;
    }
    if (!m_down) {
        m_down = true;
        m_since = nowMs;
        m_next = nowMs + 400;
        return 1;
    }
    int steps = 0;
    while (nowMs >= m_next) {
        steps += (m_next - m_since >= 2000) ? 4 : 1;
        m_next += 40;
        if (steps >= 100) { // the game froze for a while: no burst afterwards
            m_next = nowMs + 40;
            break;
        }
    }
    return steps;
}

// ---------------------------------------------------------------------------------------------
// Config
// ---------------------------------------------------------------------------------------------
namespace {

bool getBool(const Ini& ini, const char* sec, const char* key, bool def) {
    int v;
    return parseInt(ini.get(sec, key), v) ? v != 0 : def;
}
int getInt(const Ini& ini, const char* sec, const char* key, int def, int lo, int hi) {
    int v;
    return parseInt(ini.get(sec, key), v) ? clampInt(v, lo, hi) : def;
}
double getDouble(const Ini& ini, const std::string& sec, const char* key, double def, double lo, double hi) {
    double v;
    return parseDouble(ini.get(sec, key), v) ? clampD(v, lo, hi) : def;
}

Position loadPosition(const Ini& ini, const std::string& sec, const Position& def) {
    Position p;
    p.xCm = getDouble(ini, sec, "x_cm", def.xCm, -500, 500);
    p.yCm = getDouble(ini, sec, "y_cm", def.yCm, -500, 500);
    p.distCm = getDouble(ini, sec, "distance_cm", def.distCm, -500, 500);
    p.yawDeg = getDouble(ini, sec, "rotation_deg", def.yawDeg, -180, 180);
    p.pitchDeg = getDouble(ini, sec, "inclinaison_deg", def.pitchDeg, -90, 90);
    return p;
}

bool parseColor(const std::string& text, uint32_t& out) {
    std::string t = trim(text);
    if (!t.empty() && t[0] == '#') t.erase(0, 1);
    if (t.size() != 6) return false;
    char* end = nullptr;
    const unsigned long v = std::strtoul(t.c_str(), &end, 16);
    if (*end != '\0') return false;
    out = static_cast<uint32_t>(v);
    return true;
}

bool parseHourMinute(const std::string& text, int& h, int& m) {
    const std::string t = trim(text);
    const size_t colon = t.find(':');
    if (colon == std::string::npos) return false;
    int hh, mm;
    if (!parseInt(t.substr(0, colon), hh) || !parseInt(t.substr(colon + 1), mm)) return false;
    if (hh < 0 || hh > 23 || mm < 0 || mm > 59) return false;
    h = hh;
    m = mm;
    return true;
}

} // namespace

std::string alarmSection(int index) {
    return index <= 0 ? "alarme" : "alarme:" + std::to_string(index + 1);
}

std::string positionSection(const std::string& game) {
    return game.empty() ? "position" : "position:" + toLower(game);
}

void storePosition(Ini& ini, const std::string& game, const Position& p) {
    const std::string sec = positionSection(game);
    ini.set(sec, "x_cm", fmtDouble(p.xCm));
    ini.set(sec, "y_cm", fmtDouble(p.yCm));
    ini.set(sec, "distance_cm", fmtDouble(p.distCm));
    ini.set(sec, "rotation_deg", fmtDouble(p.yawDeg));
    ini.set(sec, "inclinaison_deg", fmtDouble(p.pitchDeg));
}

const Position& Config::positionFor(const std::string& game) const {
    const auto it = gamePos.find(toLower(game));
    return it != gamePos.end() ? it->second : defaultPos;
}

bool Config::utcFor(const std::string& game) const {
    if (!showUtc) return false;
    const std::string wanted = toLower(trim(game));
    bool any = false;
    size_t start = 0;
    while (start <= utcGames.size()) {
        size_t comma = utcGames.find(',', start);
        if (comma == std::string::npos) comma = utcGames.size();
        const std::string name = toLower(trim(utcGames.substr(start, comma - start)));
        if (name == "*") return true;
        if (!name.empty()) {
            any = true;
            if (name == wanted) return true;
        }
        start = comma + 1;
    }
    return !any; // no game listed: every game
}

void Config::load(const Ini& ini) {
    const Config def;
    const char* g = "general";
    // "afficher_heure", not the older "visible": that one also recorded the key pressed in the game,
    // and a clock hidden once stayed hidden at the next start.
    visible = getBool(ini, g, "afficher_heure", def.visible);
    if (!parseHotkey(ini.get(g, "touche_afficher", formatHotkey(def.keyToggle)), keyToggle)) keyToggle = def.keyToggle;
    if (!parseHotkey(ini.get(g, "touche_placer", formatHotkey(def.keyPlace)), keyPlace)) keyPlace = def.keyPlace;
    if (!parseHotkey(ini.get(g, "touche_reglage", formatHotkey(def.keyMenu)), keyMenu)) keyMenu = def.keyMenu;
    if (!parseHotkey(ini.get(g, "touche_centrer"), keyCenter)) keyCenter = Hotkey();
    menuCloseSeconds = getInt(ini, g, "menu_fermeture_s", def.menuCloseSeconds, 3, 99);
    if (!parseHotkey(ini.get(g, "touche_alarme_arreter"), keyAlarmStop)) keyAlarmStop = Hotkey();
    if (!parseHotkey(ini.get(g, "touche_alarme_reporter"), keyAlarmSnooze)) keyAlarmSnooze = Hotkey();
    if (!parsePadButton(ini.get(g, "bouton_afficher"), toggleButton)) toggleButton = PadButton();
    if (!parsePadButton(ini.get(g, "bouton_placer"), placeButton)) placeButton = PadButton();
    if (!parsePadButton(ini.get(g, "bouton_reglage"), menuButton)) menuButton = PadButton();
    if (!parsePadButton(ini.get(g, "bouton_centrer"), centerButton)) centerButton = PadButton();
    if (!parsePadButton(ini.get(g, "bouton_alarme_arreter"), alarmStopButton)) alarmStopButton = PadButton();
    if (!parsePadButton(ini.get(g, "bouton_alarme_reporter"), alarmSnoozeButton)) alarmSnoozeButton = PadButton();
    peek = getBool(ini, g, "coup_oeil", def.peek);
    peekSeconds = getInt(ini, g, "coup_oeil_s", def.peekSeconds, 2, 30);
    gaze = getBool(ini, g, "regard", def.gaze);
    gazeZone = getInt(ini, g, "regard_zone", def.gazeZone, 0, 2);
    showUtc = getBool(ini, g, "utc", def.showUtc);
    utcGames = trim(ini.get(g, "utc_jeux"));
    showFps = getBool(ini, g, "fps", def.showFps);
    format24h = getBool(ini, g, "format_24h", def.format24h);
    showDate = getBool(ini, g, "afficher_date", def.showDate);
    if (!parseColor(ini.get(g, "couleur"), textColor)) textColor = def.textColor;
    sizePercent = getInt(ini, g, "taille", def.sizePercent, 20, 400);
    bgOpacity = getInt(ini, g, "fond_opacite", def.bgOpacity, 0, 100);
    brightness = getInt(ini, g, "luminosite", def.brightness, 10, 100);
    font = trim(ini.get(g, "police", def.font));
    if (font.empty()) font = def.font;
    language = toLower(trim(ini.get(g, "langue")));

    const char* a = "alarme";
    for (int i = 0; i < kAlarmCount; i++) {
        const std::string sec = alarmSection(i);
        AlarmSetting& alarm = alarms[i];
        alarm = AlarmSetting();
        alarm.enabled = getBool(ini, sec.c_str(), "active", false);
        if (!parseHourMinute(ini.get(sec, "heure"), alarm.hour, alarm.minute)) {
            alarm.hour = def.alarms[i].hour;
            alarm.minute = def.alarms[i].minute;
        }
        alarm.repeat = getBool(ini, sec.c_str(), "repeter", false);
        alarm.message = ini.get(sec, "message");
    }
    alarmSound = getBool(ini, a, "son", def.alarmSound);
    alarmRingSeconds = getInt(ini, a, "duree_s", def.alarmRingSeconds, 5, 3600);
    snoozeMinutes = getInt(ini, a, "report_min", def.snoozeMinutes, 1, 60);

    defaultPos = loadPosition(ini, "position", def.defaultPos);
    gamePos.clear();
    for (const auto& sec : ini.sections()) {
        if (sec.compare(0, 9, "position:") == 0 && sec.size() > 9) {
            gamePos[sec.substr(9)] = loadPosition(ini, sec, defaultPos);
        }
    }
}

void Config::store(Ini& ini) const {
    const char* g = "general";
    ini.set(g, "afficher_heure", visible ? "1" : "0");
    ini.set(g, "touche_afficher", formatHotkey(keyToggle));
    ini.set(g, "touche_placer", formatHotkey(keyPlace));
    ini.set(g, "touche_reglage", formatHotkey(keyMenu));
    ini.set(g, "touche_centrer", formatHotkey(keyCenter));
    ini.set(g, "menu_fermeture_s", std::to_string(menuCloseSeconds));
    ini.set(g, "touche_alarme_arreter", formatHotkey(keyAlarmStop));
    ini.set(g, "touche_alarme_reporter", formatHotkey(keyAlarmSnooze));
    ini.set(g, "bouton_afficher", formatPadButton(toggleButton));
    ini.set(g, "bouton_placer", formatPadButton(placeButton));
    ini.set(g, "bouton_reglage", formatPadButton(menuButton));
    ini.set(g, "bouton_centrer", formatPadButton(centerButton));
    ini.set(g, "bouton_alarme_arreter", formatPadButton(alarmStopButton));
    ini.set(g, "bouton_alarme_reporter", formatPadButton(alarmSnoozeButton));
    ini.set(g, "coup_oeil", peek ? "1" : "0");
    ini.set(g, "coup_oeil_s", std::to_string(peekSeconds));
    ini.set(g, "regard", gaze ? "1" : "0");
    ini.set(g, "regard_zone", std::to_string(gazeZone));
    ini.set(g, "utc", showUtc ? "1" : "0");
    ini.set(g, "utc_jeux", utcGames);
    ini.set(g, "fps", showFps ? "1" : "0");
    ini.set(g, "format_24h", format24h ? "1" : "0");
    ini.set(g, "afficher_date", showDate ? "1" : "0");
    char color[16];
    std::snprintf(color, sizeof(color), "#%06X", static_cast<unsigned>(textColor & 0xFFFFFF));
    ini.set(g, "couleur", color);
    ini.set(g, "taille", std::to_string(sizePercent));
    ini.set(g, "fond_opacite", std::to_string(bgOpacity));
    ini.set(g, "luminosite", std::to_string(brightness));
    ini.set(g, "police", font);
    ini.set(g, "langue", language);

    const char* a = "alarme";
    for (int i = 0; i < kAlarmCount; i++) {
        const std::string sec = alarmSection(i);
        const AlarmSetting& alarm = alarms[i];
        ini.set(sec, "active", alarm.enabled ? "1" : "0");
        char hm[16];
        std::snprintf(hm, sizeof(hm), "%02d:%02d", alarm.hour, alarm.minute);
        ini.set(sec, "heure", hm);
        ini.set(sec, "repeter", alarm.repeat ? "1" : "0");
        ini.set(sec, "message", alarm.message);
    }
    ini.set(a, "son", alarmSound ? "1" : "0");
    ini.set(a, "duree_s", std::to_string(alarmRingSeconds));
    ini.set(a, "report_min", std::to_string(snoozeMinutes));

    storePosition(ini, "", defaultPos);
    for (const auto& kv : gamePos) storePosition(ini, kv.first, kv.second);
}

// ---------------------------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------------------------
namespace {
// Howard Hinnant's civil-date algorithms.
int64_t daysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<int64_t>(doe) - 719468;
}
void civilFromDays(int64_t z, int& y, int& m, int& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t yy = static_cast<int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
    m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    y = static_cast<int>(yy + (m <= 2));
}
} // namespace

int64_t toSeconds(const WallTime& t) {
    return daysFromCivil(t.year, t.month, t.day) * 86400 + t.hour * 3600 + t.minute * 60 + t.second;
}

WallTime fromSeconds(int64_t s) {
    int64_t days = s / 86400;
    int64_t rem = s % 86400;
    if (rem < 0) {
        rem += 86400;
        days -= 1;
    }
    WallTime t;
    civilFromDays(days, t.year, t.month, t.day);
    t.hour = static_cast<int>(rem / 3600);
    t.minute = static_cast<int>((rem % 3600) / 60);
    t.second = static_cast<int>(rem % 60);
    return t;
}

bool parseWallTime(const std::string& text, WallTime& out) {
    WallTime t;
    if (std::sscanf(text.c_str(), "%d-%d-%d %d:%d:%d", &t.year, &t.month, &t.day, &t.hour, &t.minute, &t.second) != 6)
        return false;
    if (t.month < 1 || t.month > 12 || t.day < 1 || t.day > 31 || t.hour < 0 || t.hour > 23 || t.minute < 0 ||
        t.minute > 59 || t.second < 0 || t.second > 59)
        return false;
    out = t;
    return true;
}

std::string formatClock(const WallTime& t, bool format24h) {
    char buf[32];
    if (format24h) {
        std::snprintf(buf, sizeof(buf), "%02d:%02d", t.hour, t.minute);
    } else {
        int h = t.hour % 12;
        if (h == 0) h = 12;
        std::snprintf(buf, sizeof(buf), "%d:%02d %s", h, t.minute, t.hour < 12 ? "AM" : "PM");
    }
    return buf;
}

std::string formatCountdown(int64_t seconds) {
    if (seconds < 0) seconds = 0;
    char buf[32];
    const int64_t h = seconds / 3600, m = (seconds % 3600) / 60, s = seconds % 60;
    if (h > 0)
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", static_cast<int>(h), static_cast<int>(m), static_cast<int>(s));
    else
        std::snprintf(buf, sizeof(buf), "%02d:%02d", static_cast<int>(m), static_cast<int>(s));
    return buf;
}

std::string utcLine(const WallTime& local, int offsetMinutes) {
    return formatClock(fromSeconds(toSeconds(local) - static_cast<int64_t>(offsetMinutes) * 60), true) + " UTC";
}

std::string fpsLine(int fps) {
    return std::to_string(std::max(0, fps)) + " FPS";
}

int FpsMeter::update(uint32_t frames, int64_t nowMs) {
    if (!m_started || nowMs < m_since) {
        m_started = true;
        m_frames = frames;
        m_since = nowMs;
        return m_fps;
    }
    const int64_t elapsed = nowMs - m_since;
    if (elapsed >= 1000) {
        const uint32_t count = frames - m_frames; // the counter may wrap round: the difference stays right
        m_fps = static_cast<int>((static_cast<int64_t>(count) * 1000 + elapsed / 2) / elapsed);
        m_frames = frames;
        m_since = nowMs;
    }
    return m_fps;
}

// ---------------------------------------------------------------------------------------------
// Alarm
// ---------------------------------------------------------------------------------------------
void Alarm::configure(bool enabled, int hour, int minute, bool repeat, int ringSeconds, int64_t now) {
    // A ring in progress is never touched here: it ends with acknowledge() or after ringSeconds.
    const bool timeChanged = hour != m_hour || minute != m_minute;
    const bool wasEnabled = m_enabled;
    m_repeat = repeat;
    m_ringSeconds = ringSeconds;
    m_hour = hour;
    m_minute = minute;
    m_enabled = enabled;
    if (enabled && (!wasEnabled || timeChanged)) {
        WallTime t = fromSeconds(now);
        t.hour = hour;
        t.minute = minute;
        t.second = 0;
        m_nextAt = toSeconds(t);
        if (m_nextAt <= now) m_nextAt += 86400;
    }
}

Alarm::Event Alarm::tick(int64_t now) {
    if (m_pendingStop) {
        m_pendingStop = false;
        return Event::Stopped;
    }
    if (m_ringing) {
        if (now - m_ringStart >= m_ringSeconds || now < m_ringStart) {
            m_ringing = false;
            return Event::Stopped;
        }
        return Event::None;
    }
    if (m_snoozeAt != 0 && now >= m_snoozeAt) {
        const bool late = now - m_snoozeAt > 120; // as below: not after the PC has slept through it
        m_snoozeAt = 0;
        if (!late) {
            m_ringing = true;
            m_ringStart = now;
            return Event::Started;
        }
    }
    if (!m_enabled) return Event::None;
    if (now >= m_nextAt) {
        // A clock that jumped far past the alarm (PC woke up from sleep) does not ring late.
        const bool late = now - m_nextAt > 120;
        while (m_nextAt <= now) m_nextAt += 86400;
        if (late) return Event::None;
        m_ringing = true;
        m_ringStart = now;
        if (!m_repeat) {
            m_enabled = false;
            m_disableRequest = true;
        }
        return Event::Started;
    }
    return Event::None;
}

void Alarm::acknowledge() {
    if (m_ringing) {
        m_ringing = false;
        m_pendingStop = true;
    }
}

void Alarm::snooze(int64_t now, int minutes) {
    if (!m_ringing) return;
    acknowledge();
    m_snoozeAt = now + static_cast<int64_t>(std::max(1, minutes)) * 60;
}

void Alarm::cancelSnooze() { m_snoozeAt = 0; }

int64_t Alarm::nextAt() const {
    if (m_snoozeAt != 0 && (!m_enabled || m_snoozeAt <= m_nextAt)) return m_snoozeAt;
    return m_enabled ? m_nextAt : 0;
}

int64_t Alarm::secondsRemaining(int64_t now) const {
    const int64_t next = nextAt();
    return next != 0 ? std::max<int64_t>(0, next - now) : 0;
}

bool Alarm::takeDisableRequest() {
    const bool r = m_disableRequest;
    m_disableRequest = false;
    return r;
}

// ---------------------------------------------------------------------------------------------
// Texts
// ---------------------------------------------------------------------------------------------
std::string resolveLanguage(const std::string& configured, const std::string& systemLocale) {
    const std::string c = toLower(configured);
    if (c == "fr" || c == "it" || c == "en") return c;
    const std::string s = toLower(systemLocale).substr(0, 2);
    if (s == "fr" || s == "it") return s;
    return "en";
}

std::string alarmLabel(const std::string& lang) {
    if (lang == "fr") return "Alarme";
    if (lang == "it") return "Sveglia";
    return "Alarm";
}

std::string alarmLine(const std::string& lang, int hour, int minute, int64_t secondsRemaining) {
    char hm[16];
    std::snprintf(hm, sizeof(hm), "%02d:%02d", hour, minute);
    // U+2212 MINUS SIGN in front of the countdown
    return alarmLabel(lang) + " " + hm + "   \xE2\x88\x92" + formatCountdown(secondsRemaining);
}

std::string bannerText(const std::string& lang, int hour, int minute, const std::string& message) {
    char hm[16];
    std::snprintf(hm, sizeof(hm), "%02d:%02d", hour, minute);
    std::string label = alarmLabel(lang);
    for (auto& c : label) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    std::string s = label + " " + hm;
    const std::string m = trim(message);
    if (!m.empty()) s += " \xE2\x80\x93 " + m; // en dash
    return s;
}

// ---------------------------------------------------------------------------------------------
// Adjustment menu
// ---------------------------------------------------------------------------------------------
namespace {
const int kTabFirst[kMenuTabs + 1] = {kItemCenter, kItemShowMode, kItemCenterButton, kItemAlarmIndex, kMenuItems}; // first option of each tab
// When the alarm rings next: today at its time, or tomorrow when that is past.
int64_t alarmTarget(const AlarmSetting& alarm, int64_t now) {
    WallTime t = fromSeconds(now);
    t.hour = alarm.hour;
    t.minute = alarm.minute;
    t.second = 0;
    int64_t at = toSeconds(t);
    if (at <= now) at += 86400;
    return at;
}
int wrap(int v, int n) {
    v %= n;
    return v < 0 ? v + n : v;
}
} // namespace

int menuTabSize(int tab) {
    return tab >= 0 && tab < kMenuTabs ? kTabFirst[tab + 1] - kTabFirst[tab] : 0;
}

void menuMoveRow(MenuState& state, int steps) {
    state.tab = clampInt(state.tab, 0, kMenuTabs - 1);
    state.row = wrap(state.row + steps, menuTabSize(state.tab) + 1);
}

void menuMoveTab(MenuState& state, int steps) {
    if (state.row != 0) return;
    state.tab = wrap(state.tab + steps, kMenuTabs);
}

int menuItem(const MenuState& state) {
    if (state.tab < 0 || state.tab >= kMenuTabs || state.row < 1 || state.row > menuTabSize(state.tab)) return -1;
    return kTabFirst[state.tab] + state.row - 1;
}

int adjustFromMenu(int item, int steps, Position& pos, Config& cfg) {
    if (steps == 0) return kMenuNothing;
    const Position before = pos;
    const int size = cfg.sizePercent, brightness = cfg.brightness, background = cfg.bgOpacity, closing = cfg.menuCloseSeconds;
    switch (item) {
    case kItemX:
        pos.xCm = clampD(pos.xCm + 0.5 * steps, -300, 300);
        break;
    case kItemY:
        pos.yCm = clampD(pos.yCm + 0.5 * steps, -300, 300);
        break;
    case kItemDistance:
        pos.distCm = clampD(pos.distCm + 0.5 * steps, 20, 300); // never against the face
        break;
    case kItemYaw:
        pos.yawDeg = clampD(pos.yawDeg + 0.5 * steps, -180, 180);
        break;
    case kItemPitch:
        pos.pitchDeg = clampD(pos.pitchDeg + 0.5 * steps, -90, 90);
        break;
    case kItemSize:
        cfg.sizePercent = clampInt(cfg.sizePercent + steps, 20, 400);
        break;
    case kItemBrightness:
        cfg.brightness = clampInt(cfg.brightness + steps, 10, 100);
        break;
    case kItemBackground:
        cfg.bgOpacity = clampInt(cfg.bgOpacity + steps, 0, 100);
        break;
    case kItemMenuClose:
        cfg.menuCloseSeconds = clampInt(cfg.menuCloseSeconds + steps, 3, 99);
        break;
    default: // the row of tabs, or an action ("centre in front of me", the controller button): done by the caller
        return kMenuNothing;
    }
    int changed = kMenuNothing;
    if (!(pos == before)) changed |= kMenuPosition;
    if (cfg.sizePercent != size || cfg.brightness != brightness || cfg.bgOpacity != background || cfg.menuCloseSeconds != closing)
        changed |= kMenuLook;
    return changed;
}

double Config::gazeDegrees() const {
    static const double zones[3] = {15.0, 25.0, 35.0};
    return zones[clampInt(gazeZone, 0, 2)];
}

int showMode(const Config& cfg) {
    return cfg.gaze ? kShowGaze : cfg.peek ? kShowGlance : kShowAlways;
}

void setShowMode(Config& cfg, int mode) {
    cfg.gaze = mode == kShowGaze;
    cfg.peek = mode == kShowGlance;
}

int adjustModeFromMenu(int item, int taps, Config& cfg) {
    if (taps == 0) return kMenuNothing;
    if (item == kItemShowMode) {
        const int before = showMode(cfg);
        const int mode = wrap(before + taps, kShowModes);
        if (mode == before) return kMenuNothing;
        setShowMode(cfg, mode);
        return kMenuLook;
    }
    if (item == kItemGazeZone) {
        if (!cfg.gaze) return kMenuNothing; // only in gaze mode
        const int zone = clampInt(cfg.gazeZone + taps, 0, 2);
        if (zone == cfg.gazeZone) return kMenuNothing;
        cfg.gazeZone = zone;
        return kMenuLook;
    }
    return kMenuNothing;
}

int alarmMinutesLeft(const AlarmSetting& alarm, int64_t now) {
    if (!alarm.enabled) return 0;
    return static_cast<int>((alarmTarget(alarm, now) - now + 59) / 60);
}

int adjustAlarmFromMenu(int item, int steps, int taps, MenuState& state, Config& cfg, int64_t now) {
    state.alarm = clampInt(state.alarm, 0, kAlarmCount - 1);
    AlarmSetting& alarm = cfg.alarms[state.alarm];
    const AlarmSetting before = alarm;
    switch (item) {
    case kItemAlarmIndex:
        state.alarm = wrap(state.alarm + taps, kAlarmCount);
        return kMenuNothing;
    case kItemAlarmEnabled:
        if (taps % 2 != 0) alarm.enabled = !alarm.enabled;
        break;
    case kItemAlarmHour:
        alarm.hour = wrap(alarm.hour + steps, 24);
        break;
    case kItemAlarmMinute:
        alarm.minute = wrap(alarm.minute + steps, 60);
        break;
    case kItemAlarmDaily:
        if (taps % 2 != 0) alarm.repeat = !alarm.repeat;
        break;
    case kItemAlarmIn: {
        if (steps == 0) break;
        // From the time it would ring at (or from now, on the minute, when it is off), 5 minutes per step.
        const int64_t from = alarm.enabled ? alarmTarget(alarm, now) : (now + 59) / 60 * 60;
        const int64_t at = std::min<int64_t>(from + static_cast<int64_t>(steps) * 300, now + 12 * 3600);
        if (at <= now) {
            alarm.enabled = false; // back to nothing
        } else {
            const WallTime t = fromSeconds(at);
            alarm.hour = t.hour;
            alarm.minute = t.minute;
            alarm.enabled = true;
            alarm.repeat = false; // once
        }
        break;
    }
    default:
        return kMenuNothing;
    }
    const bool changed = alarm.enabled != before.enabled || alarm.hour != before.hour || alarm.minute != before.minute ||
                         alarm.repeat != before.repeat;
    return changed ? kMenuAlarm : kMenuNothing;
}

MenuText menuText(const std::string& lang, const MenuState& state, const Position& pos, const Config& cfg, int secondsLeft, int64_t now) {
    struct Texts {
        const char* tabs[kMenuTabs];
        const char* names[kMenuItems];
        const char* tab;     // what left/right do on the row of tabs
        const char* options; // what down does there
        const char* choose;
        const char* change;
        const char* close;
        const char* closesIn;
        const char* center; // what left/right do on the action "centre in front of me"
        const char* none;   // no controller button chosen
        const char* press;  // waiting for the button
        const char* button; // "button 12"
        const char* pick;   // what right does on the controller button
        const char* clear;  // what left does there
        const char* yes;
        const char* no;
        const char* modes[kShowModes]; // how the clock is shown
        const char* zones[3];          // the zone of the gaze
    };
    static const Texts fr = {{"Position", "Affichage", "Commandes", "Alarme"},
                             {"Centrer devant moi", "Gauche / droite", "Hauteur", "Distance", "Rotation", "Inclinaison", "Affichage de l'heure", "Zone du regard", "Taille",
                              "Luminosit\xC3\xA9", "Fond sombre", "Bouton de centrage", "Fermeture du menu", "Alarme", "Active", "Heure",
                              "Minutes", "Tous les jours", "Sonner dans"},
                             "onglet", "options", "choisir", "modifier", "fermer", "Fermeture dans", "centrer",
                             "aucun", "appuie sur le bouton\xE2\x80\xA6", "bouton", "choisir un bouton", "aucun", "oui", "non",
                             {"toujours", "coup d'\xC5\x93il", "regard"}, {"\xC3\xA9troite", "moyenne", "large"}};
    static const Texts it = {{"Posizione", "Aspetto", "Comandi", "Sveglia"},
                             {"Centrare davanti a me", "Sinistra / destra", "Altezza", "Distanza", "Rotazione", "Inclinazione", "Visualizzazione dell'ora", "Zona dello sguardo", "Dimensione",
                              "Luminosit\xC3\xA0", "Sfondo scuro", "Pulsante per centrare", "Chiusura del menu", "Sveglia", "Attiva", "Ora",
                              "Minuti", "Ogni giorno", "Suonare tra"},
                             "scheda", "opzioni", "scegliere", "modificare", "chiudere", "Chiusura tra", "centrare",
                             "nessuno", "premi il pulsante\xE2\x80\xA6", "pulsante", "scegliere un pulsante", "nessuno", "s\xC3\xAC", "no",
                             {"sempre", "colpo d'occhio", "sguardo"}, {"stretta", "media", "larga"}};
    static const Texts en = {{"Position", "Display", "Controls", "Alarm"},
                             {"Centre in front of me", "Left / right", "Height", "Distance", "Rotation", "Tilt", "Clock shown", "Gaze zone", "Size", "Brightness",
                              "Dark background", "Centring button", "Menu closes after", "Alarm", "On", "Hour", "Minutes", "Every day",
                              "Ring in"},
                             "tab", "options", "choose", "change", "close", "Closes in", "centre",
                             "none", "press the button\xE2\x80\xA6", "button", "choose a button", "none", "yes", "no",
                             {"always", "at a glance", "when looked at"}, {"narrow", "medium", "wide"}};
    const Texts& t = lang == "fr" ? fr : lang == "it" ? it : en;
    const std::string cm = " cm", deg = "\xC2\xB0", pct = " %";
    // The controller button: its number as Windows shows it (from 1), then the device, shortened.
    std::string buttonText = t.none;
    if (state.learning) {
        buttonText = t.press;
    } else if (cfg.centerButton.valid()) {
        buttonText = std::string(t.button) + " " + std::to_string(cfg.centerButton.button + 1);
        std::string device = cfg.centerButton.name;
        if (device.size() > 16) {
            size_t cutAt = 16;
            while (cutAt > 0 && (static_cast<unsigned char>(device[cutAt]) & 0xC0) == 0x80) cutAt--; // not inside a character
            device = trim(device.substr(0, cutAt)) + "\xE2\x80\xA6";
        }
        if (!device.empty()) buttonText += " \xE2\x80\x93 " + device;
    } else if (cfg.keyCenter.vk != 0) { // a keyboard key, chosen in the settings program
        buttonText = formatHotkey(cfg.keyCenter);
        for (size_t at = 0; (at = buttonText.find('+', at)) != std::string::npos; at += 3) buttonText.replace(at, 1, " + ");
    }
    // The alarm shown in the tab "alarm".
    const int alarmIndex = clampInt(state.alarm, 0, kAlarmCount - 1);
    const AlarmSetting& alarm = cfg.alarms[alarmIndex];
    char hourText[16], minuteText[16];
    std::snprintf(hourText, sizeof(hourText), "%02d h", alarm.hour);
    std::snprintf(minuteText, sizeof(minuteText), "%02d", alarm.minute);
    const int minutesLeft = alarmMinutesLeft(alarm, now);
    const std::string values[kMenuItems] = {"\xE2\x86\x90 \xE2\x86\x92", // the action: the two arrows
                                            fmtDouble(pos.xCm) + cm,           fmtDouble(pos.yCm) + cm,
                                            fmtDouble(pos.distCm) + cm,        fmtDouble(pos.yawDeg) + deg,
                                            fmtDouble(pos.pitchDeg) + deg,     t.modes[showMode(cfg)],
                                            cfg.gaze ? t.zones[clampInt(cfg.gazeZone, 0, 2)] : "\xE2\x80\x94",
                                            std::to_string(cfg.sizePercent) + pct,
                                            std::to_string(cfg.brightness) + pct, std::to_string(cfg.bgOpacity) + pct,
                                            buttonText,                        std::to_string(cfg.menuCloseSeconds) + " s",
                                            std::to_string(alarmIndex + 1) + " / " + std::to_string(kAlarmCount),
                                            alarm.enabled ? t.yes : t.no,     hourText,
                                            minuteText,                        alarm.repeat ? t.yes : t.no,
                                            minutesLeft > 0 ? std::to_string(minutesLeft) + " min" : "\xE2\x80\x94"};
    MenuText out;
    for (const char* name : t.tabs) out.tabs.push_back(name);
    const int tab = clampInt(state.tab, 0, kMenuTabs - 1);
    for (int i = kTabFirst[tab]; i < kTabFirst[tab + 1]; i++) out.items.emplace_back(t.names[i], values[i]);
    std::string key = formatHotkey(cfg.keyMenu);
    for (size_t at = 0; (at = key.find('+', at)) != std::string::npos; at += 3) key.replace(at, 1, " + ");
    // U+2190..2193 arrows, U+00B7 middle dot
    const std::string dot = "  \xC2\xB7  ", leftRight = "Ctrl + \xE2\x86\x90 \xE2\x86\x92 : ";
    if (state.row == 0)
        out.help = leftRight + t.tab + dot + "Ctrl + \xE2\x86\x93 : " + t.options + dot + key + " : " + t.close;
    else if (menuItem(state) == kItemCenterButton)
        out.help = std::string("Ctrl + \xE2\x86\x92 : ") + t.pick + dot + "Ctrl + \xE2\x86\x90 : " + t.clear + dot + key + " : " + t.close;
    else
        out.help = std::string("Ctrl + \xE2\x86\x91 \xE2\x86\x93 : ") + t.choose + dot + leftRight +
                   (menuItem(state) == kItemCenter ? t.center : t.change) + dot + key + " : " + t.close;
    out.countdown = std::string(t.closesIn) + " " + std::to_string(std::max(0, secondsLeft)) + " s";
    return out;
}

// ---------------------------------------------------------------------------------------------
// Pose math
// ---------------------------------------------------------------------------------------------
namespace {
Quat mul(const Quat& a, const Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
} // namespace

Vec3 rotate(const Quat& q, const Vec3& v) {
    // v' = v + 2w(u x v) + 2(u x (u x v)), u = (x,y,z)
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 c1{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    const Vec3 c2{u.y * c1.z - u.z * c1.y, u.z * c1.x - u.x * c1.z, u.x * c1.y - u.y * c1.x};
    return {v.x + 2 * (q.w * c1.x + c2.x), v.y + 2 * (q.w * c1.y + c2.y), v.z + 2 * (q.w * c1.z + c2.z)};
}

Pose compose(const Pose& a, const Pose& b) {
    const Vec3 r = rotate(a.q, b.p);
    Pose out;
    out.q = mul(a.q, b.q);
    out.p = {a.p.x + r.x, a.p.y + r.y, a.p.z + r.z};
    return out;
}

Pose relativeTo(const Pose& p, const Pose& frame) {
    const Quat inv{-frame.q.x, -frame.q.y, -frame.q.z, frame.q.w};
    Pose out;
    out.q = mul(inv, p.q);
    out.p = rotate(inv, Vec3{p.p.x - frame.p.x, p.p.y - frame.p.y, p.p.z - frame.p.z});
    return out;
}

bool anchorFromHead(const Pose& head, Pose& anchor) {
    const Vec3 f = rotate(head.q, Vec3{0, 0, -1}); // gaze direction
    if (f.x * f.x + f.z * f.z < 0.04) return false; // looking almost straight up or down
    const double yaw = std::atan2(-f.x, -f.z);
    anchor.q = {0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
    anchor.p = head.p;
    return true;
}

static std::string anchorSection(const std::string& game) {
    return game.empty() ? "ancre" : "ancre:" + toLower(game);
}

bool loadAnchor(const Ini& ini, const std::string& game, Pose& anchor) {
    const std::string sec = anchorSection(game);
    double x, y, z, heading;
    if (!parseDouble(ini.get(sec, "x_cm"), x) || !parseDouble(ini.get(sec, "y_cm"), y) || !parseDouble(ini.get(sec, "z_cm"), z) ||
        !parseDouble(ini.get(sec, "cap_deg"), heading))
        return false;
    if (std::fabs(x) > 100000 || std::fabs(y) > 100000 || std::fabs(z) > 100000 || std::fabs(heading) > 360) return false;
    const double yaw = heading * kPi / 180.0;
    anchor.q = {0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
    anchor.p = {x / 100.0, y / 100.0, z / 100.0};
    return true;
}

bool dropOutdatedPosition(Ini& ini, const std::string& game) {
    if (game.empty()) return false;
    const std::string sec = positionSection(game);
    Pose unused;
    bool found = false;
    for (const std::string& name : ini.sections())
        if (name == sec) found = true;
    if (!found || loadAnchor(ini, game, unused)) return false;
    ini.removeSection(sec);
    return true;
}

void storeAnchor(Ini& ini, const std::string& game, const Pose& anchor) {
    const std::string sec = anchorSection(game);
    ini.set(sec, "x_cm", fmtDouble(anchor.p.x * 100.0));
    ini.set(sec, "y_cm", fmtDouble(anchor.p.y * 100.0));
    ini.set(sec, "z_cm", fmtDouble(anchor.p.z * 100.0));
    ini.set(sec, "cap_deg", fmtDouble(2.0 * std::atan2(anchor.q.y, anchor.q.w) * 180.0 / kPi));
}

bool chooseAnchor(const Pose& head, bool hasSaved, const Pose& saved, Pose& anchor, bool& reused) {
    reused = false;
    if (hasSaved) {
        const double dx = head.p.x - saved.p.x, dy = head.p.y - saved.p.y, dz = head.p.z - saved.p.z;
        if (dx * dx + dy * dy + dz * dz < 0.40 * 0.40) {
            anchor = saved;
            reused = true;
            return true;
        }
    }
    return anchorFromHead(head, anchor);
}

Pose poseFromPosition(const Position& pos) {
    const double yaw = pos.yawDeg * kPi / 180.0, pitch = pos.pitchDeg * kPi / 180.0;
    const Quat qYaw{0, std::sin(yaw / 2), 0, std::cos(yaw / 2)};
    const Quat qPitch{std::sin(pitch / 2), 0, 0, std::cos(pitch / 2)};
    Pose p;
    p.q = mul(qYaw, qPitch);
    p.p = {pos.xCm / 100.0, pos.yCm / 100.0, -pos.distCm / 100.0};
    return p;
}

double gazeAngleDeg(const Pose& head, const Vec3& target) {
    const Vec3 to{target.x - head.p.x, target.y - head.p.y, target.z - head.p.z};
    const double len = std::sqrt(to.x * to.x + to.y * to.y + to.z * to.z);
    if (len < 1e-6) return 180.0;
    const Vec3 fwd = rotate(head.q, Vec3{0, 0, -1});
    const double c = clampD((fwd.x * to.x + fwd.y * to.y + fwd.z * to.z) / len, -1.0, 1.0);
    return std::acos(c) * 180.0 / kPi;
}

bool GazeWatch::update(double angleDeg, double zoneDeg, int64_t nowMs) {
    // Once shown, the zone is a little wider and the clock stays a moment after the head has left it.
    const bool inside = angleDeg <= (m_on ? zoneDeg + 6.0 : zoneDeg);
    if (inside) {
        m_on = true;
        m_lastInside = nowMs;
    } else if (m_on && nowMs - m_lastInside > 400) {
        m_on = false;
    }
    return m_on;
}

bool centerOnHead(const Pose& head, const Position& current, Pose& anchor, Position& out) {
    Pose place;
    if (!anchorFromHead(head, place)) return false;
    anchor = place;
    out = current;
    out.xCm = 0.0;
    out.yawDeg = 0.0;
    return true;
}

bool placeAtGaze(const Pose& head, const Position& current, Position& out) {
    const Vec3 f = rotate(head.q, Vec3{0, 0, -1}); // gaze direction
    if (f.z > -0.2) return false;                  // looking sideways or backwards
    const double planeZ = -current.distCm / 100.0;
    const double t = (planeZ - head.p.z) / f.z;
    if (t < 0.05) return false; // the head is at the plane or beyond it
    auto round1 = [](double v) { return std::round(v * 10.0) / 10.0; };
    const double x = round1((head.p.x + f.x * t) * 100.0), y = round1((head.p.y + f.y * t) * 100.0);
    if (std::fabs(x) > 500.0 || std::fabs(y) > 500.0) return false;
    out = current;
    out.xCm = x;
    out.yCm = y;
    return true;
}

// ---------------------------------------------------------------------------------------------
// sRGB
// ---------------------------------------------------------------------------------------------
uint32_t dimColor(uint32_t rgb, int percent) {
    const int p = clampInt(percent, 0, 100);
    const uint32_t r = ((rgb >> 16) & 0xFF) * p / 100, g = ((rgb >> 8) & 0xFF) * p / 100, b = (rgb & 0xFF) * p / 100;
    return (r << 16) | (g << 8) | b;
}

double srgbToLinear(double c) { return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4); }
double linearToSrgb(double c) {
    c = clampD(c, 0.0, 1.0);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

} // namespace hourvr
