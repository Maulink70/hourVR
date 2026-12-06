using System;
using System.Collections.Generic;
using System.Drawing;
using System.Globalization;
using System.Text;

namespace HourVR
{
    /// <summary>Names and defaults of the settings file. Must match layer/core.cpp.</summary>
    internal static class Settings
    {
        public const string General = "general";
        public const string Alarm = "alarme";
        public const string Program = "programme"; // read by this program only
        public const string DefaultPosition = "position";
        public const string GamePositionPrefix = "position:";
        public const string GamePlacePrefix = "ancre:"; // where the player sits in a game: written by the overlay
        public const int AlarmCount = 3;

        /// <summary>The section of an alarm: "alarme" for the first, then "alarme:2", "alarme:3".</summary>
        public static string AlarmSection(int index)
        {
            return index <= 0 ? Alarm : Alarm + ":" + (index + 1).ToString(CultureInfo.InvariantCulture);
        }

        /// <summary>The games played at least once with the overlay (lower-case exe names), in alphabetical order.</summary>
        public static List<string> KnownGames(IniFile ini)
        {
            var games = new List<string>();
            foreach (string section in ini.SectionNames())
            {
                if (!section.StartsWith(GamePlacePrefix, StringComparison.Ordinal) || section.Length == GamePlacePrefix.Length) continue;
                string game = section.Substring(GamePlacePrefix.Length);
                if (!games.Contains(game)) games.Add(game);
            }
            games.Sort(StringComparer.OrdinalIgnoreCase);
            return games;
        }

        /// <summary>The games of a list written "a.exe, b.exe" (lower case, no empty name).</summary>
        public static List<string> SplitGames(string text)
        {
            var games = new List<string>();
            foreach (string part in (text ?? "").Split(','))
            {
                string game = part.Trim().ToLowerInvariant();
                if (game.Length > 0 && !games.Contains(game)) games.Add(game);
            }
            return games;
        }

        public const string DefaultToggleKey = "Ctrl+PageDown";
        public const string DefaultPlaceKey = "Ctrl+Add";
        public const string DefaultMenuKey = "Ctrl+Subtract";
        public const string DefaultFont = "Bahnschrift";

        public static void WriteDefaults(string path)
        {
            var ini = new IniFile();
            ini.Set(General, "afficher_heure", "1");
            ini.Set(General, "touche_afficher", DefaultToggleKey);
            ini.Set(General, "touche_placer", DefaultPlaceKey);
            ini.Set(General, "touche_reglage", DefaultMenuKey);
            ini.Set(General, "menu_fermeture_s", "15");
            ini.Set(General, "coup_oeil", "0");
            ini.Set(General, "coup_oeil_s", "5");
            ini.Set(General, "regard", "0");
            ini.Set(General, "regard_zone", "1");
            ini.Set(General, "utc", "0");
            ini.Set(General, "utc_jeux", "");
            ini.Set(General, "fps", "0");
            ini.Set(General, "format_24h", "1");
            ini.Set(General, "afficher_date", "1");
            ini.Set(General, "couleur", "#FFFFFF");
            ini.Set(General, "taille", "40");
            ini.Set(General, "luminosite", "100");
            ini.Set(General, "fond_opacite", "60");
            ini.Set(General, "police", DefaultFont);
            ini.Set(General, "langue", "");
            ini.Set(Alarm, "active", "0");
            ini.Set(Alarm, "heure", "22:30");
            ini.Set(Alarm, "repeter", "0");
            ini.Set(Alarm, "son", "1");
            ini.Set(Alarm, "duree_s", "60");
            ini.Set(Alarm, "report_min", "10");
            ini.Set(Alarm, "message", "");
            WritePosition(ini, DefaultPosition, new PanelPosition());
            ini.Save(path);
        }

        public static PanelPosition ReadPosition(IniFile ini, string section)
        {
            // A game's section falls back, value by value, to the position used for all games.
            var def = new PanelPosition();
            if (section != DefaultPosition) def = ReadPosition(ini, DefaultPosition);
            return new PanelPosition
            {
                X = ini.GetDouble(section, "x_cm", def.X, -500, 500),
                Y = ini.GetDouble(section, "y_cm", def.Y, -500, 500),
                Distance = ini.GetDouble(section, "distance_cm", def.Distance, -500, 500),
                Yaw = ini.GetDouble(section, "rotation_deg", def.Yaw, -180, 180),
                Pitch = ini.GetDouble(section, "inclinaison_deg", def.Pitch, -90, 90),
            };
        }

        public static void WritePosition(IniFile ini, string section, PanelPosition p)
        {
            ini.Set(section, "x_cm", IniFile.FormatDouble(p.X));
            ini.Set(section, "y_cm", IniFile.FormatDouble(p.Y));
            ini.Set(section, "distance_cm", IniFile.FormatDouble(p.Distance));
            ini.Set(section, "rotation_deg", IniFile.FormatDouble(p.Yaw));
            ini.Set(section, "inclinaison_deg", IniFile.FormatDouble(p.Pitch));
        }

        public static Color ReadColor(IniFile ini)
        {
            string text = ini.Get(General, "couleur", "#FFFFFF").Trim().TrimStart('#');
            int rgb;
            if (text.Length != 6 || !int.TryParse(text, NumberStyles.HexNumber, CultureInfo.InvariantCulture, out rgb)) rgb = 0xFFFFFF;
            return Color.FromArgb(255, (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
        }

        public static string FormatColor(Color c)
        {
            return string.Format(CultureInfo.InvariantCulture, "#{0:X2}{1:X2}{2:X2}", c.R, c.G, c.B);
        }

        /// <summary>"HH:MM" to hour and minute; false when the text is not a valid time.</summary>
        public static bool ParseTime(string text, out int hour, out int minute)
        {
            hour = 22;
            minute = 30;
            string[] parts = (text ?? "").Trim().Split(':');
            int h, m;
            if (parts.Length != 2 || !int.TryParse(parts[0], out h) || !int.TryParse(parts[1], out m)) return false;
            if (h < 0 || h > 23 || m < 0 || m > 59) return false;
            hour = h;
            minute = m;
            return true;
        }
    }

    internal sealed class PanelPosition
    {
        public double X = 0.0;
        public double Y = -50.0;
        public double Distance = 70.0;
        public double Yaw = 0.0;
        public double Pitch = -24.0;
    }

    /// <summary>Text form of a key combination, identical to formatHotkey() in layer/core.cpp.</summary>
    internal static class HotkeyText
    {
        private static readonly KeyValuePair<int, string>[] Names =
        {
            new KeyValuePair<int, string>(0x08, "Back"), new KeyValuePair<int, string>(0x09, "Tab"),
            new KeyValuePair<int, string>(0x0D, "Enter"), new KeyValuePair<int, string>(0x13, "Pause"),
            new KeyValuePair<int, string>(0x1B, "Escape"), new KeyValuePair<int, string>(0x20, "Space"),
            new KeyValuePair<int, string>(0x21, "PageUp"), new KeyValuePair<int, string>(0x22, "PageDown"),
            new KeyValuePair<int, string>(0x23, "End"), new KeyValuePair<int, string>(0x24, "Home"),
            new KeyValuePair<int, string>(0x25, "Left"), new KeyValuePair<int, string>(0x26, "Up"),
            new KeyValuePair<int, string>(0x27, "Right"), new KeyValuePair<int, string>(0x28, "Down"),
            new KeyValuePair<int, string>(0x2C, "PrintScreen"), new KeyValuePair<int, string>(0x2D, "Insert"),
            new KeyValuePair<int, string>(0x2E, "Delete"), new KeyValuePair<int, string>(0x6A, "Multiply"),
            new KeyValuePair<int, string>(0x6B, "Add"), new KeyValuePair<int, string>(0x6D, "Subtract"),
            new KeyValuePair<int, string>(0x6E, "Decimal"), new KeyValuePair<int, string>(0x6F, "Divide"),
            new KeyValuePair<int, string>(0x91, "Scroll"),
        };

        public static bool IsModifier(int vk)
        {
            // Shift, Ctrl, Alt (generic and left/right), Windows keys
            return vk == 0x10 || vk == 0x11 || vk == 0x12 || (vk >= 0xA0 && vk <= 0xA5) || vk == 0x5B || vk == 0x5C;
        }

        public static string Format(bool ctrl, bool alt, bool shift, int vk)
        {
            if (vk <= 0 || vk > 255 || IsModifier(vk)) return "";
            var sb = new StringBuilder();
            if (ctrl) sb.Append("Ctrl+");
            if (alt) sb.Append("Alt+");
            if (shift) sb.Append("Shift+");
            if (vk >= 'A' && vk <= 'Z') sb.Append((char)vk);
            else if (vk >= '0' && vk <= '9') sb.Append('D').Append((char)vk);
            else if (vk >= 0x70 && vk <= 0x87) sb.Append('F').Append(vk - 0x70 + 1);
            else if (vk >= 0x60 && vk <= 0x69) sb.Append("NumPad").Append(vk - 0x60);
            else
            {
                string name = null;
                foreach (var pair in Names) if (pair.Key == vk) { name = pair.Value; break; }
                sb.Append(name ?? "VK" + vk.ToString(CultureInfo.InvariantCulture));
            }
            return sb.ToString();
        }
    }
}
