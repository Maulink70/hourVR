using System;
using System.Collections.Generic;
using System.Drawing;
using System.Windows.Forms;

namespace HourVR
{
    /// <summary>One line of the backup lists: a game's own position, the position for all games, or the general settings.</summary>
    internal sealed class BackupItem
    {
        public string Label;
        public string[] Sections;
        public override string ToString() { return Label; }
    }

    /// <summary>
    /// Saves chosen profiles to a file and brings them back, for a new installation of Windows for
    /// instance. The file has the format of the settings file, with only the chosen parts in it.
    /// </summary>
    internal static class Backup
    {
        public const string Marker = "sauvegarde";  // section that says what the file is
        private const string PlacePrefix = "ancre:"; // where the player sits in a game: goes with that game's position

        private static bool HasSection(IniFile file, string name)
        {
            return file.SectionNames().Contains(name.ToLowerInvariant());
        }

        /// <summary>What a settings file or a backup file holds, in the order shown to the player.</summary>
        public static List<BackupItem> Items(IniFile file)
        {
            var items = new List<BackupItem>();
            foreach (string section in file.SectionNames())
            {
                if (!section.StartsWith(Settings.GamePositionPrefix, StringComparison.Ordinal) || section.Length == Settings.GamePositionPrefix.Length) continue;
                string game = section.Substring(Settings.GamePositionPrefix.Length);
                items.Add(new BackupItem { Label = game, Sections = new[] { section, PlacePrefix + game } });
            }
            items.Sort(delegate (BackupItem a, BackupItem b) { return string.Compare(a.Label, b.Label, StringComparison.OrdinalIgnoreCase); });
            if (HasSection(file, Settings.DefaultPosition))
                items.Insert(0, new BackupItem { Label = "Tous les jeux (position de base)", Sections = new[] { Settings.DefaultPosition } });
            if (HasSection(file, Settings.General) || HasSection(file, Settings.Alarm))
            {
                var sections = new List<string> { Settings.General };
                for (int i = 0; i < Settings.AlarmCount; i++) sections.Add(Settings.AlarmSection(i));
                items.Add(new BackupItem { Label = "Réglages généraux (affichage, alarmes, touches)", Sections = sections.ToArray() });
            }
            return items;
        }

        /// <summary>A backup file holding the chosen items of "source".</summary>
        public static IniFile Extract(IniFile source, IEnumerable<BackupItem> chosen)
        {
            var backup = new IniFile();
            backup.Set(Marker, "programme", "hourVR");
            backup.Set(Marker, "version", BuildInfo.Name);
            foreach (BackupItem item in chosen)
                foreach (string section in item.Sections)
                    if (HasSection(source, section)) backup.CopySectionFrom(source, section);
            return backup;
        }

        public static bool IsBackup(IniFile file)
        {
            return file.Get(Marker, "programme", "") == "hourVR";
        }

        /// <summary>Puts the chosen items of a backup file into "target"; each one replaces what was there.</summary>
        public static void Restore(IniFile target, IniFile backup, IEnumerable<BackupItem> chosen)
        {
            foreach (BackupItem item in chosen)
                foreach (string section in item.Sections)
                    if (HasSection(backup, section)) target.CopySectionFrom(backup, section);
        }

        /// <summary>Checks the whole round trip on made-up settings. Returns null, or what went wrong.</summary>
        public static string SelfTest()
        {
            var settings = new IniFile();
            settings.Parse("[general]\ntaille=55\n[alarme]\nheure=07:30\n[programme]\nmaj_auto=1\n[position]\nx_cm=1.0\n"
                         + "[position:jeu-a.exe]\nx_cm=12.5\ny_cm=-30.0\n[ancre:jeu-a.exe]\ncap_deg=25.0\n[position:jeu-b.exe]\nx_cm=-4.0\n");
            List<BackupItem> items = Items(settings);
            if (items.Count != 4) return "attendu 4 lignes, trouvé " + items.Count;
            if (items[0].Sections[0] != "position" || items[1].Label != "jeu-a.exe" || items[2].Label != "jeu-b.exe" || items[3].Sections[0] != "general")
                return "ordre des lignes";
            // Only the first game is saved, then read back from the text of the file.
            var copy = new IniFile();
            copy.Parse(Extract(settings, new[] { items[1] }).Serialize());
            if (!IsBackup(copy)) return "fichier non reconnu";
            List<BackupItem> saved = Items(copy);
            if (saved.Count != 1 || saved[0].Label != "jeu-a.exe") return "contenu de la sauvegarde";
            // Brought back over other settings: that game is replaced, the rest is left alone.
            var other = new IniFile();
            other.Parse("[general]\ntaille=40\n[position:jeu-a.exe]\nx_cm=0.0\ndistance_cm=99.0\n[position:jeu-c.exe]\nx_cm=7.0\n");
            Restore(other, copy, saved);
            if (other.Get("position:jeu-a.exe", "x_cm", "") != "12.5" || other.Get("position:jeu-a.exe", "y_cm", "") != "-30.0") return "position non reprise";
            if (other.Has("position:jeu-a.exe", "distance_cm")) return "ancienne valeur gardée";
            if (other.Get("ancre:jeu-a.exe", "cap_deg", "") != "25.0") return "place du joueur non reprise";
            if (other.Get("general", "taille", "") != "40" || other.Get("position:jeu-c.exe", "x_cm", "") != "7.0") return "autres réglages touchés";
            if (HasSection(other, Marker) || HasSection(other, "position:jeu-b.exe")) return "sections en trop";
            return null;
        }
    }

    /// <summary>The list of profiles with a tick box each, all ticked at first.</summary>
    internal sealed class BackupDialog : Form
    {
        private readonly CheckedListBox list;

        /// <summary>"ticked": which lines are ticked at first; all of them when not given.</summary>
        public BackupDialog(string title, string intro, string okText, List<BackupItem> items, float scale, Font font, bool[] ticked = null)
        {
            Func<int, int> px = delegate (int v) { return (int)Math.Round(v * scale); };
            Text = title;
            Font = font;
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false;
            MinimizeBox = false;
            ShowInTaskbar = false;
            StartPosition = FormStartPosition.CenterParent;
            AutoScaleMode = AutoScaleMode.None;
            ClientSize = new Size(px(420), px(400));

            Controls.Add(new Label { Text = intro, Location = new Point(px(14), px(12)), Size = new Size(px(392), px(52)) });
            list = new CheckedListBox { Location = new Point(px(14), px(68)), Size = new Size(px(392), px(244)), CheckOnClick = true, IntegralHeight = false };
            for (int i = 0; i < items.Count; i++) list.Items.Add(items[i], ticked == null || (i < ticked.Length && ticked[i]));
            Controls.Add(list);

            var all = new Button { Text = "Tout cocher", Location = new Point(px(14), px(320)), Size = new Size(px(110), px(27)) };
            all.Click += delegate { TickAll(true); };
            Controls.Add(all);
            var none = new Button { Text = "Tout décocher", Location = new Point(px(130), px(320)), Size = new Size(px(110), px(27)) };
            none.Click += delegate { TickAll(false); };
            Controls.Add(none);

            var ok = new Button { Text = okText, Location = new Point(px(180), px(360)), Size = new Size(px(130), px(29)), DialogResult = DialogResult.OK };
            Controls.Add(ok);
            var cancel = new Button { Text = "Annuler", Location = new Point(px(316), px(360)), Size = new Size(px(90), px(29)), DialogResult = DialogResult.Cancel };
            Controls.Add(cancel);
            AcceptButton = ok;
            CancelButton = cancel;
        }

        private void TickAll(bool ticked)
        {
            for (int i = 0; i < list.Items.Count; i++) list.SetItemChecked(i, ticked);
        }

        public List<BackupItem> Chosen
        {
            get
            {
                var chosen = new List<BackupItem>();
                foreach (object item in list.CheckedItems) chosen.Add((BackupItem)item);
                return chosen;
            }
        }
    }
}
