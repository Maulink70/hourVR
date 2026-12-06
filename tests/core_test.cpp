// Unit tests of the portable logic. Runs on any platform.
#include "../layer/core.h"

#include <cmath>
#include <cstdio>
#include <string>

using namespace hourvr;

static int g_failed = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);       \
            g_failed++;                                                          \
        }                                                                        \
    } while (0)
#define CHECK_EQ(a, b)                                                                              \
    do {                                                                                            \
        const auto va = (a);                                                                        \
        const auto vb = (b);                                                                        \
        if (!(va == vb)) {                                                                          \
            std::printf("FAILED %s:%d: %s == %s\n", __FILE__, __LINE__, #a, #b);                   \
            g_failed++;                                                                             \
        }                                                                                           \
    } while (0)
#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))

static int64_t at(int y, int mo, int d, int h, int mi, int s) { return toSeconds(WallTime{y, mo, d, h, mi, s}); }

static void testIni() {
    Ini ini;
    ini.parse("\xEF\xBB\xBF; comment\r\n[General]\r\nvisible = 0\r\ninconnu=abc\r\n\r\n[position:AMS2AVX.exe]\r\nx_cm=12,5\r\n");
    CHECK_EQ(ini.get("general", "visible"), std::string("0"));
    CHECK_EQ(ini.get("GENERAL", "Visible"), std::string("0"));
    CHECK_EQ(ini.get("general", "absent", "d"), std::string("d"));
    CHECK(ini.has("position:ams2avx.exe", "x_cm"));
    ini.set("general", "visible", "1");
    ini.set("alarme", "heure", "07:05");
    Ini again;
    again.parse(ini.serialize());
    CHECK_EQ(again.get("general", "visible"), std::string("1"));
    CHECK_EQ(again.get("general", "inconnu"), std::string("abc")); // unknown keys survive
    CHECK_EQ(again.get("alarme", "heure"), std::string("07:05"));
    again.removeSection("position:ams2avx.exe");
    CHECK(!again.has("position:ams2avx.exe", "x_cm"));
}

static void testHotkeys() {
    Hotkey hk;
    CHECK(parseHotkey("Ctrl+F12", hk));
    CHECK(hk.ctrl && !hk.alt && !hk.shift && hk.vk == 0x7B);
    CHECK_EQ(formatHotkey(hk), std::string("Ctrl+F12"));
    CHECK(parseHotkey("ctrl + alt + h", hk));
    CHECK(hk.ctrl && hk.alt && hk.vk == 'H');
    CHECK_EQ(formatHotkey(hk), std::string("Ctrl+Alt+H"));
    CHECK(parseHotkey("Shift+NumPad5", hk));
    CHECK(hk.shift && hk.vk == 0x65);
    CHECK(parseHotkey("Ctrl+D7", hk));
    CHECK_EQ(hk.vk, static_cast<int>('7'));
    CHECK_EQ(formatHotkey(hk), std::string("Ctrl+D7"));
    CHECK(parseHotkey("Alt+VK220", hk));
    CHECK_EQ(hk.vk, 220);
    CHECK_EQ(formatHotkey(hk), std::string("Alt+VK220"));
    CHECK(parseHotkey("PageDown", hk));
    CHECK_EQ(hk.vk, 0x22);
    CHECK(parseHotkey("", hk));
    CHECK_EQ(hk.vk, 0);
    CHECK(!parseHotkey("Ctrl+", hk));
    CHECK(!parseHotkey("Ctrl+Bidule", hk));
    CHECK(!parseHotkey("A+B", hk));

    // Every formatted key parses back to itself.
    for (int vk = 1; vk < 256; vk++) {
        if (vk == 0x10 || vk == 0x11 || vk == 0x12) continue;
        Hotkey a{true, false, true, vk}, b;
        CHECK(parseHotkey(formatHotkey(a), b));
        CHECK(a == b);
    }

    // Edge detection with exact modifiers.
    Hotkey toggle;
    parseHotkey("Ctrl+F12", toggle);
    HotkeyTrigger trig;
    bool ctrl = false, alt = false, f12 = false;
    auto down = [&](int vk) { return vk == 0x11 ? ctrl : vk == 0x12 ? alt : vk == 0x7B ? f12 : false; };
    CHECK(!trig.poll(toggle, down));
    f12 = true;
    CHECK(!trig.poll(toggle, down)); // F12 alone
    ctrl = true;
    CHECK(trig.poll(toggle, down)); // fires once
    CHECK(!trig.poll(toggle, down)); // held
    f12 = false;
    CHECK(!trig.poll(toggle, down));
    f12 = true;
    alt = true;
    CHECK(!trig.poll(toggle, down)); // Ctrl+Alt+F12 is another combination
    alt = false;
    CHECK(trig.poll(toggle, down));
}

static void testConfig() {
    Config def;
    CHECK_EQ(formatHotkey(def.keyToggle), std::string("Ctrl+PageDown"));
    CHECK_EQ(def.sizePercent, 40);
    CHECK_NEAR(def.defaultPos.yCm, -50.0, 1e-9);
    CHECK_NEAR(def.defaultPos.pitchDeg, -24.0, 1e-9);
    Ini ini;
    ini.parse("[general]\nvisible=1\nafficher_heure=0\nluminosite=55\ntouche_afficher=Ctrl+Alt+H\ncouleur=#FFAA00\ntaille=150\nfond_opacite=250\n"
              "[alarme]\nactive=1\nheure=06:45\nmessage=Pause\n"
              "[position]\nx_cm=5\ny_cm=-20\ndistance_cm=60\n"
              "[position:AMS2AVX.exe]\nx_cm=-12.5\nrotation_deg=15\n");
    Config c;
    c.load(ini);
    CHECK(!c.visible); // the older key "visible" no longer counts
    CHECK_EQ(c.brightness, 55);
    CHECK_EQ(def.brightness, 100);
    CHECK(def.visible);
    CHECK_EQ(formatHotkey(c.keyToggle), std::string("Ctrl+Alt+H"));
    CHECK_EQ(c.textColor, 0xFFAA00u);
    CHECK_EQ(c.sizePercent, 150);
    CHECK_EQ(c.bgOpacity, 100); // clamped
    CHECK(c.alarms[0].enabled);
    CHECK_EQ(c.alarms[0].hour, 6);
    CHECK_EQ(c.alarms[0].minute, 45);
    CHECK_EQ(c.alarms[0].message, std::string("Pause"));
    CHECK(!c.alarms[1].enabled && !c.alarms[2].enabled); // a settings file from before the three alarms
    CHECK_NEAR(c.defaultPos.distCm, 60.0, 1e-9);
    const Position& p = c.positionFor("ams2avx.EXE");
    CHECK_NEAR(p.xCm, -12.5, 1e-9);
    CHECK_NEAR(p.yCm, -20.0, 1e-9); // falls back to the default position's value
    CHECK_NEAR(p.yawDeg, 15.0, 1e-9);
    CHECK(c.positionFor("autre.exe") == c.defaultPos);

    // Round trip.
    Ini out;
    c.store(out);
    Config c2;
    Ini reparsed;
    reparsed.parse(out.serialize());
    c2.load(reparsed);
    CHECK_EQ(c2.visible, c.visible);
    CHECK(c2.keyToggle == c.keyToggle);
    CHECK_EQ(c2.textColor, c.textColor);
    CHECK_EQ(c2.alarms[0].hour, c.alarms[0].hour);
    CHECK(c2.positionFor("ams2avx.exe") == c.positionFor("ams2avx.exe"));

    // Garbage falls back to defaults.
    Ini bad;
    bad.parse("[general]\ntouche_afficher=???\ncouleur=rouge\ntaille=abc\n[alarme]\nheure=25:99\n");
    Config c3;
    c3.load(bad);
    CHECK(c3.keyToggle == def.keyToggle);
    CHECK_EQ(c3.textColor, def.textColor);
    CHECK_EQ(c3.sizePercent, def.sizePercent);
    CHECK_EQ(c3.alarms[0].hour, def.alarms[0].hour);

    // Three alarms, each in its own section; the sound, the ring time and the delay of "ring again later" are shared.
    CHECK_EQ(alarmSection(0), std::string("alarme"));
    CHECK_EQ(alarmSection(2), std::string("alarme:3"));
    Ini three;
    three.parse("[alarme]\nactive=0\nheure=07:00\nson=0\nduree_s=30\nreport_min=90\n"
                "[alarme:2]\nactive=1\nheure=12:15\nrepeter=1\nmessage=Repas\n[alarme:3]\nactive=1\nheure=99:00\n");
    Config c4;
    c4.load(three);
    CHECK(!c4.alarms[0].enabled && c4.alarms[0].hour == 7);
    CHECK(c4.alarms[1].enabled && c4.alarms[1].hour == 12 && c4.alarms[1].minute == 15 && c4.alarms[1].repeat);
    CHECK_EQ(c4.alarms[1].message, std::string("Repas"));
    CHECK(c4.alarms[2].enabled && c4.alarms[2].hour == def.alarms[2].hour && !c4.alarms[2].repeat);
    CHECK(!c4.alarmSound);
    CHECK_EQ(c4.alarmRingSeconds, 30);
    CHECK_EQ(c4.snoozeMinutes, 60); // clamped
    CHECK_EQ(def.snoozeMinutes, 10);
    Ini threeOut;
    c4.store(threeOut);
    CHECK_EQ(threeOut.get("alarme:2", "heure"), std::string("12:15"));
    CHECK_EQ(threeOut.get("alarme:2", "message"), std::string("Repas"));
    CHECK_EQ(threeOut.get("alarme", "report_min"), std::string("60"));

    // Every command: a keyboard key or a controller button.
    Ini keys;
    keys.parse("[general]\ntouche_afficher=\nbouton_afficher={A}|3|Volant\nbouton_placer={B}|0|Manette\nbouton_reglage={A}|11|Volant\n"
               "touche_alarme_arreter=Ctrl+F8\nbouton_alarme_reporter={B}|5|Manette\ncoup_oeil=1\ncoup_oeil_s=99\nfps=1\n");
    Config c5;
    c5.load(keys);
    CHECK_EQ(c5.keyToggle.vk, 0); // no key: the button was chosen instead
    CHECK(c5.toggleButton.valid() && c5.toggleButton.button == 3 && c5.toggleButton.device == "{A}");
    CHECK(c5.placeButton.valid() && c5.placeButton.button == 0);
    CHECK(c5.keyPlace == def.keyPlace); // its key is untouched
    CHECK(c5.menuButton.valid() && c5.menuButton.button == 11);
    CHECK_EQ(formatHotkey(c5.keyAlarmStop), std::string("Ctrl+F8"));
    CHECK(!c5.alarmStopButton.valid());
    CHECK_EQ(c5.keyAlarmSnooze.vk, 0);
    CHECK(c5.alarmSnoozeButton.valid() && c5.alarmSnoozeButton.button == 5);
    CHECK(c5.peek);
    CHECK_EQ(c5.peekSeconds, 30); // clamped
    CHECK(c5.showFps);
    CHECK(!def.peek && def.peekSeconds == 5 && !def.showFps && !def.showUtc);
    CHECK(def.keyAlarmStop.vk == 0 && def.keyAlarmSnooze.vk == 0 && !def.toggleButton.valid());
    Ini keysOut;
    c5.store(keysOut);
    Config c6;
    c6.load(keysOut);
    CHECK(c6.toggleButton == c5.toggleButton && c6.alarmSnoozeButton == c5.alarmSnoozeButton && c6.keyAlarmStop == c5.keyAlarmStop);
    CHECK(c6.peek && c6.peekSeconds == 30 && c6.showFps);

    // The UTC line: in every game, or in the games listed only.
    Config utc;
    CHECK(!utc.utcFor("msfs.exe"));
    utc.showUtc = true;
    CHECK(utc.utcFor("msfs.exe")); // no list: every game
    utc.utcGames = "*";
    CHECK(utc.utcFor("ams2avx.exe"));
    utc.utcGames = "FlightSimulator2024.exe, ets2.exe";
    CHECK(utc.utcFor("flightsimulator2024.EXE"));
    CHECK(utc.utcFor("ets2.exe"));
    CHECK(!utc.utcFor("ams2avx.exe"));
    utc.showUtc = false;
    CHECK(!utc.utcFor("ets2.exe"));
    Ini utcIni;
    utcIni.parse("[general]\nutc=1\nutc_jeux= msfs.exe \n");
    Config c7;
    c7.load(utcIni);
    CHECK(c7.showUtc && c7.utcGames == "msfs.exe" && c7.utcFor("msfs.exe") && !c7.utcFor("autre.exe"));
}

static void testTime() {
    CHECK_EQ(toSeconds(WallTime{1970, 1, 1, 0, 0, 0}), static_cast<int64_t>(0));
    const WallTime t{2026, 12, 5, 21, 47, 9};
    const WallTime back = fromSeconds(toSeconds(t));
    CHECK(back.year == 2026 && back.month == 12 && back.day == 5 && back.hour == 21 && back.minute == 47 && back.second == 9);
    const WallTime next = fromSeconds(at(2028, 2, 28, 23, 59, 59) + 1); // leap year
    CHECK(next.month == 2 && next.day == 29 && next.hour == 0);
    WallTime parsed;
    CHECK(parseWallTime("2026-12-05 21:47:00", parsed));
    CHECK(parsed.day == 5 && parsed.hour == 21);
    CHECK(!parseWallTime("demain", parsed));
    CHECK_EQ(formatClock(t, true), std::string("21:47"));
    CHECK_EQ(formatClock(t, false), std::string("9:47 PM"));
    CHECK_EQ(formatClock(WallTime{2026, 1, 1, 0, 5, 0}, false), std::string("12:05 AM"));
    CHECK_EQ(formatClock(WallTime{2026, 1, 1, 7, 5, 0}, true), std::string("07:05"));
    CHECK_EQ(formatCountdown(43 * 60 + 12), std::string("43:12"));
    CHECK_EQ(formatCountdown(3725), std::string("1:02:05"));
    CHECK_EQ(formatCountdown(-5), std::string("00:00"));

    // UTC line: the local time minus the offset of the time zone, always on 24 hours.
    CHECK_EQ(utcLine(WallTime{2026, 12, 5, 21, 47, 9}, 60), std::string("20:47 UTC"));
    CHECK_EQ(utcLine(WallTime{2026, 7, 1, 1, 5, 0}, 120), std::string("23:05 UTC")); // the day before
    CHECK_EQ(utcLine(WallTime{2026, 7, 1, 20, 0, 0}, -300), std::string("01:00 UTC"));
    CHECK_EQ(utcLine(WallTime{2026, 7, 1, 12, 0, 0}, 330), std::string("06:30 UTC"));
    CHECK_EQ(fpsLine(90), std::string("90 FPS"));
    CHECK_EQ(fpsLine(-3), std::string("0 FPS"));

    // Frames per second: nothing until a full second has been measured, then the rate of the last second.
    FpsMeter fps;
    CHECK_EQ(fps.update(1000, 5000), 0);
    CHECK_EQ(fps.update(1045, 5500), 0);
    CHECK_EQ(fps.update(1090, 6000), 90);
    CHECK_EQ(fps.update(1100, 6400), 90); // unchanged until the next full second
    CHECK_EQ(fps.update(1163, 7400), 52); // 73 frames in the 1.4 s since the last measure
    CHECK_EQ(fps.update(1163, 8500), 0);  // the game no longer submits frames
    FpsMeter wrap;
    wrap.update(0xFFFFFFF0u, 0);
    CHECK_EQ(wrap.update(0x00000050u, 1000), 96); // the counter went round
}

static void testAlarm() {
    // One-shot alarm at 22:30, configured at 21:47.
    Alarm a;
    int64_t now = at(2026, 12, 5, 21, 47, 0);
    a.configure(true, 22, 30, false, 60, now);
    CHECK(a.enabled());
    CHECK_EQ(a.secondsRemaining(now), static_cast<int64_t>(43 * 60));
    CHECK(a.tick(now) == Alarm::Event::None);
    now = at(2026, 12, 5, 22, 29, 59);
    CHECK(a.tick(now) == Alarm::Event::None);
    CHECK_EQ(a.secondsRemaining(now), static_cast<int64_t>(1));
    now = at(2026, 12, 5, 22, 30, 0);
    CHECK(a.tick(now) == Alarm::Event::Started);
    CHECK(a.ringing());
    CHECK(!a.enabled());            // one-shot: no longer armed
    CHECK(a.takeDisableRequest());  // caller must save "disabled"
    CHECK(!a.takeDisableRequest()); // only once
    // The saved configuration comes back as "disabled": the ring must go on.
    a.configure(false, 22, 30, false, 60, now);
    CHECK(a.ringing());
    CHECK(a.tick(now + 30) == Alarm::Event::None);
    CHECK(a.tick(now + 60) == Alarm::Event::Stopped); // rings for 60 s
    CHECK(!a.ringing());
    CHECK(a.tick(now + 86400) == Alarm::Event::None); // does not ring the next day

    // Acknowledge stops the ring.
    Alarm b;
    now = at(2026, 12, 5, 10, 0, 0);
    b.configure(true, 10, 1, false, 60, now);
    CHECK(b.tick(now + 60) == Alarm::Event::Started);
    b.acknowledge();
    CHECK(!b.ringing());
    CHECK(b.tick(now + 61) == Alarm::Event::Stopped);
    CHECK(b.tick(now + 62) == Alarm::Event::None);

    // Daily alarm: rings again the next day; a time already past today is for tomorrow.
    Alarm c;
    now = at(2026, 12, 5, 23, 0, 0);
    c.configure(true, 22, 30, true, 10, now);
    CHECK_EQ(c.secondsRemaining(now), static_cast<int64_t>(23 * 3600 + 30 * 60));
    CHECK(c.tick(at(2026, 12, 6, 22, 29, 0)) == Alarm::Event::None);
    CHECK(c.tick(at(2026, 12, 6, 22, 30, 1)) == Alarm::Event::Started);
    CHECK(c.enabled());
    CHECK(!c.takeDisableRequest());
    CHECK(c.tick(at(2026, 12, 6, 22, 30, 11)) == Alarm::Event::Stopped);
    CHECK_EQ(c.secondsRemaining(at(2026, 12, 6, 22, 31, 0)), static_cast<int64_t>(86400 - 60));
    CHECK(c.tick(at(2026, 12, 7, 22, 30, 0)) == Alarm::Event::Started);

    // Changing the time re-arms; an unchanged configuration does not move the target.
    Alarm d;
    now = at(2026, 12, 5, 12, 0, 0);
    d.configure(true, 13, 0, false, 60, now);
    d.configure(true, 13, 0, false, 60, now + 600);
    CHECK_EQ(d.secondsRemaining(now + 600), static_cast<int64_t>(3000));
    d.configure(true, 12, 30, false, 60, now + 600);
    CHECK_EQ(d.secondsRemaining(now + 600), static_cast<int64_t>(1200));
    d.configure(false, 12, 30, false, 60, now + 700);
    CHECK(!d.enabled());
    CHECK(d.tick(at(2026, 12, 5, 12, 30, 0)) == Alarm::Event::None);

    // PC back from sleep long after the alarm: no late ring, the daily alarm stays armed.
    Alarm e;
    now = at(2026, 12, 5, 12, 0, 0);
    e.configure(true, 12, 30, true, 60, now);
    CHECK(e.tick(at(2026, 12, 5, 15, 0, 0)) == Alarm::Event::None);
    CHECK(!e.ringing());
    CHECK(e.tick(at(2026, 12, 6, 12, 30, 0)) == Alarm::Event::Started);

    // "Ring again later": the ring stops and comes back after the delay, once, also for a one-shot
    // alarm that has switched itself off meanwhile.
    Alarm f;
    now = at(2026, 12, 5, 7, 0, 0);
    f.configure(true, 7, 0, false, 60, now - 60);
    CHECK(f.tick(now) == Alarm::Event::Started);
    CHECK(f.takeDisableRequest());
    CHECK_EQ(f.nextAt(), static_cast<int64_t>(0)); // nothing planned while it rings
    f.snooze(now + 5, 10);
    CHECK(!f.ringing() && f.snoozed());
    CHECK(f.tick(now + 6) == Alarm::Event::Stopped);
    f.configure(false, 7, 0, false, 60, now + 7); // the settings come back with the alarm off
    CHECK(f.snoozed());
    CHECK_EQ(f.nextAt(), now + 5 + 600);
    CHECK_EQ(f.secondsRemaining(now + 65), static_cast<int64_t>(540));
    CHECK(f.tick(now + 604) == Alarm::Event::None);
    CHECK(f.tick(now + 605) == Alarm::Event::Started);
    CHECK(f.ringing() && !f.snoozed());
    f.snooze(now + 610, 1); // again
    CHECK(f.tick(now + 611) == Alarm::Event::Stopped);
    CHECK(f.tick(now + 670) == Alarm::Event::Started);
    f.acknowledge();
    CHECK(f.tick(now + 671) == Alarm::Event::Stopped);
    CHECK(!f.snoozed() && f.nextAt() == 0);
    CHECK(f.tick(now + 5000) == Alarm::Event::None);

    // Asked while nothing rings: nothing happens. A planned "ring again" can be cancelled.
    Alarm g;
    now = at(2026, 12, 5, 9, 0, 0);
    g.configure(true, 9, 30, true, 60, now);
    g.snooze(now, 10);
    CHECK(!g.snoozed());
    CHECK(g.tick(now + 1800) == Alarm::Event::Started);
    g.snooze(now + 1810, 15);
    CHECK(g.tick(now + 1811) == Alarm::Event::Stopped);
    CHECK_EQ(g.nextAt(), now + 1810 + 900); // sooner than tomorrow's ring
    g.cancelSnooze();
    CHECK(!g.snoozed());
    CHECK_EQ(g.nextAt(), now + 1800 + 86400); // the daily alarm is still there
    CHECK(g.tick(now + 1810 + 900) == Alarm::Event::None);
    // After a long sleep of the PC the late "ring again" is dropped.
    Alarm h;
    h.configure(true, 9, 30, false, 60, now);
    CHECK(h.tick(now + 1800) == Alarm::Event::Started);
    h.snooze(now + 1800, 5);
    CHECK(h.tick(now + 1801) == Alarm::Event::Stopped);
    CHECK(h.tick(now + 9000) == Alarm::Event::None);
    CHECK(!h.snoozed() && !h.ringing());
}

static void testTexts() {
    CHECK_EQ(resolveLanguage("", "fr-CH"), std::string("fr"));
    CHECK_EQ(resolveLanguage("", "it-IT"), std::string("it"));
    CHECK_EQ(resolveLanguage("", "de-CH"), std::string("en"));
    CHECK_EQ(resolveLanguage("IT", "fr-CH"), std::string("it"));
    CHECK_EQ(alarmLine("fr", 22, 30, 43 * 60 + 12), std::string("Alarme 22:30   \xE2\x88\x92" "43:12"));
    CHECK_EQ(bannerText("fr", 7, 5, ""), std::string("ALARME 07:05"));
    CHECK_EQ(bannerText("it", 7, 5, " Pausa "), std::string("SVEGLIA 07:05 \xE2\x80\x93 Pausa"));
}

static void testPose() {
    // Default-like position: straight ahead, below eye level, tilted up towards the eyes.
    Position pos;
    pos.xCm = 10;
    pos.yCm = -30;
    pos.distCm = 70;
    pos.yawDeg = 0;
    pos.pitchDeg = -23;
    const Pose p = poseFromPosition(pos);
    CHECK_NEAR(p.p.x, 0.10, 1e-9);
    CHECK_NEAR(p.p.y, -0.30, 1e-9);
    CHECK_NEAR(p.p.z, -0.70, 1e-9);
    const Vec3 n = rotate(p.q, Vec3{0, 0, 1}); // visible side of the quad
    CHECK(n.z > 0.9); // faces the user...
    CHECK(n.y > 0.3); // ...and upwards, towards the eyes

    // Yaw to the left turns the panel's back towards -X.
    Position left;
    left.yawDeg = 90;
    left.pitchDeg = 0;
    const Vec3 f = rotate(poseFromPosition(left).q, Vec3{0, 0, -1});
    CHECK_NEAR(f.x, -1.0, 1e-9);
    CHECK_NEAR(f.z, 0.0, 1e-9);

    // Placing with the key: the panel goes where the head looks, on the plane at its current distance.
    // Only left/right and height change.
    Pose head;
    head.p = {0.05, 0.10, 0.20};
    const double yaw = 30 * 3.14159265358979323846 / 180, pitch = -20 * 3.14159265358979323846 / 180;
    Position look;
    look.yawDeg = 30;
    look.pitchDeg = -20;
    head.q = poseFromPosition(look).q;
    Position current;
    current.xCm = 3;
    current.yCm = -50;
    current.distCm = 70;
    current.yawDeg = 12;
    current.pitchDeg = -24;
    Position placed;
    CHECK(placeAtGaze(head, current, placed));
    CHECK_NEAR(placed.distCm, 70.0, 1e-9);
    CHECK_NEAR(placed.yawDeg, 12.0, 1e-9);
    CHECK_NEAR(placed.pitchDeg, -24.0, 1e-9);
    const Vec3 gaze{-std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch)};
    const double t = (-0.70 - 0.20) / gaze.z; // from the head to the plane z = -0.70
    CHECK_NEAR(placed.xCm, (0.05 + gaze.x * t) * 100, 0.06);
    CHECK_NEAR(placed.yCm, (0.10 + gaze.y * t) * 100, 0.06);
    // Pressing again without moving the head changes nothing: no drift, no zoom.
    Position again;
    CHECK(placeAtGaze(head, placed, again));
    CHECK(again == placed);
    // Looking sideways or backwards, or standing beyond the plane: nothing moves.
    Position side;
    side.yawDeg = 90;
    Pose sideways = head;
    sideways.q = poseFromPosition(side).q;
    Position untouched = current;
    CHECK(!placeAtGaze(sideways, current, untouched));
    CHECK(untouched == current);
    Pose beyond = head;
    beyond.p.z = -1.5;
    CHECK(!placeAtGaze(beyond, current, untouched));
}

static void testAnchor() {
    // The player's place: head position and heading, without the nod.
    Position look;
    look.yawDeg = 40;
    look.pitchDeg = 15;
    Pose head;
    head.q = poseFromPosition(look).q;
    head.p = {0.3, 1.2, -0.4};
    Pose anchor;
    CHECK(anchorFromHead(head, anchor));
    CHECK_NEAR(anchor.p.x, 0.3, 1e-12);
    CHECK_NEAR(anchor.p.y, 1.2, 1e-12);
    CHECK_NEAR(anchor.p.z, -0.4, 1e-12);
    const Vec3 forward = rotate(anchor.q, Vec3{0, 0, -1});
    const double yaw = 40 * 3.14159265358979323846 / 180;
    CHECK_NEAR(forward.x, -std::sin(yaw), 1e-9);
    CHECK_NEAR(forward.y, 0.0, 1e-9); // level
    CHECK_NEAR(forward.z, -std::cos(yaw), 1e-9);
    // A panel 70 cm ahead and 50 cm below, counted from there.
    Position pos;
    pos.xCm = 0;
    pos.yCm = -50;
    pos.distCm = 70;
    const Pose panel = compose(anchor, poseFromPosition(pos));
    CHECK_NEAR(panel.p.x, 0.3 - std::sin(yaw) * 0.7, 1e-9);
    CHECK_NEAR(panel.p.y, 1.2 - 0.5, 1e-9);
    CHECK_NEAR(panel.p.z, -0.4 - std::cos(yaw) * 0.7, 1e-9);
    // compose and relativeTo undo each other.
    const Pose back = relativeTo(panel, anchor);
    CHECK_NEAR(back.p.x, 0.0, 1e-9);
    CHECK_NEAR(back.p.y, -0.5, 1e-9);
    CHECK_NEAR(back.p.z, -0.7, 1e-9);
    const Pose self = relativeTo(head, head);
    CHECK_NEAR(self.q.w, 1.0, 1e-9);
    CHECK_NEAR(self.p.x, 0.0, 1e-12);
    // Looking straight up: no heading to take.
    Position up;
    up.pitchDeg = 89;
    Pose skyward;
    skyward.q = poseFromPosition(up).q;
    Pose unused;
    CHECK(!anchorFromHead(skyward, unused));

    // Kept in the settings file between sessions.
    Ini ini;
    Pose none;
    CHECK(!loadAnchor(ini, "AMS2AVX.exe", none));
    storeAnchor(ini, "AMS2AVX.exe", anchor);
    CHECK_EQ(ini.get("ancre:ams2avx.exe", "cap_deg"), std::string("40.0"));
    CHECK(!loadAnchor(ini, "other.exe", none)); // one place per game
    Pose kept;
    CHECK(loadAnchor(ini, "ams2avx.exe", kept));
    // A game's own position without the player's place comes from an older version: dropped once.
    {
        Ini old;
        old.parse("[position]\nx_cm=1\n[position:AMS2AVX.exe]\nx_cm=40\n[position:other.exe]\nx_cm=7\n");
        storeAnchor(old, "other.exe", anchor);
        CHECK(dropOutdatedPosition(old, "AMS2AVX.exe"));
        CHECK(!old.has("position:ams2avx.exe", "x_cm"));
        CHECK(!dropOutdatedPosition(old, "AMS2AVX.exe")); // nothing left to drop
        CHECK(!dropOutdatedPosition(old, "other.exe"));   // has its place: kept
        CHECK(old.has("position:other.exe", "x_cm"));
        CHECK(!dropOutdatedPosition(old, "never.exe"));
        CHECK(old.has("position", "x_cm"));
    }
    CHECK_NEAR(kept.p.x, 0.3, 1e-9);
    CHECK_NEAR(kept.p.y, 1.2, 1e-9);
    CHECK_NEAR(kept.p.z, -0.4, 1e-9);
    CHECK_NEAR(rotate(kept.q, Vec3{0, 0, -1}).x, -std::sin(yaw), 1e-9);

    // Next session, the head a little elsewhere and looking away: the kept place is used again,
    // so the panel is exactly where it was.
    Pose later;
    later.p = {0.45, 1.15, -0.30};
    Position away;
    away.yawDeg = -70;
    later.q = poseFromPosition(away).q;
    Pose chosen;
    bool reused = false;
    CHECK(chooseAnchor(later, true, kept, chosen, reused));
    CHECK(reused);
    CHECK_NEAR(chosen.p.x, 0.3, 1e-9);
    CHECK_NEAR(rotate(chosen.q, Vec3{0, 0, -1}).x, -std::sin(yaw), 1e-9);
    // The runtime's origin has moved (the head is far from the kept place): a new place from the head.
    later.p = {1.5, 1.2, 0.8};
    CHECK(chooseAnchor(later, true, kept, chosen, reused));
    CHECK(!reused);
    CHECK_NEAR(chosen.p.x, 1.5, 1e-9);
    CHECK_NEAR(rotate(chosen.q, Vec3{0, 0, -1}).x, std::sin(70 * 3.14159265358979323846 / 180), 1e-9);
    // Nothing kept yet: from the head.
    CHECK(chooseAnchor(later, false, kept, chosen, reused));
    CHECK(!reused);
}

// How the clock is shown (always, at a glance, when looked at) and the gaze itself.
static void testShowModes() {
    Config cfg;
    CHECK_EQ(showMode(cfg), static_cast<int>(kShowAlways));
    CHECK(!cfg.hiddenMode());
    // One press to the right at a time: always -> at a glance -> when looked at -> always.
    CHECK_EQ(adjustModeFromMenu(kItemShowMode, 0, cfg), static_cast<int>(kMenuNothing));
    CHECK_EQ(adjustModeFromMenu(kItemShowMode, 1, cfg), static_cast<int>(kMenuLook));
    CHECK(cfg.peek && !cfg.gaze && cfg.hiddenMode());
    CHECK_EQ(adjustModeFromMenu(kItemShowMode, 1, cfg), static_cast<int>(kMenuLook));
    CHECK(!cfg.peek && cfg.gaze && cfg.hiddenMode());
    CHECK_EQ(showMode(cfg), static_cast<int>(kShowGaze));
    CHECK_EQ(adjustModeFromMenu(kItemShowMode, 1, cfg), static_cast<int>(kMenuLook));
    CHECK(!cfg.peek && !cfg.gaze);
    CHECK_EQ(adjustModeFromMenu(kItemShowMode, -1, cfg), static_cast<int>(kMenuLook)); // left: the other way round
    CHECK_EQ(showMode(cfg), static_cast<int>(kShowGaze));
    // Both ticked in the settings program: the gaze wins (the key still gives a glance).
    cfg.peek = true;
    CHECK_EQ(showMode(cfg), static_cast<int>(kShowGaze));
    cfg.peek = false;
    // The zone: narrow, medium, wide; it stops at each end, and only counts in gaze mode.
    CHECK_EQ(cfg.gazeZone, 1);
    CHECK_NEAR(cfg.gazeDegrees(), 25.0, 1e-9);
    CHECK_EQ(adjustModeFromMenu(kItemGazeZone, 1, cfg), static_cast<int>(kMenuLook));
    CHECK_EQ(cfg.gazeZone, 2);
    CHECK_NEAR(cfg.gazeDegrees(), 35.0, 1e-9);
    CHECK_EQ(adjustModeFromMenu(kItemGazeZone, 1, cfg), static_cast<int>(kMenuNothing));
    CHECK_EQ(adjustModeFromMenu(kItemGazeZone, -5, cfg), static_cast<int>(kMenuLook));
    CHECK_EQ(cfg.gazeZone, 0);
    CHECK_NEAR(cfg.gazeDegrees(), 15.0, 1e-9);
    setShowMode(cfg, kShowAlways);
    CHECK_EQ(adjustModeFromMenu(kItemGazeZone, 1, cfg), static_cast<int>(kMenuNothing));
    CHECK_EQ(adjustModeFromMenu(kItemSize, 1, cfg), static_cast<int>(kMenuNothing)); // not its business
    // Kept in the settings file.
    setShowMode(cfg, kShowGaze);
    cfg.gazeZone = 2;
    Ini ini;
    cfg.store(ini);
    CHECK_EQ(ini.get("general", "regard"), std::string("1"));
    CHECK_EQ(ini.get("general", "regard_zone"), std::string("2"));
    CHECK_EQ(ini.get("general", "coup_oeil"), std::string("0"));
    Config back;
    back.load(ini);
    CHECK(back.gaze && !back.peek);
    CHECK_EQ(back.gazeZone, 2);
    ini.set("general", "regard_zone", "9"); // out of range: the widest
    back.load(ini);
    CHECK_EQ(back.gazeZone, 2);
    // In the menu: the choice and, in gaze mode, the zone.
    MenuState menu;
    menu.tab = 1;
    menu.row = 1;
    Position pos;
    MenuText text = menuText("fr", menu, pos, cfg, 10);
    CHECK_EQ(text.items.size(), static_cast<size_t>(5));
    CHECK_EQ(text.items[0].first, std::string("Affichage de l'heure"));
    CHECK_EQ(text.items[0].second, std::string("regard"));
    CHECK_EQ(text.items[1].second, std::string("large"));
    setShowMode(cfg, kShowGlance);
    text = menuText("fr", menu, pos, cfg, 10);
    CHECK_EQ(text.items[0].second, std::string("coup d'\xC5\x93il"));
    CHECK_EQ(text.items[1].second, std::string("\xE2\x80\x94"));
    setShowMode(cfg, kShowAlways);
    CHECK_EQ(menuText("en", menu, pos, cfg, 10).items[0].second, std::string("always"));
    CHECK_EQ(menuText("it", menu, pos, cfg, 10).items[0].second, std::string("sempre"));

    // The angle between the way the head points and the clock.
    Pose head; // at the origin, looking along -Z
    CHECK_NEAR(gazeAngleDeg(head, Vec3{0, 0, -1}), 0.0, 1e-6);
    CHECK_NEAR(gazeAngleDeg(head, Vec3{0, -1, -1}), 45.0, 1e-6);  // down and ahead
    CHECK_NEAR(gazeAngleDeg(head, Vec3{1, 0, 0}), 90.0, 1e-6);    // to the right
    CHECK_NEAR(gazeAngleDeg(head, Vec3{0, 0, 2}), 180.0, 1e-6);   // behind
    CHECK_NEAR(gazeAngleDeg(head, Vec3{0, 0, 0}), 180.0, 1e-6);   // the head is on it
    head.p = {1, 0, 0}; // the head moved to the right: the same point is now to the left
    CHECK_NEAR(gazeAngleDeg(head, Vec3{0, 0, -1}), 45.0, 1e-6);
    Position turned;
    turned.pitchDeg = 0;
    turned.yawDeg = 45; // the head turns 45 degrees to the left, and looks at that point
    head.q = poseFromPosition(turned).q;
    CHECK_NEAR(gazeAngleDeg(head, Vec3{0, 0, -1}), 0.0, 1e-6);

    // Looked at or not: appears inside the zone, goes away a moment after the head has clearly left it.
    GazeWatch watch;
    CHECK(!watch.update(40.0, 25.0, 1000));
    CHECK(!watch.update(25.5, 25.0, 1010)); // just outside
    CHECK(watch.update(24.0, 25.0, 1020));  // inside: shown at once
    CHECK(watch.update(30.0, 25.0, 1030));  // a little outside: still shown
    CHECK(watch.update(30.0, 25.0, 5000));  // ...for as long as it lasts
    CHECK(watch.update(40.0, 25.0, 5100));  // clearly outside: stays a moment
    CHECK(watch.update(40.0, 25.0, 5400));
    CHECK(!watch.update(40.0, 25.0, 5450)); // more than 0.4 s after the last time inside
    CHECK(!watch.update(30.0, 25.0, 5460)); // hidden: the zone is its plain size again
    CHECK(watch.update(10.0, 25.0, 5470));
    CHECK(watch.update(60.0, 25.0, 5480)); // a quick look away and back: no flicker
    CHECK(watch.update(10.0, 25.0, 5600));
    watch.reset();
    CHECK(!watch.update(30.0, 25.0, 5610));
}

static void testMenu() {
    // A key held down: one step at once, a pause, then a steady repeat that speeds up.
    KeyRepeat key;
    CHECK_EQ(key.poll(false, 0), 0);
    CHECK_EQ(key.poll(true, 1000), 1);
    CHECK_EQ(key.poll(true, 1200), 0);
    CHECK_EQ(key.poll(true, 1399), 0);
    CHECK_EQ(key.poll(true, 1400), 1);
    CHECK_EQ(key.poll(true, 1410), 0);
    CHECK_EQ(key.poll(true, 1480), 2);
    CHECK_EQ(key.poll(true, 2990), 37); // one by one during the first two seconds
    CHECK_EQ(key.poll(true, 3000), 4);  // then four at a time
    CHECK_EQ(key.poll(true, 3040), 4);
    CHECK_EQ(key.poll(false, 3050), 0);
    CHECK_EQ(key.poll(true, 3060), 1);  // a new press starts again
    CHECK(key.poll(true, 60000) <= 103); // a long freeze does not make the value run away
    CHECK_EQ(key.poll(true, 60010), 0);

    // The menu opens on its row of tabs. Ctrl+Left/Right go from one tab to the other...
    MenuState menu;
    CHECK_EQ(menuItem(menu), -1);
    CHECK_EQ(menuTabSize(0), 6);
    CHECK_EQ(menuTabSize(1), 5);
    CHECK_EQ(menuTabSize(2), 2);
    CHECK_EQ(menuTabSize(3), 6);
    CHECK_EQ(menuTabSize(4), 0);
    menuMoveTab(menu, 1);
    CHECK_EQ(menu.tab, 1);
    menuMoveTab(menu, 1);
    CHECK_EQ(menu.tab, 2);
    menuMoveTab(menu, 1);
    CHECK_EQ(menu.tab, 3);
    menuMoveTab(menu, 1); // round
    CHECK_EQ(menu.tab, 0);
    menuMoveTab(menu, -1);
    CHECK_EQ(menu.tab, 3);
    menuMoveTab(menu, -3);
    CHECK_EQ(menu.tab, 0);
    // ...Ctrl+Down goes down into the options of the tab, Ctrl+Up back up.
    menuMoveRow(menu, 1);
    CHECK_EQ(menu.row, 1);
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemCenter)); // the action "centre in front of me" comes first
    menuMoveTab(menu, 1); // on an option, left/right do not change the tab
    CHECK_EQ(menu.tab, 0);
    menuMoveRow(menu, 1);
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemX));
    menuMoveRow(menu, 4);
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemPitch)); // tilt, the last option of the first tab
    menuMoveRow(menu, 1); // down from the last option: back on the tabs
    CHECK_EQ(menu.row, 0);
    menuMoveRow(menu, -1); // up from the tabs: the last option
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemPitch));
    menuMoveRow(menu, -6);
    CHECK_EQ(menu.row, 0);
    menuMoveTab(menu, 1);
    menuMoveRow(menu, 1);
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemShowMode)); // the first option of the second tab
    menuMoveRow(menu, 2);
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemSize));
    menuMoveRow(menu, 2);
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemBackground)); // the last one of the second tab
    menuMoveRow(menu, 1);
    CHECK_EQ(menu.row, 0);
    menuMoveTab(menu, 1);
    menuMoveRow(menu, 1);
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemCenterButton)); // third tab: the controller button...
    menuMoveRow(menu, 1);
    CHECK_EQ(menuItem(menu), static_cast<int>(kItemMenuClose)); // ...and the seconds before the menu closes by itself
    menuMoveRow(menu, 1);
    CHECK_EQ(menu.row, 0);
    menuMoveRow(menu, 0);
    CHECK_EQ(menu.row, 0);

    // Ctrl+Right raises the value of the selected option, Ctrl+Left lowers it.
    Config cfg;
    Position pos;
    CHECK_EQ(adjustFromMenu(kItemX, 3, pos, cfg), static_cast<int>(kMenuPosition)); // left / right, half a centimetre per step
    CHECK_NEAR(pos.xCm, 1.5, 1e-9);
    CHECK_EQ(adjustFromMenu(kItemY, -2, pos, cfg), static_cast<int>(kMenuPosition)); // height
    CHECK_NEAR(pos.yCm, -51.0, 1e-9);
    CHECK_EQ(adjustFromMenu(kItemY, 0, pos, cfg), static_cast<int>(kMenuNothing));
    CHECK_EQ(adjustFromMenu(kItemDistance, 4, pos, cfg), static_cast<int>(kMenuPosition)); // distance
    CHECK_NEAR(pos.distCm, 72.0, 1e-9);
    CHECK_EQ(adjustFromMenu(kItemDistance, -1000, pos, cfg), static_cast<int>(kMenuPosition));
    CHECK_NEAR(pos.distCm, 20.0, 1e-9); // never against the face
    CHECK_EQ(adjustFromMenu(kItemDistance, -1, pos, cfg), static_cast<int>(kMenuNothing)); // already at the limit
    CHECK_EQ(adjustFromMenu(kItemYaw, 4, pos, cfg), static_cast<int>(kMenuPosition)); // rotation
    CHECK_NEAR(pos.yawDeg, 2.0, 1e-9);
    CHECK_EQ(adjustFromMenu(kItemPitch, -2, pos, cfg), static_cast<int>(kMenuPosition)); // tilt
    CHECK_NEAR(pos.pitchDeg, -25.0, 1e-9);
    adjustFromMenu(kItemPitch, -1000, pos, cfg);
    CHECK_NEAR(pos.pitchDeg, -90.0, 1e-9);
    CHECK_NEAR(pos.xCm, 1.5, 1e-9); // the other values are left alone
    CHECK_EQ(adjustFromMenu(kItemSize, 5, pos, cfg), static_cast<int>(kMenuLook)); // size
    CHECK_EQ(cfg.sizePercent, 45);
    CHECK_EQ(adjustFromMenu(kItemBrightness, -30, pos, cfg), static_cast<int>(kMenuLook)); // brightness
    CHECK_EQ(cfg.brightness, 70);
    CHECK_EQ(adjustFromMenu(kItemBrightness, -1000, pos, cfg), static_cast<int>(kMenuLook));
    CHECK_EQ(cfg.brightness, 10);
    CHECK_EQ(adjustFromMenu(kItemBackground, 10, pos, cfg), static_cast<int>(kMenuLook)); // background
    CHECK_EQ(cfg.bgOpacity, 70);
    adjustFromMenu(kItemBackground, 1000, pos, cfg);
    CHECK_EQ(cfg.bgOpacity, 100);
    CHECK_EQ(adjustFromMenu(kItemMenuClose, 5, pos, cfg), static_cast<int>(kMenuLook)); // seconds before the menu closes
    CHECK_EQ(cfg.menuCloseSeconds, 20);
    adjustFromMenu(kItemMenuClose, 1000, pos, cfg);
    CHECK_EQ(cfg.menuCloseSeconds, 99);
    adjustFromMenu(kItemMenuClose, -1000, pos, cfg);
    CHECK_EQ(cfg.menuCloseSeconds, 3);
    CHECK_EQ(adjustFromMenu(-1, 5, pos, cfg), static_cast<int>(kMenuNothing));
    CHECK_EQ(adjustFromMenu(kItemCenter, 5, pos, cfg), static_cast<int>(kMenuNothing)); // an action, done where the head is known
    CHECK_EQ(adjustFromMenu(kItemCenterButton, 1, pos, cfg), static_cast<int>(kMenuNothing)); // chosen by pressing the button

    // "Centre in front of me": straight ahead of where the player faces now, squarely facing them.
    {
        Position current;
        current.xCm = 23;
        current.yCm = -31;
        current.distCm = 64;
        current.yawDeg = 12;
        current.pitchDeg = -17;
        Position look;
        look.yawDeg = 35; // the head, turned 35 degrees to the left and nodding
        look.pitchDeg = -20;
        Pose head;
        head.q = poseFromPosition(look).q;
        head.p = {0.2, 1.1, -0.3};
        Pose place;
        Position centred;
        CHECK(centerOnHead(head, current, place, centred));
        CHECK_NEAR(centred.xCm, 0.0, 1e-9);
        CHECK_NEAR(centred.yawDeg, 0.0, 1e-9);
        CHECK_NEAR(centred.yCm, -31.0, 1e-9); // height, distance and tilt stay
        CHECK_NEAR(centred.distCm, 64.0, 1e-9);
        CHECK_NEAR(centred.pitchDeg, -17.0, 1e-9);
        CHECK_NEAR(place.p.x, 0.2, 1e-9);
        // At eye level the panel would be exactly where the player looks, level with the horizon.
        centred.yCm = 0;
        const Pose panel = compose(place, poseFromPosition(centred));
        const double yaw = 35 * 3.14159265358979323846 / 180.0;
        CHECK_NEAR(panel.p.x, 0.2 - 0.64 * std::sin(yaw), 1e-9);
        CHECK_NEAR(panel.p.y, 1.1, 1e-9);
        CHECK_NEAR(panel.p.z, -0.3 - 0.64 * std::cos(yaw), 1e-9);
        look.pitchDeg = 89; // looking straight up: no heading to take
        head.q = poseFromPosition(look).q;
        CHECK(!centerOnHead(head, current, place, centred));
    }
    CHECK_EQ(adjustFromMenu(kMenuItems, 5, pos, cfg), static_cast<int>(kMenuNothing));

    // What the menu shows.
    Config shown;
    Position at;
    at.xCm = -12.5;
    MenuState where;
    MenuText text = menuText("fr", where, at, shown, 12);
    CHECK_EQ(text.tabs.size(), static_cast<size_t>(kMenuTabs));
    CHECK_EQ(text.tabs[0], std::string("Position"));
    CHECK_EQ(text.tabs[1], std::string("Affichage"));
    CHECK_EQ(text.tabs[2], std::string("Commandes"));
    CHECK_EQ(text.items.size(), static_cast<size_t>(6));
    CHECK_EQ(text.items[0].first, std::string("Centrer devant moi"));
    CHECK_EQ(text.items[1].first, std::string("Gauche / droite"));
    CHECK_EQ(text.items[1].second, std::string("-12.5 cm"));
    CHECK_EQ(text.items[2].second, std::string("-50.0 cm"));
    CHECK_EQ(text.items[3].second, std::string("70.0 cm"));
    CHECK_EQ(text.items[4].second, std::string("0.0\xC2\xB0"));
    CHECK_EQ(text.items[5].first, std::string("Inclinaison"));
    CHECK_EQ(text.items[5].second, std::string("-24.0\xC2\xB0"));
    // On the tabs, the help says how to change tab and go down; on an option, how to choose and change.
    CHECK(text.help.find(" : onglet") != std::string::npos);
    CHECK(text.help.find(" : options") != std::string::npos);
    CHECK(text.help.find("Ctrl + Subtract : fermer") != std::string::npos);
    where.row = 1; // on the action
    CHECK(menuText("fr", where, at, shown, 12).help.find(" : centrer") != std::string::npos);
    where.row = 2;
    text = menuText("fr", where, at, shown, 12);
    CHECK(text.help.find(" : choisir") != std::string::npos);
    CHECK(text.help.find(" : modifier") != std::string::npos);
    CHECK(text.help.find("Ctrl + Subtract : fermer") != std::string::npos);
    where.tab = 1;
    text = menuText("fr", where, at, shown, 12);
    CHECK_EQ(text.items.size(), static_cast<size_t>(5)); // how the clock is shown, the zone of the gaze, then the look
    CHECK_EQ(text.items[0].second, std::string("toujours"));
    CHECK_EQ(text.countdown, std::string("Fermeture dans 12 s"));
    CHECK_EQ(menuText("fr", where, at, shown, -2).countdown, std::string("Fermeture dans 0 s"));
    CHECK_EQ(menuText("en", where, at, shown, 7).countdown, std::string("Closes in 7 s"));
    CHECK_EQ(text.items[2].second, std::string("40 %"));
    CHECK_EQ(text.items[3].first, std::string("Luminosit\xC3\xA9"));
    CHECK_EQ(text.items[3].second, std::string("100 %"));
    CHECK_EQ(text.items[4].second, std::string("60 %"));
    CHECK_EQ(menuText("en", where, at, shown, 12).items[2].first, std::string("Size"));
    CHECK_EQ(menuText("it", MenuState(), at, shown, 12).items[2].first, std::string("Altezza"));
    CHECK_EQ(menuText("de", where, at, shown, 12).tabs[1], std::string("Display")); // unknown language: English
    // Third tab: the controller button that recentres, and the time before the menu closes.
    {
        MenuState third;
        third.tab = 2;
        third.row = 1;
        MenuText t = menuText("fr", third, at, shown, 12);
        CHECK_EQ(t.items.size(), static_cast<size_t>(2));
        CHECK_EQ(t.items[0].first, std::string("Bouton de centrage"));
        CHECK_EQ(t.items[0].second, std::string("aucun"));
        CHECK_EQ(t.items[1].first, std::string("Fermeture du menu"));
        CHECK_EQ(t.items[1].second, std::string("15 s"));
        CHECK(t.help.find(" : choisir un bouton") != std::string::npos);
        CHECK(t.help.find(" : aucun") != std::string::npos);
        CHECK(t.help.find("Ctrl + Subtract : fermer") != std::string::npos);
        third.learning = true; // Ctrl+Right was pressed: the menu waits for a button
        CHECK_EQ(menuText("fr", third, at, shown, 12).items[0].second, std::string("appuie sur le bouton\xE2\x80\xA6"));
        CHECK_EQ(menuText("en", third, at, shown, 12).items[0].second, std::string("press the button\xE2\x80\xA6"));
        third.learning = false;
        Config bound;
        bound.centerButton.device = "{0123}";
        bound.centerButton.button = 7; // Windows counts from 1
        bound.centerButton.name = "FANATEC Wheel";
        CHECK_EQ(menuText("fr", third, at, bound, 12).items[0].second, std::string("bouton 8 \xE2\x80\x93 FANATEC Wheel"));
        CHECK_EQ(menuText("it", third, at, bound, 12).items[0].second, std::string("pulsante 8 \xE2\x80\x93 FANATEC Wheel"));
        bound.centerButton.name = "MOZA AB9 FFB Base Joystick"; // a long name is cut short
        CHECK_EQ(menuText("en", third, at, bound, 12).items[0].second, std::string("button 8 \xE2\x80\x93 MOZA AB9 FFB Bas\xE2\x80\xA6"));
        bound.centerButton.name = "";
        CHECK_EQ(menuText("fr", third, at, bound, 12).items[0].second, std::string("bouton 8"));
        // A keyboard key chosen in the settings program is shown on the same line.
        Config byKey;
        byKey.keyCenter = Hotkey{true, false, false, 0x79};
        CHECK_EQ(menuText("fr", third, at, byKey, 12).items[0].second, std::string("Ctrl + F10"));
        third.row = 2;
        CHECK(menuText("fr", third, at, shown, 12).help.find(" : modifier") != std::string::npos);
    }
    // The controller button in the settings file: device, number (from 0), name.
    {
        PadButton b;
        CHECK(parsePadButton("{6F1D2B60-D5A0-11CF-BFC7-444553540000}|7|FANATEC Wheel", b));
        CHECK(b.valid());
        CHECK_EQ(b.device, std::string("{6F1D2B60-D5A0-11CF-BFC7-444553540000}"));
        CHECK_EQ(b.button, 7);
        CHECK_EQ(b.name, std::string("FANATEC Wheel"));
        CHECK_EQ(formatPadButton(b), std::string("{6F1D2B60-D5A0-11CF-BFC7-444553540000}|7|FANATEC Wheel"));
        CHECK(parsePadButton(" {A} | 12 ", b)); // the name is optional
        CHECK_EQ(b.button, 12);
        CHECK_EQ(b.name, std::string(""));
        CHECK(parsePadButton("", b)); // nothing: no button
        CHECK(!b.valid());
        CHECK_EQ(formatPadButton(b), std::string(""));
        PadButton kept;
        kept.device = "{A}";
        kept.button = 3;
        CHECK(!parsePadButton("{A}|x|name", kept));
        CHECK(!parsePadButton("{A}", kept));
        CHECK(!parsePadButton("|3|name", kept));
        CHECK(!parsePadButton("{A}|999|name", kept));
        CHECK_EQ(kept.button, 3); // a wrong text changes nothing
        kept.name = "A|B\nC";  // a name cannot break the format
        CHECK_EQ(formatPadButton(kept), std::string("{A}|3|A B C"));
        Ini file;
        file.parse("[general]\nbouton_centrer={A}|3|Volant\n");
        Config c;
        c.load(file);
        CHECK(c.centerButton.valid());
        CHECK_EQ(c.centerButton.button, 3);
        Ini back;
        c.store(back);
        CHECK_EQ(back.get("general", "bouton_centrer"), std::string("{A}|3|Volant"));
        file.parse("[general]\nbouton_centrer=n'importe quoi\n");
        c.load(file);
        CHECK(!c.centerButton.valid());
        CHECK(!Config().centerButton.valid()); // no button until the player chooses one
        // The keyboard key that does the same: none until chosen in the settings program.
        CHECK_EQ(Config().keyCenter.vk, 0);
        file.parse("[general]\ntouche_centrer=Ctrl+F10\n");
        c.load(file);
        CHECK(c.keyCenter == (Hotkey{true, false, false, 0x79}));
        Ini keys;
        c.store(keys);
        CHECK_EQ(keys.get("general", "touche_centrer"), std::string("Ctrl+F10"));
    }
    // Fourth tab: the alarms, set and created without leaving the game.
    {
        MenuState fourth;
        fourth.tab = 3;
        fourth.row = 1;
        CHECK_EQ(menuItem(fourth), static_cast<int>(kItemAlarmIndex));
        Config c;
        const int64_t now = toSeconds(WallTime{2026, 12, 5, 21, 47, 30});
        MenuText t = menuText("fr", fourth, Position(), c, 12, now);
        CHECK_EQ(t.tabs.size(), static_cast<size_t>(4));
        CHECK_EQ(t.tabs[3], std::string("Alarme"));
        CHECK_EQ(t.items.size(), static_cast<size_t>(6));
        CHECK_EQ(t.items[0].first, std::string("Alarme"));
        CHECK_EQ(t.items[0].second, std::string("1 / 3"));
        CHECK_EQ(t.items[1].second, std::string("non"));
        CHECK_EQ(t.items[2].second, std::string("22 h"));
        CHECK_EQ(t.items[3].second, std::string("30"));
        CHECK_EQ(t.items[4].second, std::string("non"));
        CHECK_EQ(t.items[5].first, std::string("Sonner dans"));
        CHECK_EQ(t.items[5].second, std::string("\xE2\x80\x94")); // off: a dash
        CHECK_EQ(menuText("en", fourth, Position(), c, 12, now).items[5].first, std::string("Ring in"));
        CHECK_EQ(menuText("it", fourth, Position(), c, 12, now).tabs[3], std::string("Sveglia"));
        // Which alarm: one press, one alarm; it goes round. Nothing of the alarms changes.
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmIndex, 5, 1, fourth, c, now), static_cast<int>(kMenuNothing));
        CHECK_EQ(fourth.alarm, 1);
        adjustAlarmFromMenu(kItemAlarmIndex, 1, 2, fourth, c, now);
        CHECK_EQ(fourth.alarm, 0);
        adjustAlarmFromMenu(kItemAlarmIndex, -1, -1, fourth, c, now);
        CHECK_EQ(fourth.alarm, 2);
        CHECK_EQ(menuText("fr", fourth, Position(), c, 12, now).items[0].second, std::string("3 / 3"));
        // On / off and "every day": one press changes, a key held down does not flicker.
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmEnabled, 9, 1, fourth, c, now), static_cast<int>(kMenuAlarm));
        CHECK(c.alarms[2].enabled && !c.alarms[0].enabled && !c.alarms[1].enabled);
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmEnabled, 9, 0, fourth, c, now), static_cast<int>(kMenuNothing));
        CHECK(c.alarms[2].enabled);
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmDaily, -1, -1, fourth, c, now), static_cast<int>(kMenuAlarm));
        CHECK(c.alarms[2].repeat);
        // Hour and minutes go round.
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmHour, 3, 1, fourth, c, now), static_cast<int>(kMenuAlarm));
        CHECK_EQ(c.alarms[2].hour, 1); // 22 + 3
        adjustAlarmFromMenu(kItemAlarmHour, -2, -1, fourth, c, now);
        CHECK_EQ(c.alarms[2].hour, 23);
        adjustAlarmFromMenu(kItemAlarmMinute, 35, 1, fourth, c, now);
        CHECK_EQ(c.alarms[2].minute, 5); // 30 + 35
        adjustAlarmFromMenu(kItemAlarmMinute, -6, -1, fourth, c, now);
        CHECK_EQ(c.alarms[2].minute, 59);
        CHECK_EQ(c.alarms[2].hour, 23); // the minutes do not carry into the hour
        CHECK_EQ(alarmMinutesLeft(c.alarms[2], now), 132); // 21:47:30 -> 23:59
        CHECK_EQ(menuText("fr", fourth, Position(), c, 12, now).items[5].second, std::string("132 min"));
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmHour, 0, 0, fourth, c, now), static_cast<int>(kMenuNothing));
        CHECK_EQ(adjustAlarmFromMenu(kItemX, 3, 1, fourth, c, now), static_cast<int>(kMenuNothing)); // not an option of this tab

        // "Ring in": from nothing, 5 minutes per step counted from the next full minute, once.
        fourth.alarm = 0;
        c.alarms[0].repeat = true;
        CHECK_EQ(alarmMinutesLeft(c.alarms[0], now), 0);
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmIn, 1, 1, fourth, c, now), static_cast<int>(kMenuAlarm));
        CHECK(c.alarms[0].enabled && !c.alarms[0].repeat);
        CHECK(c.alarms[0].hour == 21 && c.alarms[0].minute == 53); // 21:48 + 5: never early
        CHECK_EQ(alarmMinutesLeft(c.alarms[0], now), 6);
        adjustAlarmFromMenu(kItemAlarmIn, 2, 1, fourth, c, now); // a key held: two more steps
        CHECK(c.alarms[0].hour == 22 && c.alarms[0].minute == 3);
        adjustAlarmFromMenu(kItemAlarmIn, -1, -1, fourth, c, now);
        CHECK(c.alarms[0].hour == 21 && c.alarms[0].minute == 58);
        CHECK_EQ(menuText("fr", fourth, Position(), c, 12, now).items[5].second, std::string("11 min"));
        CHECK_EQ(menuText("fr", fourth, Position(), c, 12, now).items[1].second, std::string("oui"));
        // Down to nothing: the alarm goes off.
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmIn, -3, -1, fourth, c, now), static_cast<int>(kMenuAlarm));
        CHECK(!c.alarms[0].enabled);
        CHECK_EQ(adjustAlarmFromMenu(kItemAlarmIn, -1, -1, fourth, c, now), static_cast<int>(kMenuNothing)); // already off
        // Past midnight, and never more than twelve hours ahead.
        adjustAlarmFromMenu(kItemAlarmIn, 30, 1, fourth, c, now); // 150 minutes
        CHECK(c.alarms[0].enabled && c.alarms[0].hour == 0 && c.alarms[0].minute == 18);
        adjustAlarmFromMenu(kItemAlarmIn, 500, 1, fourth, c, now);
        CHECK_EQ(alarmMinutesLeft(c.alarms[0], now), 720);
    }
    // The key shown is the one chosen in the settings program.
    Ini ini;
    ini.parse("[general]\ntouche_reglage=Ctrl+Alt+M\n");
    Config other;
    other.load(ini);
    CHECK(other.keyMenu == (Hotkey{true, true, false, 'M'}));
    CHECK(menuText("fr", where, at, other, 12).help.find("Ctrl + Alt + M : fermer") != std::string::npos);
    CHECK(Config().keyMenu == (Hotkey{true, false, false, 0x6D}));  // Ctrl + numeric keypad minus
    CHECK(Config().keyPlace == (Hotkey{true, false, false, 0x6B})); // Ctrl + numeric keypad plus
    Ini saved;
    Config().store(saved);
    CHECK_EQ(saved.get("general", "touche_reglage"), std::string("Ctrl+Subtract"));
    CHECK_EQ(saved.get("general", "touche_placer"), std::string("Ctrl+Add"));
    CHECK_EQ(saved.get("general", "menu_fermeture_s"), std::string("15"));
    // The time before the menu closes by itself: 3 to 99 seconds.
    Ini closing;
    closing.parse("[general]\nmenu_fermeture_s=250\n");
    other.load(closing);
    CHECK_EQ(other.menuCloseSeconds, 99);
    closing.parse("[general]\nmenu_fermeture_s=0\n");
    other.load(closing);
    CHECK_EQ(other.menuCloseSeconds, 3);
    CHECK_EQ(Config().menuCloseSeconds, 15);
}

static void testSrgb() {
    CHECK_EQ(dimColor(0xFFFFFF, 100), 0xFFFFFFu);
    CHECK_EQ(dimColor(0xFFB000, 50), 0x7F5800u);
    CHECK_EQ(dimColor(0x123456, 0), 0x000000u);
    CHECK_EQ(dimColor(0x80FF40, 250), 0x80FF40u); // clamped

    CHECK_NEAR(srgbToLinear(0.0), 0.0, 1e-12);
    CHECK_NEAR(srgbToLinear(1.0), 1.0, 1e-12);
    CHECK_NEAR(linearToSrgb(srgbToLinear(0.5)), 0.5, 1e-9);
    CHECK_NEAR(linearToSrgb(0.5), 0.7354, 1e-3);
}

int main() {
    testIni();
    testHotkeys();
    testConfig();
    testTime();
    testAlarm();
    testTexts();
    testPose();
    testAnchor();
    testMenu();
    testShowModes();
    testSrgb();
    if (g_failed) {
        std::printf("%d check(s) failed\n", g_failed);
        return 1;
    }
    std::printf("core tests: all passed\n");
    return 0;
}
