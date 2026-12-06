// hourVR - portable logic (no Windows or OpenXR dependency), unit-tested on any platform.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace hourvr {

// ---------------------------------------------------------------------------------------------
// INI file (UTF-8, "key=value", "[section]"), order and unknown keys are preserved.
// ---------------------------------------------------------------------------------------------
class Ini {
  public:
    void parse(const std::string& text);
    std::string serialize() const;

    bool has(const std::string& section, const std::string& key) const;
    std::string get(const std::string& section, const std::string& key, const std::string& def = "") const;
    void set(const std::string& section, const std::string& key, const std::string& value);
    void removeSection(const std::string& section);
    std::vector<std::string> sections() const;

  private:
    struct Section {
        std::string name;
        std::vector<std::pair<std::string, std::string>> entries;
    };
    std::vector<Section> m_sections;
    const Section* find(const std::string& name) const;
    Section* find(const std::string& name);
};

// ---------------------------------------------------------------------------------------------
// Hotkeys ("Ctrl+F12", "Ctrl+Alt+H", "Shift+VK123"...). Key names follow the .NET Keys enum.
// ---------------------------------------------------------------------------------------------
struct Hotkey {
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
    int vk = 0; // Windows virtual-key code, 0 = none

    bool operator==(const Hotkey& o) const { return ctrl == o.ctrl && alt == o.alt && shift == o.shift && vk == o.vk; }
};
bool parseHotkey(const std::string& text, Hotkey& out);
std::string formatHotkey(const Hotkey& hk);

// Edge detector: fires once when the full combination goes down.
class HotkeyTrigger {
  public:
    // isDown(vk) reports the live state of a virtual key.
    template <typename F> bool poll(const Hotkey& hk, F&& isDown) {
        bool down = false;
        if (hk.vk != 0) {
            const bool ctrl = isDown(0x11), alt = isDown(0x12), shift = isDown(0x10);
            down = isDown(hk.vk) && ctrl == hk.ctrl && alt == hk.alt && shift == hk.shift;
        }
        const bool fired = down && !m_wasDown;
        m_wasDown = down;
        return fired;
    }

  private:
    bool m_wasDown = false;
};

// A button of a game controller (steering wheel, button box...): the device as Windows names it
// for good on this PC, the button counted from 0, and the device's name for display.
// Saved as "device|button|name"; empty when no button is chosen.
struct PadButton {
    std::string device;
    int button = -1;
    std::string name;

    bool valid() const { return !device.empty() && button >= 0; }
    bool operator==(const PadButton& o) const { return device == o.device && button == o.button && name == o.name; }
};
bool parsePadButton(const std::string& text, PadButton& out);
std::string formatPadButton(const PadButton& b);

// A key held down in the adjustment menu: one step at once, then a steady repeat, faster after
// two seconds.
class KeyRepeat {
  public:
    // Number of steps to apply now. "nowMs" is any steady clock in milliseconds.
    int poll(bool down, int64_t nowMs);

  private:
    bool m_down = false;
    int64_t m_since = 0, m_next = 0;
};

// ---------------------------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------------------------
struct Position {
    double xCm = 0.0;      // right (+) / left (-) of the seat centre
    double yCm = -50.0;    // above (+) / below (-) eye level
    double distCm = 70.0;  // in front of the seat
    double yawDeg = 0.0;   // turned to the left (+) / right (-)
    double pitchDeg = -24.0; // tilted up (+) / down (-)

    bool operator==(const Position& o) const {
        return xCm == o.xCm && yCm == o.yCm && distCm == o.distCm && yawDeg == o.yawDeg && pitchDeg == o.pitchDeg;
    }
};

// One alarm. There are kAlarmCount of them: the first in the section "alarme", the others in
// "alarme:2", "alarme:3".
const int kAlarmCount = 3;
struct AlarmSetting {
    bool enabled = false;
    int hour = 22;
    int minute = 30;
    bool repeat = false; // ring every day instead of once
    std::string message;
};
std::string alarmSection(int index); // 0 -> "alarme", 1 -> "alarme:2"...

struct Config {
    bool visible = true;           // shown when a game starts; the key in the game only hides it for that session
    // Each command of the player: a keyboard key or a button of a game controller (steering wheel,
    // joystick, button box...), chosen in the settings program.
    Hotkey keyToggle{true, false, false, 0x22}; // Ctrl+PageDown: show / hide (a glance, in glance mode)
    Hotkey keyPlace{true, false, false, 0x6B};  // Ctrl+Add (numeric keypad +)
    Hotkey keyMenu{true, false, false, 0x6D};   // Ctrl+Subtract (numeric keypad -): the adjustment menu in the headset
    Hotkey keyCenter;                           // puts the clock back in front of the player (none unless chosen)
    Hotkey keyAlarmStop;                        // stops the alarm that rings (none unless chosen)
    Hotkey keyAlarmSnooze;                      // the alarm that rings will ring again later (none unless chosen)
    PadButton toggleButton, placeButton, menuButton, centerButton, alarmStopButton, alarmSnoozeButton;
    int menuCloseSeconds = 15;                  // the menu closes by itself after this long without a key (3..99)
    // Glance mode: the clock stays hidden and the show/hide command shows it for a few seconds.
    bool peek = false;
    int peekSeconds = 5; // 2..30
    // Gaze mode: the clock stays hidden and appears while the player turns the head towards it
    // (the show/hide command still shows it for a few seconds).
    bool gaze = false;
    int gazeZone = 1; // how close to the clock the head must point: 0 narrow, 1 medium, 2 wide
    // A line with the UTC time under the clock, in every game or in the games listed
    // (lower-case exe names separated by commas; empty or "*": every game).
    bool showUtc = false;
    std::string utcGames;
    bool showFps = false; // a line with the frames per second of the game
    bool format24h = true;
    bool showDate = true;
    uint32_t textColor = 0xFFFFFF; // 0xRRGGBB
    int brightness = 100;          // character brightness, percent (100 = the colour as chosen)
    int sizePercent = 40;          // character size
    int bgOpacity = 60;            // background opacity, percent
    std::string font = "Bahnschrift"; // font family (DIN style, easy to read)
    std::string language;          // "", "fr", "it", "en"

    AlarmSetting alarms[kAlarmCount];
    bool alarmSound = true;
    int alarmRingSeconds = 60;
    int snoozeMinutes = 10; // "ring again later": after this long (1..60)

    Position defaultPos;
    std::map<std::string, Position> gamePos; // key: lower-case exe name

    bool hiddenMode() const { return peek || gaze; } // the clock is hidden unless asked for
    double gazeDegrees() const;                      // the angle of the zone chosen
    const Position& positionFor(const std::string& game) const;
    bool utcFor(const std::string& game) const; // the UTC line is shown in this game

    void load(const Ini& ini);
    void store(Ini& ini) const; // writes every known key (unknown keys are left alone)
};

std::string positionSection(const std::string& game); // "" -> "position"
void storePosition(Ini& ini, const std::string& game, const Position& p);
std::string toLower(std::string s);

// ---------------------------------------------------------------------------------------------
// Time and alarm
// ---------------------------------------------------------------------------------------------
struct WallTime {
    int year = 2000, month = 1, day = 1, hour = 0, minute = 0, second = 0;
};
int64_t toSeconds(const WallTime& t); // naive local seconds since 1970-01-01
WallTime fromSeconds(int64_t s);
bool parseWallTime(const std::string& text, WallTime& out); // "YYYY-MM-DD HH:MM:SS"

std::string formatClock(const WallTime& t, bool format24h);
std::string formatCountdown(int64_t seconds); // "43:12" or "1:02:05"
// "14:32 UTC" for the local time "local" and the offset of the local time from UTC, in minutes.
std::string utcLine(const WallTime& local, int offsetMinutes);
std::string fpsLine(int fps); // "90 FPS"

// Frames per second from a count of frames read now and then: the rate over the last second or so.
class FpsMeter {
  public:
    // "frames": frames counted since the start; "nowMs": a steady clock. Returns the rate, 0 until known.
    int update(uint32_t frames, int64_t nowMs);

  private:
    bool m_started = false;
    uint32_t m_frames = 0;
    int64_t m_since = 0;
    int m_fps = 0;
};

class Alarm {
  public:
    enum class Event { None, Started, Stopped };

    // Call whenever the configuration may have changed.
    void configure(bool enabled, int hour, int minute, bool repeat, int ringSeconds, int64_t now);
    Event tick(int64_t now);
    void acknowledge(); // stops the ringing
    // "Ring again later": stops the ringing and rings once more in "minutes", whatever the settings
    // become meanwhile. Does nothing when the alarm is not ringing.
    void snooze(int64_t now, int minutes);
    void cancelSnooze();

    bool enabled() const { return m_enabled; }
    bool ringing() const { return m_ringing; }
    bool snoozed() const { return m_snoozeAt != 0; }
    // When it rings next (the "ring again later" included), 0 when nothing is planned.
    int64_t nextAt() const;
    int64_t secondsRemaining(int64_t now) const; // until the next ring
    int hour() const { return m_hour; }
    int minute() const { return m_minute; }
    // True once after a non-repeating alarm fired: the caller should save "alarm disabled".
    bool takeDisableRequest();

  private:
    bool m_enabled = false;
    int m_hour = 0, m_minute = 0;
    bool m_repeat = false;
    int m_ringSeconds = 60;
    int64_t m_nextAt = 0;
    bool m_ringing = false;
    int64_t m_ringStart = 0;
    bool m_disableRequest = false;
    bool m_pendingStop = false;
    int64_t m_snoozeAt = 0;
};

// ---------------------------------------------------------------------------------------------
// Texts
// ---------------------------------------------------------------------------------------------
std::string resolveLanguage(const std::string& configured, const std::string& systemLocale);
std::string alarmLabel(const std::string& lang);     // "Alarme"
std::string alarmLine(const std::string& lang, int hour, int minute, int64_t secondsRemaining);
std::string bannerText(const std::string& lang, int hour, int minute, const std::string& message);

// ---------------------------------------------------------------------------------------------
// Adjustment menu in the headset. The menu key opens and closes it. At the top, a row of tabs:
// Ctrl+Left/Right go from one tab to the other. Ctrl+Down goes down into the options of the
// tab, Ctrl+Up back up; on an option, Ctrl+Left/Right change its value.
// ---------------------------------------------------------------------------------------------
// Options of the tabs "position", "display", "controls" and "alarm", in this order.
enum MenuItemId {
    kItemCenter = 0, // an action, not a value: puts the clock straight in front of the player
    kItemX,
    kItemY,
    kItemDistance,
    kItemYaw,
    kItemPitch,
    kItemShowMode, // how the clock is shown: always, at a glance (a key or button), when looked at
    kItemGazeZone, // "when looked at": how close to the clock the head must point
    kItemSize,
    kItemBrightness,
    kItemBackground,
    kItemCenterButton, // the controller button that recentres: right = choose it by pressing it, left = none
    kItemMenuClose,    // seconds before the menu closes by itself
    kItemAlarmIndex,   // which of the alarms the lines below show and change
    kItemAlarmEnabled,
    kItemAlarmHour,
    kItemAlarmMinute,
    kItemAlarmDaily,
    kItemAlarmIn,      // "ring in": the alarm rings once, so many minutes from now (5 by 5)
    kMenuItems
};
const int kMenuTabs = 4;
struct MenuState {
    int tab = 0;
    int row = 0; // 0: the row of tabs; 1 and more: an option of the tab
    bool learning = false; // waiting for the controller button to be pressed
    int alarm = 0; // the alarm shown in the tab "alarm" (0 = the first)
};
int menuTabSize(int tab);
// Ctrl+Down (+) / Ctrl+Up (-): goes round, through the row of tabs.
void menuMoveRow(MenuState& state, int steps);
// Ctrl+Right (+) / Ctrl+Left (-) on the row of tabs: the next tab; does nothing on an option.
void menuMoveTab(MenuState& state, int steps);
// The option selected, or -1 on the row of tabs.
int menuItem(const MenuState& state);
enum MenuChange { kMenuNothing = 0, kMenuPosition = 1, kMenuLook = 2, kMenuAlarm = 4 };
// Changes an option: right (+) raises the value, left (-) lowers it. Returns what changed.
int adjustFromMenu(int item, int steps, Position& pos, Config& cfg);
// How the clock is shown, as one choice out of three.
enum ShowMode { kShowAlways = 0, kShowGlance, kShowGaze, kShowModes };
int showMode(const Config& cfg);
void setShowMode(Config& cfg, int mode);
// The options changed one press at a time (how the clock is shown, the zone of the gaze).
// Returns kMenuLook when one changed.
int adjustModeFromMenu(int item, int taps, Config& cfg);
// The same for the options of the tab "alarm". "steps" counts a key held down (hour, minutes,
// "ring in"); "taps" counts each press once (which alarm, on / off, every day). "now": local seconds.
// Returns kMenuAlarm when a setting of an alarm changed.
int adjustAlarmFromMenu(int item, int steps, int taps, MenuState& state, Config& cfg, int64_t now);
// Minutes until the alarm rings (rounded up), 0 when it is off.
int alarmMinutesLeft(const AlarmSetting& alarm, int64_t now);
struct MenuText {
    std::vector<std::string> tabs;
    std::vector<std::pair<std::string, std::string>> items; // options of the tab shown: name, value
    std::string help;
    std::string countdown; // "closes in 12 s"
};
// "secondsLeft": what remains before the menu closes by itself. "now": local seconds, for "ring in".
MenuText menuText(const std::string& lang, const MenuState& state, const Position& pos, const Config& cfg, int secondsLeft,
                  int64_t now = 0);

// ---------------------------------------------------------------------------------------------
// Pose math (OpenXR conventions: right-handed, +Y up, -Z forward)
// ---------------------------------------------------------------------------------------------
struct Vec3 {
    double x = 0, y = 0, z = 0;
};
struct Quat {
    double x = 0, y = 0, z = 0, w = 1;
};
struct Pose {
    Quat q;
    Vec3 p;
};
Vec3 rotate(const Quat& q, const Vec3& v);
// The pose "b", given in the frame "a", expressed in the frame "a" itself is given in.
Pose compose(const Pose& a, const Pose& b);
// The pose "p" as seen from the frame "frame" (the inverse of compose).
Pose relativeTo(const Pose& p, const Pose& frame);
// Where the player sits and which way they face: the head's position and heading, without its
// nod or roll. The panel's position is counted from there. False when the head looks almost
// straight up or down (no usable heading).
bool anchorFromHead(const Pose& head, Pose& anchor);
// The player's place is kept in the settings file, one per game ("[ancre:game.exe]"), so that
// the panel comes back to the same spot of the cockpit the next time this game is played.
bool loadAnchor(const Ini& ini, const std::string& game, Pose& anchor);
// A game's own position saved without the player's place dates from a version that counted it
// from the runtime's origin: it would put the panel somewhere else. Removes it (the game goes
// back to the setting for all games) and returns true when there was one.
bool dropOutdatedPosition(Ini& ini, const std::string& game);
void storeAnchor(Ini& ini, const std::string& game, const Pose& anchor);
// At the start of a session: the place kept from last time when the head is still near it (the
// runtime's origin has not moved), otherwise a new place taken from the head. False when neither
// is usable yet.
bool chooseAnchor(const Pose& head, bool hasSaved, const Pose& saved, Pose& anchor, bool& reused);
Pose poseFromPosition(const Position& pos);
// Gaze mode. The angle, in degrees, between the way the head points and the direction of a
// point (the centre of the clock); 180 when the head is on the point.
double gazeAngleDeg(const Pose& head, const Vec3& target);
// Decides whether the clock is looked at: it appears as soon as the head points inside the
// zone, and goes away once the head has pointed clearly outside for a short while, so that it
// does not flicker at the edge.
class GazeWatch {
  public:
    bool update(double angleDeg, double zoneDeg, int64_t nowMs);
    void reset() { m_on = false; }

  private:
    bool m_on = false;
    int64_t m_lastInside = 0;
};
// "Centre in front of me": the player's place becomes where the head is and the way it faces
// now, and the panel goes straight ahead, squarely facing the player (no left/right offset, no
// rotation); height, distance and tilt stay. False when the head looks almost straight up or down.
bool centerOnHead(const Pose& head, const Position& current, Pose& anchor, Position& out);
// Moves the panel to the point the head looks at, on the plane at the panel's current distance:
// only left/right and height change; distance, rotation and tilt stay as they are.
// False when the gaze does not reach that plane (looking sideways, or the head is beyond it).
bool placeAtGaze(const Pose& head, const Position& current, Position& out);

// ---------------------------------------------------------------------------------------------
// Colour helpers
// ---------------------------------------------------------------------------------------------
double srgbToLinear(double c);
double linearToSrgb(double c);
// The colour 0xRRGGBB at "percent" of its brightness (100 = unchanged).
uint32_t dimColor(uint32_t rgb, int percent);

} // namespace hourvr
