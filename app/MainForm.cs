using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Text;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace HourVR
{
    /// <summary>
    /// The settings window. Every change is written to the settings file at once; the overlay
    /// reads the file again within half a second, so changes show up live in the headset.
    /// </summary>
    internal sealed class MainForm : Form
    {
        private sealed class Profile
        {
            public string Section;
            public string Label;
            public override string ToString() { return Label; }
        }

        private static readonly string[] FontChoices =
        {
            "Bahnschrift", "Segoe UI", "Arial", "Verdana", "Tahoma", "Trebuchet MS", "Calibri", "Consolas", "Impact",
        };
        private static readonly Color[] ColorPresets =
        {
            Color.FromArgb(255, 255, 255), Color.FromArgb(255, 176, 0), Color.FromArgb(124, 252, 138),
            Color.FromArgb(92, 225, 255), Color.FromArgb(255, 228, 92), Color.FromArgb(255, 122, 89),
        };

        private readonly string iniPath = Installer.IniPath;
        private IniFile ini = new IniFile();
        private long iniStamp = -1;
        private bool loading;
        private UpdateInfo pendingUpdate;
        private bool busy;

        // Header
        private Label lblState;
        private Button btnUpdate;
        // Display tab
        private CheckBox chkVisible, chkDate, chk24h;
        private HotkeyBox keyToggle, keyPlace, keyMenu;
        private KeyOrButtonBox keyCenter;
        private TrackBar trkSize, trkBrightness, trkBackground;
        private Label lblSize, lblBrightness, lblBackground;
        private Button btnColor;
        private ComboBox cmbFont;
        private PreviewPanel preview;
        // Alarm tab
        private CheckBox chkAlarm, chkSound, chkRepeat;
        private DateTimePicker dtAlarm;
        private Label lblCountdown, lblAlarmHelp;
        private TextBox txtMessage;
        private NumericUpDown numRing;
        // Position tab
        private ComboBox cmbProfile;
        private Button btnDeleteProfile;
        private NumericUpDown numX, numY, numDistance, numYaw, numPitch, numMenuClose;
        private Label lblPlaceHelp, lblProfileHint;
        private string profileToSelect; // set when the position shown must follow what the game uses
        // Program tab
        private Label lblVersion, lblLayer, lblUpdate;
        private CheckBox chkAutoUpdate, chkTestBuilds, chkDisable;
        private Button btnCheck;
        // Footer
        private Label lblStatus;
        private TabControl tabs;
        private readonly Timer timer = new Timer();

        // The window is laid out in the pixels of a screen at 100 %, then enlarged as a whole by the
        // scale Windows uses for text (125 %, 150 %...), so boxes and text always grow together.
        private static readonly Size DesignSize = new Size(500, 630);
        private readonly float scale;
        private readonly float fontScale; // 1, except in the layout test, which imitates other screens

        /// <summary>Size of the inside of the window once enlarged.</summary>
        internal Size WantedClientSize { get { return new Size(Px(DesignSize.Width), Px(DesignSize.Height)); } }
        internal TabControl Tabs { get { return tabs; } }

        internal static float SystemScale()
        {
            try
            {
                using (Graphics g = Graphics.FromHwnd(IntPtr.Zero)) return Math.Max(1f, g.DpiX / 96f);
            }
            catch (Exception)
            {
                return 1f;
            }
        }

        private int Px(int value)
        {
            return (int)Math.Round(value * scale);
        }

        private void ScaleAll(Control parent)
        {
            foreach (Control child in parent.Controls)
            {
                // A tab page is sized by its tab control.
                if (!(child is TabPage)) child.Bounds = new Rectangle(Px(child.Left), Px(child.Top), Px(child.Width), Px(child.Height));
                if (child is TabControl || child is TabPage) ScaleAll(child);
            }
        }

        public MainForm(bool justUpdated, string startupError, float testScale = 0f)
        {
            float system = SystemScale();
            scale = testScale > 0f ? testScale : system;
            fontScale = testScale > 0f ? testScale / system : 1f;

            Text = "hourVR";
            AutoScaleMode = AutoScaleMode.None; // done here, see ScaleAll
            Font = new Font("Segoe UI", 9f * fontScale);
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            ClientSize = DesignSize;
            try
            {
                using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("hourVR.icon.ico"))
                    if (s != null) Icon = new Icon(s);
            }
            catch (Exception)
            {
            }

            SuspendLayout();
            BuildHeader();
            tabs = new TabControl { Location = new Point(12, 70), Size = new Size(476, 524) };
            tabs.TabPages.Add(BuildDisplayTab());
            tabs.TabPages.Add(BuildAlarmTab());
            tabs.TabPages.Add(BuildPositionTab());
            tabs.TabPages.Add(BuildProgramTab());
            Controls.Add(tabs);
            lblStatus = new Label { Location = new Point(14, 602), Size = new Size(472, 20), ForeColor = SystemColors.GrayText, AutoEllipsis = true };
            Controls.Add(lblStatus);
            ScaleAll(this);
            ClientSize = WantedClientSize;
            ResumeLayout(false);
            PerformLayout();
            FitToScreen();

            Reload();
            RefreshState();
            if (startupError != null) SetStatus(startupError);
            else if (justUpdated) SetStatus("Mise à jour installée : version " + BuildInfo.Version + " (build " + BuildInfo.Build + ").");

            timer.Interval = 500;
            timer.Tick += delegate { OnTimer(); };
            timer.Start();
            Shown += delegate
            {
                if (testScale <= 0f && ini.GetBool(Settings.Program, "maj_auto", true)) CheckForUpdates(false);
            };
        }

        /// <summary>On a screen too small for the whole window, the window gets scroll bars instead of being cut.</summary>
        private void FitToScreen()
        {
            Rectangle work = Screen.PrimaryScreen.WorkingArea;
            Size wanted = WantedClientSize;
            Size frame = Size - ClientSize;
            bool tall = wanted.Height + frame.Height > work.Height;
            bool wide = wanted.Width + frame.Width > work.Width;
            if (!tall && !wide) return;
            AutoScroll = true;
            AutoScrollMinSize = wanted;
            int width = wanted.Width + (tall ? SystemInformation.VerticalScrollBarWidth : 0);
            int height = wanted.Height + (wide ? SystemInformation.HorizontalScrollBarHeight : 0);
            ClientSize = new Size(
                Math.Max(200, Math.Min(width, work.Width - frame.Width)),
                Math.Max(200, Math.Min(height, work.Height - frame.Height)));
        }

        /// <summary>For the layout test: shows the parts that are normally hidden or empty.</summary>
        internal void ShowEverything()
        {
            btnUpdate.Text = "Mettre à jour (10.10.10)";
            btnUpdate.Visible = true;
            lblUpdate.Text = "Version 10.10.10 (build 1234, version de test)";
            SetStatus("Mise à jour installée : version 10.10.10 (build 1234).");
        }

        // -----------------------------------------------------------------------------------------
        // Building the window
        // -----------------------------------------------------------------------------------------

        private void BuildHeader()
        {
            var picture = new PictureBox { Location = new Point(14, 12), Size = new Size(46, 46), SizeMode = PictureBoxSizeMode.Zoom };
            try
            {
                using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("hourVR.icon.png"))
                    if (s != null) picture.Image = new Bitmap(s);
            }
            catch (Exception)
            {
            }
            Controls.Add(picture);
            Controls.Add(new Label
            {
                Text = "hourVR",
                Location = new Point(68, 8),
                AutoSize = true,
                Font = new Font("Segoe UI Semibold", 15f * fontScale),
            });
            lblState = new Label { Location = new Point(71, 40), AutoSize = true };
            Controls.Add(lblState);
            btnUpdate = new Button { Location = new Point(318, 18), Size = new Size(168, 34), Visible = false };
            btnUpdate.Click += delegate { ApplyUpdate(); };
            Controls.Add(btnUpdate);
        }

        private static Label Caption(TabPage page, string text, int y)
        {
            var label = new Label { Text = text, Location = new Point(14, y + 4), AutoSize = true };
            page.Controls.Add(label);
            return label;
        }

        private static Label Hint(TabPage page, string text, int x, int y)
        {
            var label = new Label { Text = text, Location = new Point(x, y + 4), AutoSize = true, ForeColor = SystemColors.GrayText };
            page.Controls.Add(label);
            return label;
        }

        private TabPage BuildDisplayTab()
        {
            var page = new TabPage("Affichage") { BackColor = SystemColors.Window };
            int y = 14;

            chkVisible = new CheckBox { Text = "Afficher l'heure dès le lancement du jeu", Location = new Point(16, y), AutoSize = true };
            chkVisible.CheckedChanged += delegate { Change(Settings.General, "afficher_heure", chkVisible.Checked ? "1" : "0"); };
            page.Controls.Add(chkVisible);
            y += 32;

            Caption(page, "Touche afficher / masquer", y);
            keyToggle = new HotkeyBox { Location = new Point(184, y), Size = new Size(150, 23) };
            keyToggle.HotkeyChanged += delegate { Change(Settings.General, "touche_afficher", keyToggle.Hotkey); };
            page.Controls.Add(keyToggle);
            Hint(page, "clique, puis appuie", 342, y);
            y += 34;

            chkDate = new CheckBox { Text = "Afficher la date", Location = new Point(16, y), AutoSize = true };
            chkDate.CheckedChanged += delegate { Change(Settings.General, "afficher_date", chkDate.Checked ? "1" : "0"); };
            page.Controls.Add(chkDate);
            chk24h = new CheckBox { Text = "Format 24 heures", Location = new Point(184, y), AutoSize = true };
            chk24h.CheckedChanged += delegate { Change(Settings.General, "format_24h", chk24h.Checked ? "1" : "0"); };
            page.Controls.Add(chk24h);
            y += 34;

            Caption(page, "Taille des caractères", y);
            // AutoSize goes off before the size is given: while it is on, Windows imposes its own height,
            // already enlarged by the screen scale, and ScaleAll would enlarge it a second time.
            trkSize = new TrackBar
            {
                AutoSize = false, Location = new Point(178, y - 4), Size = new Size(220, 45),
                Minimum = 20, Maximum = 300, TickFrequency = 20, SmallChange = 5, LargeChange = 20,
            };
            trkSize.ValueChanged += delegate
            {
                lblSize.Text = trkSize.Value + " %";
                Change(Settings.General, "taille", trkSize.Value.ToString(CultureInfo.InvariantCulture));
            };
            page.Controls.Add(trkSize);
            lblSize = new Label { Location = new Point(402, y + 4), AutoSize = true };
            page.Controls.Add(lblSize);
            y += 46;

            Caption(page, "Couleur des caractères", y);
            btnColor = new Button { Location = new Point(184, y - 1), Size = new Size(58, 26), FlatStyle = FlatStyle.Flat };
            btnColor.Click += delegate
            {
                using (var dialog = new ColorDialog { Color = btnColor.BackColor, FullOpen = true })
                    if (dialog.ShowDialog(this) == DialogResult.OK) SetColor(dialog.Color);
            };
            page.Controls.Add(btnColor);
            int x = 254;
            foreach (Color preset in ColorPresets)
            {
                Color chosen = preset;
                var swatch = new Button { Location = new Point(x, y), Size = new Size(24, 24), FlatStyle = FlatStyle.Flat, BackColor = chosen };
                swatch.FlatAppearance.BorderColor = Color.Gray;
                swatch.Click += delegate { SetColor(chosen); };
                page.Controls.Add(swatch);
                x += 30;
            }
            y += 36;

            Caption(page, "Luminosité des caractères", y);
            trkBrightness = new TrackBar
            {
                AutoSize = false, Location = new Point(178, y - 4), Size = new Size(220, 45),
                Minimum = 10, Maximum = 100, TickFrequency = 10, SmallChange = 5, LargeChange = 10,
            };
            trkBrightness.ValueChanged += delegate
            {
                lblBrightness.Text = trkBrightness.Value + " %";
                Change(Settings.General, "luminosite", trkBrightness.Value.ToString(CultureInfo.InvariantCulture));
            };
            page.Controls.Add(trkBrightness);
            lblBrightness = new Label { Location = new Point(402, y + 4), AutoSize = true };
            page.Controls.Add(lblBrightness);
            y += 46;

            Caption(page, "Police", y);
            cmbFont = new ComboBox { Location = new Point(184, y), Size = new Size(214, 23), DropDownStyle = ComboBoxStyle.DropDownList };
            var installed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            try
            {
                using (var fonts = new InstalledFontCollection())
                    foreach (FontFamily family in fonts.Families) installed.Add(family.Name);
            }
            catch (Exception)
            {
            }
            foreach (string name in FontChoices)
                if (installed.Count == 0 || installed.Contains(name)) cmbFont.Items.Add(name);
            cmbFont.SelectedIndexChanged += delegate
            {
                if (cmbFont.SelectedItem != null) Change(Settings.General, "police", (string)cmbFont.SelectedItem);
            };
            page.Controls.Add(cmbFont);
            y += 34;

            Caption(page, "Fond sombre", y);
            trkBackground = new TrackBar
            {
                AutoSize = false, Location = new Point(178, y - 4), Size = new Size(220, 45),
                Minimum = 0, Maximum = 100, TickFrequency = 10, SmallChange = 5, LargeChange = 10,
            };
            trkBackground.ValueChanged += delegate
            {
                lblBackground.Text = trkBackground.Value + " %";
                Change(Settings.General, "fond_opacite", trkBackground.Value.ToString(CultureInfo.InvariantCulture));
            };
            page.Controls.Add(trkBackground);
            lblBackground = new Label { Location = new Point(402, y + 4), AutoSize = true };
            page.Controls.Add(lblBackground);
            y += 46;

            Hint(page, "Aperçu (la taille réelle se juge dans le casque)", 14, y - 4);
            y += 20;
            preview = new PreviewPanel { Location = new Point(16, y), Size = new Size(436, 104), BorderStyle = BorderStyle.FixedSingle };
            page.Controls.Add(preview);
            return page;
        }

        private TabPage BuildAlarmTab()
        {
            var page = new TabPage("Alarme") { BackColor = SystemColors.Window };
            int y = 14;

            chkAlarm = new CheckBox { Text = "Alarme active", Location = new Point(16, y), AutoSize = true };
            chkAlarm.CheckedChanged += delegate { Change(Settings.Alarm, "active", chkAlarm.Checked ? "1" : "0"); };
            page.Controls.Add(chkAlarm);
            y += 34;

            Caption(page, "Heure de l'alarme", y);
            dtAlarm = new DateTimePicker
            {
                Location = new Point(184, y), Size = new Size(80, 23), Format = DateTimePickerFormat.Custom, CustomFormat = "HH:mm", ShowUpDown = true,
            };
            dtAlarm.ValueChanged += delegate { Change(Settings.Alarm, "heure", dtAlarm.Value.ToString("HH:mm", CultureInfo.InvariantCulture)); };
            page.Controls.Add(dtAlarm);
            y += 36;

            Caption(page, "Ou sonner dans", y);
            int x = 184;
            foreach (int minutes in new[] { 15, 30, 60, 90, 120 })
            {
                int delay = minutes;
                string text = minutes < 60 ? minutes + " min" : (minutes / 60) + " h" + (minutes % 60 == 0 ? "" : " " + (minutes % 60));
                var button = new Button { Text = text, Location = new Point(x, y - 1), Size = new Size(54, 26) };
                button.Click += delegate { AlarmIn(delay); };
                page.Controls.Add(button);
                x += 55;
            }
            y += 38;

            lblCountdown = new Label { Location = new Point(184, y), AutoSize = true, Font = new Font("Segoe UI Semibold", 10f * fontScale) };
            page.Controls.Add(lblCountdown);
            y += 36;

            Caption(page, "Message (facultatif)", y);
            txtMessage = new TextBox { Location = new Point(184, y), Size = new Size(268, 23), MaxLength = 40 };
            txtMessage.TextChanged += delegate { Change(Settings.Alarm, "message", txtMessage.Text.Replace("\r", " ").Replace("\n", " ").Trim()); };
            page.Controls.Add(txtMessage);
            y += 36;

            chkSound = new CheckBox { Text = "Jouer un son", Location = new Point(16, y), AutoSize = true };
            chkSound.CheckedChanged += delegate { Change(Settings.Alarm, "son", chkSound.Checked ? "1" : "0"); };
            page.Controls.Add(chkSound);
            chkRepeat = new CheckBox { Text = "Répéter tous les jours", Location = new Point(184, y), AutoSize = true };
            chkRepeat.CheckedChanged += delegate { Change(Settings.Alarm, "repeter", chkRepeat.Checked ? "1" : "0"); };
            page.Controls.Add(chkRepeat);
            y += 34;

            Caption(page, "Durée de la sonnerie", y);
            numRing = new NumericUpDown { Location = new Point(184, y), Size = new Size(70, 23), Minimum = 5, Maximum = 600, Increment = 5 };
            numRing.ValueChanged += delegate { Change(Settings.Alarm, "duree_s", ((int)numRing.Value).ToString(CultureInfo.InvariantCulture)); };
            page.Controls.Add(numRing);
            Hint(page, "secondes", 262, y);
            y += 44;

            lblAlarmHelp = new Label { Location = new Point(16, y), Size = new Size(436, 130), ForeColor = SystemColors.GrayText };
            page.Controls.Add(lblAlarmHelp);
            return page;
        }

        private NumericUpDown PositionField(TabPage page, string caption, string unit, string hint, int y, decimal min, decimal max, string key)
        {
            Caption(page, caption, y);
            var field = new NumericUpDown
            {
                Location = new Point(184, y), Size = new Size(74, 23), Minimum = min, Maximum = max, DecimalPlaces = 1, Increment = 1,
            };
            field.ValueChanged += delegate
            {
                var profile = cmbProfile.SelectedItem as Profile;
                if (profile != null) Change(profile.Section, key, IniFile.FormatDouble((double)field.Value));
            };
            page.Controls.Add(field);
            Hint(page, unit + "   " + hint, 264, y);
            return field;
        }

        private TabPage BuildPositionTab()
        {
            var page = new TabPage("Position") { BackColor = SystemColors.Window };
            int y = 14;

            Caption(page, "Réglage pour", y);
            cmbProfile = new ComboBox { Location = new Point(184, y), Size = new Size(180, 23), DropDownStyle = ComboBoxStyle.DropDownList };
            cmbProfile.SelectedIndexChanged += delegate { ShowProfile(); };
            page.Controls.Add(cmbProfile);
            btnDeleteProfile = new Button { Text = "Supprimer", Location = new Point(372, y - 1), Size = new Size(80, 25) };
            btnDeleteProfile.Click += delegate { DeleteProfile(); };
            page.Controls.Add(btnDeleteProfile);
            y += 28;
            lblProfileHint = new Label { Location = new Point(16, y), Size = new Size(436, 34), AutoEllipsis = true };
            page.Controls.Add(lblProfileHint);
            y += 38;

            numX = PositionField(page, "Gauche / droite", "cm", "− gauche, + droite", y, -300, 300, "x_cm");
            y += 31;
            // The key, or the button of the steering wheel, that puts the clock back in front of the player in the game.
            Caption(page, "Touche « centrer »", y);
            keyCenter = new KeyOrButtonBox { Location = new Point(184, y), Size = new Size(268, 23) };
            keyCenter.ValueChanged += delegate
            {
                Mutate(delegate (IniFile file)
                {
                    file.Set(Settings.General, "touche_centrer", keyCenter.Hotkey);
                    file.Set(Settings.General, "bouton_centrer", keyCenter.Button);
                });
            };
            keyCenter.Taken += delegate
            {
                string shown = keyCenter.Shown;
                SetStatus(shown.Length == 0 ? "Touche « centrer » : aucune." : "Touche « centrer » enregistrée : " + shown + ".");
            };
            page.Controls.Add(keyCenter);
            y += 31;
            numY = PositionField(page, "Hauteur", "cm", "0 = hauteur des yeux", y, -300, 300, "y_cm");
            y += 32;
            numDistance = PositionField(page, "Distance", "cm", "devant toi", y, -300, 300, "distance_cm");
            y += 32;
            numYaw = PositionField(page, "Rotation", "°", "+ tourné vers la gauche", y, -180, 180, "rotation_deg");
            y += 32;
            numPitch = PositionField(page, "Inclinaison", "°", "− face tournée vers le haut", y, -90, 90, "inclinaison_deg");
            y += 36;

            var reset = new Button { Text = "Remettre la position de départ", Location = new Point(184, y), Size = new Size(210, 27) };
            reset.Click += delegate
            {
                var profile = cmbProfile.SelectedItem as Profile;
                if (profile == null) return;
                Mutate(delegate (IniFile file) { Settings.WritePosition(file, profile.Section, new PanelPosition()); });
            };
            page.Controls.Add(reset);
            y += 38;

            Caption(page, "Touche « menu en jeu »", y);
            keyMenu = new HotkeyBox { Location = new Point(184, y), Size = new Size(150, 23) };
            keyMenu.HotkeyChanged += delegate { Change(Settings.General, "touche_reglage", keyMenu.Hotkey); };
            page.Controls.Add(keyMenu);
            Hint(page, "clique, puis appuie", 342, y);
            y += 29;

            Caption(page, "Fermeture du menu", y);
            numMenuClose = new NumericUpDown { Location = new Point(184, y), Size = new Size(74, 23), Minimum = 3, Maximum = 99 };
            numMenuClose.ValueChanged += delegate
            {
                Change(Settings.General, "menu_fermeture_s", ((int)numMenuClose.Value).ToString(CultureInfo.InvariantCulture));
            };
            page.Controls.Add(numMenuClose);
            Hint(page, "secondes sans touche (99 max)", 264, y);
            y += 29;

            Caption(page, "Touche « poser ici »", y);
            keyPlace = new HotkeyBox { Location = new Point(184, y), Size = new Size(150, 23) };
            keyPlace.HotkeyChanged += delegate { Change(Settings.General, "touche_placer", keyPlace.Hotkey); };
            page.Controls.Add(keyPlace);
            y += 30;

            lblPlaceHelp = new Label { Location = new Point(16, y), Size = new Size(436, 86), ForeColor = SystemColors.GrayText };
            page.Controls.Add(lblPlaceHelp);
            return page;
        }

        private TabPage BuildProgramTab()
        {
            var page = new TabPage("Programme") { BackColor = SystemColors.Window };
            int y = 14;

            // The tick follows what Windows really holds, so it only moves once the change is done.
            chkDisable = new CheckBox
            {
                Text = "Désactiver complètement hourVR (les jeux ne le chargent plus)", Location = new Point(16, y), AutoSize = true, AutoCheck = false,
            };
            chkDisable.Click += delegate { ToggleDisabled(); };
            page.Controls.Add(chkDisable);
            y += 32;

            lblVersion = new Label { Location = new Point(16, y), AutoSize = true };
            page.Controls.Add(lblVersion);
            y += 24;
            lblLayer = new Label { Location = new Point(16, y), AutoSize = true };
            page.Controls.Add(lblLayer);
            y += 36;

            btnCheck = new Button { Text = "Vérifier les mises à jour", Location = new Point(16, y), Size = new Size(190, 30) };
            btnCheck.Click += delegate { CheckForUpdates(true); };
            page.Controls.Add(btnCheck);
            y += 36;
            lblUpdate = new Label { Location = new Point(16, y), AutoSize = true, ForeColor = SystemColors.GrayText };
            page.Controls.Add(lblUpdate);
            y += 28;

            chkAutoUpdate = new CheckBox { Text = "Vérifier à chaque ouverture du programme", Location = new Point(16, y), AutoSize = true };
            chkAutoUpdate.CheckedChanged += delegate { Change(Settings.Program, "maj_auto", chkAutoUpdate.Checked ? "1" : "0"); };
            page.Controls.Add(chkAutoUpdate);
            y += 26;
            chkTestBuilds = new CheckBox { Text = "Recevoir aussi les versions de test", Location = new Point(16, y), AutoSize = true };
            chkTestBuilds.CheckedChanged += delegate { Change(Settings.Program, "versions_test", chkTestBuilds.Checked ? "1" : "0"); };
            page.Controls.Add(chkTestBuilds);
            y += 40;

            var repair = new Button { Text = "Réparer l'installation", Location = new Point(16, y), Size = new Size(190, 30) };
            repair.Click += delegate
            {
                // Repairing means "make it show again": it also switches a disabled overlay back on.
                string error = Installer.Install();
                if (error == null && Installer.GetLayerState() == Installer.LayerState.Disabled) error = Installer.SetLayerEnabled(true);
                RefreshState();
                SetStatus(error ?? "Installation vérifiée : tout est en place.");
            };
            page.Controls.Add(repair);
            var uninstall = new Button { Text = "Désinstaller hourVR", Location = new Point(214, y), Size = new Size(190, 30) };
            uninstall.Click += delegate { Uninstall(); };
            page.Controls.Add(uninstall);
            y += 40;

            // The profiles in a file, to bring them back after a new installation of Windows for instance.
            var save = new Button { Text = "Sauvegarder les profils…", Location = new Point(16, y), Size = new Size(190, 30) };
            save.Click += delegate { SaveProfiles(); };
            page.Controls.Add(save);
            var restore = new Button { Text = "Restaurer des profils…", Location = new Point(214, y), Size = new Size(190, 30) };
            restore.Click += delegate { RestoreProfiles(); };
            page.Controls.Add(restore);
            y += 40;

            var folder = new LinkLabel { Text = "Ouvrir le dossier de hourVR (réglages, journal)", Location = new Point(16, y), AutoSize = true };
            folder.LinkClicked += delegate { Open(Installer.InstallDir); };
            page.Controls.Add(folder);
            y += 24;
            var project = new LinkLabel { Text = "Page du projet sur GitHub", Location = new Point(16, y), AutoSize = true };
            project.LinkClicked += delegate { Open(Updater.ProjectUrl); };
            page.Controls.Add(project);
            y += 34;

            page.Controls.Add(new Label
            {
                Location = new Point(16, y),
                Size = new Size(436, 110),
                ForeColor = SystemColors.GrayText,
                Text = "L'overlay se charge tout seul avec chaque jeu OpenXR : ce programme n'a pas besoin de rester ouvert.\r\n\r\n"
                     + "Les réglages changés ici s'appliquent tout de suite, même pendant que le jeu tourne. "
                     + "Une mise à jour de l'overlay prend effet au prochain lancement du jeu.",
            });
            return page;
        }

        // -----------------------------------------------------------------------------------------
        // Settings file
        // -----------------------------------------------------------------------------------------

        private long Stamp()
        {
            try
            {
                var info = new FileInfo(iniPath);
                return info.Exists ? info.LastWriteTimeUtc.Ticks ^ (info.Length << 44) : 0;
            }
            catch (Exception)
            {
                return 0;
            }
        }

        /// <summary>Reads the file again, applies one change, saves.</summary>
        private void Mutate(Action<IniFile> change)
        {
            if (loading) return;
            try
            {
                IniFile fresh = IniFile.Load(iniPath);
                change(fresh);
                fresh.Save(iniPath);
                ini = fresh;
                iniStamp = Stamp();
                ShowSettings();
            }
            catch (Exception e)
            {
                SetStatus("Réglage non enregistré : " + e.Message);
            }
        }

        private void Change(string section, string key, string value)
        {
            if (loading) return;
            if (ini.Get(section, key, null) == value) return;
            Mutate(delegate (IniFile file) { file.Set(section, key, value); });
        }

        private static bool IsGameSection(string section)
        {
            return section.StartsWith(Settings.GamePositionPrefix, StringComparison.Ordinal) && section.Length > Settings.GamePositionPrefix.Length;
        }

        private static bool SamePosition(PanelPosition a, PanelPosition b)
        {
            return a.X == b.X && a.Y == b.Y && a.Distance == b.Distance && a.Yaw == b.Yaw && a.Pitch == b.Pitch;
        }

        /// <summary>The own position of a game that is running right now, or null.</summary>
        private static string RunningGameSection(IniFile file)
        {
            foreach (string section in file.SectionNames())
            {
                if (!IsGameSection(section)) continue;
                try
                {
                    string exe = section.Substring(Settings.GamePositionPrefix.Length);
                    Process[] running = Process.GetProcessesByName(Path.GetFileNameWithoutExtension(exe));
                    foreach (Process p in running) p.Dispose();
                    if (running.Length > 0) return section;
                }
                catch (Exception)
                {
                }
            }
            return null;
        }

        private void Reload()
        {
            bool firstLoad = iniStamp == -1;
            IniFile fresh = IniFile.Load(iniPath);
            // A game with its own position no longer follows "Tous les jeux". So that the fields act on
            // what the player sees, the list switches to that game: at opening when the game is running,
            // and later whenever the key in the headset has just placed the panel.
            if (firstLoad)
            {
                profileToSelect = RunningGameSection(fresh);
            }
            else
            {
                List<string> before = ini.SectionNames();
                foreach (string section in fresh.SectionNames())
                {
                    if (!IsGameSection(section)) continue;
                    if (!before.Contains(section) || !SamePosition(Settings.ReadPosition(fresh, section), Settings.ReadPosition(ini, section)))
                        profileToSelect = section;
                }
            }
            ini = fresh;
            iniStamp = Stamp();
            ShowSettings();
        }

        /// <summary>Copies the settings into the controls.</summary>
        private void ShowSettings()
        {
            loading = true;
            try
            {
                chkVisible.Checked = ini.GetBool(Settings.General, "afficher_heure", true);
                keyToggle.Hotkey = ini.Get(Settings.General, "touche_afficher", Settings.DefaultToggleKey);
                keyPlace.Hotkey = ini.Get(Settings.General, "touche_placer", Settings.DefaultPlaceKey);
                keyCenter.SetValue(ini.Get(Settings.General, "touche_centrer", ""), ini.Get(Settings.General, "bouton_centrer", ""));
                keyMenu.Hotkey = ini.Get(Settings.General, "touche_reglage", Settings.DefaultMenuKey);
                numMenuClose.Value = ini.GetInt(Settings.General, "menu_fermeture_s", 15, 3, 99);
                chkDate.Checked = ini.GetBool(Settings.General, "afficher_date", true);
                chk24h.Checked = ini.GetBool(Settings.General, "format_24h", true);
                trkSize.Value = ini.GetInt(Settings.General, "taille", 40, trkSize.Minimum, trkSize.Maximum);
                lblSize.Text = trkSize.Value + " %";
                trkBrightness.Value = ini.GetInt(Settings.General, "luminosite", 100, trkBrightness.Minimum, trkBrightness.Maximum);
                lblBrightness.Text = trkBrightness.Value + " %";
                trkBackground.Value = ini.GetInt(Settings.General, "fond_opacite", 60, 0, 100);
                lblBackground.Text = trkBackground.Value + " %";
                btnColor.BackColor = Settings.ReadColor(ini);
                string font = ini.Get(Settings.General, "police", Settings.DefaultFont);
                if (font.Length == 0) font = Settings.DefaultFont;
                if (!cmbFont.Items.Contains(font)) cmbFont.Items.Add(font);
                cmbFont.SelectedItem = font;

                chkAlarm.Checked = ini.GetBool(Settings.Alarm, "active", false);
                int hour, minute;
                Settings.ParseTime(ini.Get(Settings.Alarm, "heure", "22:30"), out hour, out minute);
                DateTime today = DateTime.Today;
                var alarmTime = new DateTime(today.Year, today.Month, today.Day, hour, minute, 0);
                if (dtAlarm.Value.Hour != hour || dtAlarm.Value.Minute != minute) dtAlarm.Value = alarmTime;
                string message = ini.Get(Settings.Alarm, "message", "");
                if (txtMessage.Text.Trim() != message) txtMessage.Text = message;
                chkSound.Checked = ini.GetBool(Settings.Alarm, "son", true);
                chkRepeat.Checked = ini.GetBool(Settings.Alarm, "repeter", false);
                numRing.Value = ini.GetInt(Settings.Alarm, "duree_s", 60, 5, 600);

                chkAutoUpdate.Checked = ini.GetBool(Settings.Program, "maj_auto", true);
                chkTestBuilds.Checked = ini.GetBool(Settings.Program, "versions_test", BuildInfo.Channel != "stable");

                // Positions: one for all games, plus one per game placed with the key in the headset.
                var selected = cmbProfile.SelectedItem as Profile;
                string wanted = profileToSelect ?? (selected != null ? selected.Section : Settings.DefaultPosition);
                profileToSelect = null;
                cmbProfile.Items.Clear();
                cmbProfile.Items.Add(new Profile { Section = Settings.DefaultPosition, Label = "Tous les jeux" });
                foreach (string section in ini.SectionNames())
                {
                    if (IsGameSection(section))
                        cmbProfile.Items.Add(new Profile { Section = section, Label = section.Substring(Settings.GamePositionPrefix.Length) });
                }
                int index = 0;
                for (int i = 0; i < cmbProfile.Items.Count; i++)
                    if (((Profile)cmbProfile.Items[i]).Section == wanted) index = i;
                cmbProfile.SelectedIndex = index;
                ShowProfileValues();

                string toggle = keyToggle.Hotkey.Length == 0 ? "la touche choisie" : keyToggle.Hotkey.Replace("+", " + ");
                string place = keyPlace.Hotkey.Length == 0 ? "la touche choisie" : keyPlace.Hotkey.Replace("+", " + ");
                lblAlarmHelp.Text = "Tant que l'alarme est active, son heure et le décompte s'affichent sous l'heure.\r\n\r\n"
                                  + "Quand elle sonne, un message rouge passe devant tes yeux, où que tu regardes. "
                                  + toggle + " l'arrête ; sinon elle s'arrête seule après la durée choisie.";
                string menu = keyMenu.Hotkey.Length == 0 ? "la touche choisie" : keyMenu.Hotkey.Replace("+", " + ");
                lblPlaceHelp.Text = "Dans le jeu : regarde droit devant et appuie sur la touche « centrer », l'heure revient devant toi. "
                                  + menu + " ouvre ou ferme le menu (Ctrl + flèches). " + place + " pose l'heure là où tu regardes.\r\n"
                                  + "La position est gardée pour ce jeu (sinon celle de « Tous les jeux »).";
            }
            finally
            {
                loading = false;
            }
            UpdatePreview();
        }

        private void ShowProfile()
        {
            if (loading) return;
            loading = true;
            try { ShowProfileValues(); }
            finally { loading = false; }
        }

        private void ShowProfileValues()
        {
            var profile = cmbProfile.SelectedItem as Profile;
            if (profile == null) return;
            PanelPosition p = Settings.ReadPosition(ini, profile.Section);
            numX.Value = Clamp(numX, p.X);
            numY.Value = Clamp(numY, p.Y);
            numDistance.Value = Clamp(numDistance, p.Distance);
            numYaw.Value = Clamp(numYaw, p.Yaw);
            numPitch.Value = Clamp(numPitch, p.Pitch);
            bool own = profile.Section != Settings.DefaultPosition;
            btnDeleteProfile.Enabled = own;
            // Says which games the fields act on: the trap is changing "Tous les jeux" for a game that has its own position.
            var games = new List<string>();
            foreach (object item in cmbProfile.Items)
                if (((Profile)item).Section != Settings.DefaultPosition) games.Add(((Profile)item).Label);
            if (own)
            {
                lblProfileHint.ForeColor = SystemColors.GrayText;
                lblProfileHint.Text = "Position propre à ce jeu. « Supprimer » le remet sur la position de tous les jeux.";
            }
            else if (games.Count == 0)
            {
                lblProfileHint.ForeColor = SystemColors.GrayText;
                lblProfileHint.Text = "Utilisée par tous les jeux.";
            }
            else
            {
                lblProfileHint.ForeColor = Color.FromArgb(190, 80, 0);
                lblProfileHint.Text = "Attention : " + string.Join(", ", games.ToArray()) + (games.Count == 1 ? " a sa propre position" : " ont leur propre position")
                                    + " et ne suit pas ce réglage. Choisis le jeu dans la liste pour le régler.";
            }
        }

        private static decimal Clamp(NumericUpDown field, double value)
        {
            decimal v = (decimal)Math.Round(value, 1);
            return Math.Max(field.Minimum, Math.Min(field.Maximum, v));
        }

        private void DeleteProfile()
        {
            var profile = cmbProfile.SelectedItem as Profile;
            if (profile == null || profile.Section == Settings.DefaultPosition) return;
            string question = "Supprimer la position propre à « " + profile.Label + " » ?\r\nCe jeu utilisera la position « Tous les jeux ».";
            if (MessageBox.Show(this, question, "hourVR", MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes) return;
            cmbProfile.SelectedIndex = 0;
            Mutate(delegate (IniFile file) { file.RemoveSection(profile.Section); });
        }

        private void SetColor(Color color)
        {
            btnColor.BackColor = color;
            Change(Settings.General, "couleur", Settings.FormatColor(color));
        }

        private void AlarmIn(int minutes)
        {
            DateTime when = DateTime.Now.AddMinutes(minutes);
            if (when.Second > 0) when = when.AddMinutes(1); // the alarm rings at second 0: never early
            string text = when.ToString("HH:mm", CultureInfo.InvariantCulture);
            Mutate(delegate (IniFile file)
            {
                file.Set(Settings.Alarm, "heure", text);
                file.Set(Settings.Alarm, "active", "1");
            });
        }

        // -----------------------------------------------------------------------------------------
        // Live parts
        // -----------------------------------------------------------------------------------------

        private TimeSpan UntilAlarm()
        {
            int hour, minute;
            Settings.ParseTime(ini.Get(Settings.Alarm, "heure", "22:30"), out hour, out minute);
            DateTime now = DateTime.Now;
            var next = new DateTime(now.Year, now.Month, now.Day, hour, minute, 0);
            if (next <= now) next = next.AddDays(1);
            return next - now;
        }

        private static string FormatCountdown(TimeSpan span)
        {
            int total = (int)Math.Max(0, Math.Floor(span.TotalSeconds));
            int h = total / 3600, m = (total % 3600) / 60, s = total % 60;
            return h > 0
                ? string.Format(CultureInfo.InvariantCulture, "{0}:{1:00}:{2:00}", h, m, s)
                : string.Format(CultureInfo.InvariantCulture, "{0:00}:{1:00}", m, s);
        }

        private void UpdatePreview()
        {
            bool alarm = ini.GetBool(Settings.Alarm, "active", false);
            string alarmTime = ini.Get(Settings.Alarm, "heure", "22:30");
            string countdown = FormatCountdown(UntilAlarm());
            lblCountdown.Text = alarm ? "Sonnera dans " + countdown : "Alarme inactive";

            DateTime now = DateTime.Now;
            preview.Hidden = !ini.GetBool(Settings.General, "afficher_heure", true);
            preview.TimeText = ini.GetBool(Settings.General, "format_24h", true)
                ? now.ToString("HH:mm", CultureInfo.InvariantCulture)
                : now.ToString("h:mm tt", CultureInfo.InvariantCulture);
            preview.DateText = ini.GetBool(Settings.General, "afficher_date", true) ? now.ToString("dddd d MMMM", CultureInfo.CurrentCulture) : "";
            preview.AlarmText = alarm ? "Alarme " + alarmTime + "   −" + countdown : "";
            preview.TextColor = Settings.ReadColor(ini);
            preview.Brightness = ini.GetInt(Settings.General, "luminosite", 100, 10, 100);
            preview.FontName = ini.Get(Settings.General, "police", Settings.DefaultFont);
            preview.BackgroundOpacity = ini.GetInt(Settings.General, "fond_opacite", 60, 0, 100);
            preview.Invalidate();
        }

        private void OnTimer()
        {
            // The overlay also writes the file (key pressed in the headset, alarm that has rung).
            if (Stamp() != iniStamp) Reload();
            else UpdatePreview();
        }

        private void ToggleDisabled()
        {
            bool disable = Installer.GetLayerState() != Installer.LayerState.Disabled;
            string error = Installer.SetLayerEnabled(!disable);
            RefreshState();
            SetStatus(error ?? (disable
                ? "hourVR est désactivé : les jeux ne le chargeront plus à leur prochain lancement."
                : "hourVR est réactivé : il se chargera au prochain lancement d'un jeu."));
        }

        private void RefreshState()
        {
            Installer.LayerState state = Installer.GetLayerState();
            bool files = File.Exists(Installer.LayerDll) && File.Exists(Installer.LayerJson);
            bool ok = state == Installer.LayerState.Enabled && files;
            bool disabled = state == Installer.LayerState.Disabled && files;
            chkDisable.Checked = disabled;
            chkDisable.Enabled = ok || disabled;
            lblState.Text = ok ? "Overlay installé et actif" : disabled ? "Overlay désactivé" : "Overlay non installé";
            lblState.ForeColor = ok ? Color.FromArgb(0, 128, 60) : Color.FromArgb(190, 80, 0);
            lblVersion.Text = "Version " + BuildInfo.Version + " (build " + BuildInfo.Build + (BuildInfo.Channel == "stable" ? ")" : ", version de test)");
            lblLayer.Text = ok ? "Overlay déclaré à OpenXR : il se charge avec chaque jeu OpenXR."
                : disabled ? "Overlay désactivé : aucun jeu ne le charge. Décoche la case plus bas pour le réactiver."
                : "Overlay absent : clique sur « Réparer l'installation ».";
        }

        private void SetStatus(string text)
        {
            lblStatus.Text = text;
        }

        private static void Open(string target)
        {
            try
            {
                Process.Start(new ProcessStartInfo(target) { UseShellExecute = true });
            }
            catch (Exception)
            {
            }
        }

        // -----------------------------------------------------------------------------------------
        // Updates and uninstall
        // -----------------------------------------------------------------------------------------

        private void CheckForUpdates(bool askedByUser)
        {
            if (busy) return;
            busy = true;
            btnCheck.Enabled = false;
            lblUpdate.Text = "Recherche…";
            bool includeTest = chkTestBuilds.Checked;
            Task.Run(delegate
            {
                UpdateInfo found = null;
                string error = null;
                try
                {
                    found = Updater.Check(includeTest);
                }
                catch (Exception e)
                {
                    error = e.Message;
                }
                try
                {
                    BeginInvoke((MethodInvoker)delegate { UpdateChecked(found, error, askedByUser); });
                }
                catch (InvalidOperationException)
                {
                    // the window was closed meanwhile
                }
            });
        }

        private void UpdateChecked(UpdateInfo found, string error, bool askedByUser)
        {
            busy = false;
            btnCheck.Enabled = true;
            pendingUpdate = found;
            if (error != null)
            {
                lblUpdate.Text = "Vérification impossible";
                if (askedByUser) SetStatus("GitHub n'a pas répondu : " + error);
                return;
            }
            if (found == null)
            {
                lblUpdate.Text = "hourVR est à jour";
                btnUpdate.Visible = false;
                return;
            }
            lblUpdate.Text = "Version " + found.Label;
            btnUpdate.Text = "Mettre à jour (" + found.Version + ")";
            btnUpdate.Visible = true;
            if (askedByUser) ApplyUpdate();
        }

        private void ApplyUpdate()
        {
            UpdateInfo update = pendingUpdate;
            if (update == null || busy) return;
            string question = "Installer la version " + update.Label + " ?\r\n\r\nLe programme se relance tout seul. "
                            + "Si un jeu tourne, l'overlay sera à jour à son prochain lancement.";
            if (MessageBox.Show(this, question, "hourVR", MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes) return;
            busy = true;
            btnUpdate.Enabled = false;
            btnCheck.Enabled = false;
            SetStatus("Téléchargement de la version " + update.Version + "…");
            Task.Run(delegate
            {
                string error;
                try
                {
                    error = Updater.Apply(update);
                }
                catch (Exception e)
                {
                    error = e.Message;
                }
                try
                {
                    BeginInvoke((MethodInvoker)delegate
                    {
                        busy = false;
                        if (error == null)
                        {
                            Close(); // the new program is starting
                            return;
                        }
                        btnUpdate.Enabled = true;
                        btnCheck.Enabled = true;
                        SetStatus(error);
                    });
                }
                catch (InvalidOperationException)
                {
                }
            });
        }

        private void SaveProfiles()
        {
            try
            {
                IniFile current = IniFile.Load(iniPath);
                List<BackupItem> items = Backup.Items(current);
                if (items.Count == 0)
                {
                    SetStatus("Rien à sauvegarder pour l'instant.");
                    return;
                }
                List<BackupItem> chosen;
                const string intro = "Coche les profils à mettre dans le fichier de sauvegarde. Tout est coché au départ : "
                                   + "décoche ce que tu ne veux pas garder.";
                using (var dialog = new BackupDialog("Sauvegarder les profils", intro, "Sauvegarder…", items, scale, Font))
                {
                    if (dialog.ShowDialog(this) != DialogResult.OK) return;
                    chosen = dialog.Chosen;
                }
                if (chosen.Count == 0)
                {
                    SetStatus("Aucun profil coché : rien n'a été sauvegardé.");
                    return;
                }
                using (var file = new SaveFileDialog())
                {
                    file.Title = "Sauvegarder les profils";
                    file.Filter = "Sauvegarde hourVR (*.ini)|*.ini";
                    file.FileName = "hourVR-profils.ini";
                    file.InitialDirectory = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
                    if (file.ShowDialog(this) != DialogResult.OK) return;
                    Backup.Extract(current, chosen).Save(file.FileName);
                    SetStatus(chosen.Count + (chosen.Count > 1 ? " profils sauvegardés dans " : " profil sauvegardé dans ") + file.FileName);
                }
            }
            catch (Exception e)
            {
                SetStatus("Sauvegarde impossible : " + e.Message);
            }
        }

        private void RestoreProfiles()
        {
            try
            {
                IniFile backup;
                using (var file = new OpenFileDialog())
                {
                    file.Title = "Restaurer des profils";
                    file.Filter = "Sauvegarde hourVR (*.ini)|*.ini|Tous les fichiers (*.*)|*.*";
                    file.InitialDirectory = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
                    if (file.ShowDialog(this) != DialogResult.OK) return;
                    backup = IniFile.Load(file.FileName);
                }
                List<BackupItem> items = Backup.IsBackup(backup) ? Backup.Items(backup) : new List<BackupItem>();
                if (items.Count == 0)
                {
                    SetStatus("Ce fichier n'est pas une sauvegarde de profils hourVR.");
                    return;
                }
                List<BackupItem> chosen;
                const string intro = "Coche les profils à reprendre de cette sauvegarde. Chacun remplace le profil du même nom ; "
                                   + "les autres réglages ne changent pas.";
                using (var dialog = new BackupDialog("Restaurer des profils", intro, "Restaurer", items, scale, Font))
                {
                    if (dialog.ShowDialog(this) != DialogResult.OK) return;
                    chosen = dialog.Chosen;
                }
                if (chosen.Count == 0)
                {
                    SetStatus("Aucun profil coché : rien n'a été changé.");
                    return;
                }
                Mutate(delegate (IniFile current) { Backup.Restore(current, backup, chosen); });
                SetStatus(chosen.Count + (chosen.Count > 1 ? " profils restaurés." : " profil restauré."));
            }
            catch (Exception e)
            {
                SetStatus("Restauration impossible : " + e.Message);
            }
        }

        private void Uninstall()
        {
            const string question = "Désinstaller hourVR ?\r\n\r\nL'heure ne s'affichera plus dans les jeux.";
            if (MessageBox.Show(this, question, "hourVR", MessageBoxButtons.YesNo, MessageBoxIcon.Warning, MessageBoxDefaultButton.Button2) != DialogResult.Yes) return;
            const string keep = "Garder tes réglages (positions, alarme, couleur) pour une prochaine installation ?";
            DialogResult answer = MessageBox.Show(this, keep, "hourVR", MessageBoxButtons.YesNoCancel, MessageBoxIcon.Question);
            if (answer == DialogResult.Cancel) return;
            string error = Installer.Uninstall(answer == DialogResult.Yes);
            if (error != null)
            {
                SetStatus(error);
                RefreshState();
                return;
            }
            timer.Stop();
            MessageBox.Show(this, "hourVR est désinstallé.", "hourVR", MessageBoxButtons.OK, MessageBoxIcon.Information);
            Close();
        }
    }
}
