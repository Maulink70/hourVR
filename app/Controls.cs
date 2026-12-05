using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.Windows.Forms;

namespace HourVR
{
    /// <summary>A box that records the key combination pressed while it has the focus.</summary>
    internal sealed class HotkeyBox : TextBox
    {
        private string hotkey = "";
        public event EventHandler HotkeyChanged;

        public HotkeyBox()
        {
            ReadOnly = true;
            ShortcutsEnabled = false;
            TextAlign = HorizontalAlignment.Center;
            Cursor = Cursors.Hand;
            BackColor = SystemColors.Window;
        }

        public string Hotkey
        {
            get { return hotkey; }
            set
            {
                hotkey = value ?? "";
                ShowValue();
            }
        }

        private void ShowValue()
        {
            Text = hotkey.Length == 0 ? "(aucune)" : hotkey.Replace("+", " + ");
        }

        protected override void OnEnter(EventArgs e)
        {
            base.OnEnter(e);
            BackColor = Color.FromArgb(255, 244, 200);
            Text = "Appuie sur la touche…";
        }

        protected override void OnLeave(EventArgs e)
        {
            base.OnLeave(e);
            BackColor = SystemColors.Window;
            ShowValue();
        }

        // Every key goes through here first, including Tab, F10 and the Alt combinations.
        protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
        {
            int vk = (int)(keyData & Keys.KeyCode);
            if (HotkeyText.IsModifier(vk)) return true; // wait for the real key
            bool ctrl = (keyData & Keys.Control) != 0, alt = (keyData & Keys.Alt) != 0, shift = (keyData & Keys.Shift) != 0;
            bool bare = !ctrl && !alt && !shift;
            if (bare && vk == (int)Keys.Escape)
            {
                LeaveBox(); // cancel
                return true;
            }
            string value = bare && (vk == (int)Keys.Back || vk == (int)Keys.Delete) ? "" : HotkeyText.Format(ctrl, alt, shift, vk);
            if (value != hotkey)
            {
                hotkey = value;
                EventHandler handler = HotkeyChanged;
                if (handler != null) handler(this, EventArgs.Empty);
            }
            LeaveBox();
            return true;
        }

        private void LeaveBox()
        {
            if (Parent != null) Parent.SelectNextControl(this, true, true, true, true);
            if (Focused) ShowValue();
        }
    }

    /// <summary>
    /// A box that takes either a keyboard key (with Ctrl, Alt, Shift) or a button of a game controller
    /// (steering wheel, throttle...): click it, then press the key or the button.
    /// </summary>
    internal sealed class KeyOrButtonBox : TextBox
    {
        private string hotkey = "", button = "";
        private bool waiting; // for a key or a button
        private readonly Timer watch = new Timer { Interval = 40 };
        public event EventHandler ValueChanged;
        /// <summary>A key or a button has just been taken, even the same as before.</summary>
        public event EventHandler Taken;

        /// <summary>The value as shown in the box.</summary>
        public string Shown
        {
            get
            {
                string label = ButtonLabel(button);
                return label.Length > 0 ? label : hotkey.Length > 0 ? hotkey.Replace("+", " + ") : "";
            }
        }

        public KeyOrButtonBox()
        {
            ReadOnly = true;
            ShortcutsEnabled = false;
            TextAlign = HorizontalAlignment.Center;
            Cursor = Cursors.Hand;
            BackColor = SystemColors.Window;
            watch.Tick += delegate { Watch(); };
        }

        /// <summary>The keyboard key ("Ctrl+F10"), empty when a controller button or nothing is chosen.</summary>
        public string Hotkey { get { return hotkey; } }

        /// <summary>The controller button as written in the settings file ("device|number|name"), or empty.</summary>
        public string Button { get { return button; } }

        public void SetValue(string key, string padButton)
        {
            hotkey = key ?? "";
            button = padButton ?? "";
            if (!waiting) ShowValue();
        }

        /// <summary>"Bouton 8 – FANATEC Wheel" for "device|7|FANATEC Wheel"; empty when the text is not a button.</summary>
        internal static string ButtonLabel(string padButton)
        {
            string[] parts = (padButton ?? "").Split('|');
            int number;
            if (parts.Length < 2 || parts[0].Trim().Length == 0) return "";
            if (!int.TryParse(parts[1].Trim(), System.Globalization.NumberStyles.Integer, System.Globalization.CultureInfo.InvariantCulture, out number)
                || number < 0) return "";
            string name = parts.Length > 2 ? parts[2].Trim() : "";
            return "Bouton " + (number + 1) + (name.Length == 0 ? "" : " – " + name);
        }

        private void ShowValue()
        {
            string shown = Shown;
            Text = shown.Length > 0 ? shown : "(aucune) clique, puis appuie";
        }

        private void StartWaiting()
        {
            if (waiting) return;
            waiting = true;
            BackColor = Color.FromArgb(255, 244, 200);
            Text = "Appuie sur une touche ou un bouton du volant…";
            Update(); // shown before the controllers are looked for, which can take a moment
            Pads.Begin(); // without controllers, the keyboard still works
            watch.Start();
        }

        private void StopWaiting()
        {
            if (!waiting) return;
            waiting = false;
            watch.Stop();
            Pads.Stop();
            BackColor = SystemColors.Window;
            ShowValue();
        }

        protected override void OnEnter(EventArgs e)
        {
            base.OnEnter(e);
            StartWaiting();
        }

        // A click in the box always starts again, also when the box was already the selected one.
        protected override void OnMouseDown(MouseEventArgs e)
        {
            base.OnMouseDown(e);
            StartWaiting();
        }

        protected override void OnLeave(EventArgs e)
        {
            base.OnLeave(e);
            StopWaiting();
        }

        protected override void Dispose(bool disposing)
        {
            if (disposing) watch.Dispose();
            base.Dispose(disposing);
        }

        private void Watch()
        {
            string pressed = Pads.Poll();
            if (pressed == null) return;
            Choose("", pressed);
        }

        private void Choose(string key, string padButton)
        {
            bool changed = key != hotkey || padButton != button;
            hotkey = key;
            button = padButton;
            StopWaiting();
            EventHandler handler = changed ? ValueChanged : null;
            if (handler != null) handler(this, EventArgs.Empty);
            handler = Taken;
            if (handler != null) handler(this, EventArgs.Empty);
            if (Parent != null) Parent.SelectNextControl(this, true, true, true, true);
        }

        // Every key goes through here first, including Tab, F10 and the Alt combinations.
        protected override bool ProcessCmdKey(ref Message msg, Keys keyData)
        {
            if (!waiting) return base.ProcessCmdKey(ref msg, keyData);
            int vk = (int)(keyData & Keys.KeyCode);
            if (HotkeyText.IsModifier(vk)) return true; // wait for the real key
            bool ctrl = (keyData & Keys.Control) != 0, alt = (keyData & Keys.Alt) != 0, shift = (keyData & Keys.Shift) != 0;
            bool bare = !ctrl && !alt && !shift;
            if (bare && vk == (int)Keys.Escape) // cancel
            {
                StopWaiting();
                if (Parent != null) Parent.SelectNextControl(this, true, true, true, true);
                return true;
            }
            if (bare && (vk == (int)Keys.Back || vk == (int)Keys.Delete)) Choose("", ""); // nothing
            else Choose(HotkeyText.Format(ctrl, alt, shift, vk), "");
            return true;
        }
    }

    /// <summary>A rough picture of the panel as it will look in the headset.</summary>
    internal sealed class PreviewPanel : Panel
    {
        public string TimeText = "21:47";
        public string DateText = "";
        public string AlarmText = "";
        public Color TextColor = Color.White;
        public string FontName = Settings.DefaultFont;
        public int BackgroundOpacity = 60;
        public int Brightness = 100; // of the characters, in percent
        public bool Hidden;

        public PreviewPanel()
        {
            DoubleBuffered = true;
            ResizeRedraw = true;
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            Graphics g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
            Rectangle area = ClientRectangle;
            if (area.Width < 10 || area.Height < 10) return;

            // Scenery: sky above, dashboard below, to judge the colour over light and dark.
            using (var back = new LinearGradientBrush(area, Color.FromArgb(150, 185, 215), Color.FromArgb(30, 35, 45), 90f))
                g.FillRectangle(back, area);

            if (Hidden)
            {
                using (var brush = new SolidBrush(Color.White))
                using (var format = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center })
                    g.DrawString("L'heure est masquée au lancement du jeu", Font, brush, area, format);
                return;
            }

            float unit = area.Height / 150f; // layout designed for a 150-pixel-high preview
            float timeSize = 58f * unit, smallSize = 15f * unit;
            using (Font timeFont = MakeFont(timeSize, FontStyle.Bold))
            using (Font smallFont = MakeFont(smallSize, FontStyle.Regular))
            using (var format = new StringFormat(StringFormat.GenericTypographic) { Alignment = StringAlignment.Center })
            {
                SizeF timeBox = g.MeasureString(TimeText, timeFont, 10000, format);
                float width = timeBox.Width;
                float height = timeSize * 1.05f;
                if (DateText.Length > 0)
                {
                    width = Math.Max(width, g.MeasureString(DateText, smallFont, 10000, format).Width);
                    height += smallSize * 1.5f;
                }
                if (AlarmText.Length > 0)
                {
                    width = Math.Max(width, g.MeasureString(AlarmText, smallFont, 10000, format).Width);
                    height += smallSize * 1.5f;
                }
                width += 26f * unit;
                height += 10f * unit;
                var box = new RectangleF(area.Left + (area.Width - width) / 2f, area.Top + (area.Height - height) / 2f, width, height);

                using (GraphicsPath path = RoundedRect(box, 8f * unit))
                using (var shade = new SolidBrush(Color.FromArgb(BackgroundOpacity * 255 / 100, 11, 14, 18)))
                    g.FillPath(shade, path);

                int lit = Math.Max(0, Math.Min(100, Brightness));
                using (var brush = new SolidBrush(Color.FromArgb(TextColor.R * lit / 100, TextColor.G * lit / 100, TextColor.B * lit / 100)))
                {
                    float y = box.Top + 2f * unit;
                    g.DrawString(TimeText, timeFont, brush, new RectangleF(box.Left, y - timeSize * 0.12f, box.Width, timeSize * 1.4f), format);
                    y += timeSize * 1.05f;
                    if (DateText.Length > 0)
                    {
                        g.DrawString(DateText, smallFont, brush, new RectangleF(box.Left, y, box.Width, smallSize * 1.6f), format);
                        y += smallSize * 1.5f;
                    }
                    if (AlarmText.Length > 0)
                        g.DrawString(AlarmText, smallFont, brush, new RectangleF(box.Left, y, box.Width, smallSize * 1.6f), format);
                }
            }
        }

        private Font MakeFont(float pixels, FontStyle style)
        {
            try
            {
                return new Font(FontName, pixels, style, GraphicsUnit.Pixel);
            }
            catch (ArgumentException)
            {
                return new Font("Segoe UI", pixels, style, GraphicsUnit.Pixel); // family without this style
            }
        }

        private static GraphicsPath RoundedRect(RectangleF r, float radius)
        {
            float d = Math.Min(radius * 2f, Math.Min(r.Width, r.Height));
            var path = new GraphicsPath();
            path.AddArc(r.Left, r.Top, d, d, 180, 90);
            path.AddArc(r.Right - d, r.Top, d, d, 270, 90);
            path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
            path.AddArc(r.Left, r.Bottom - d, d, d, 90, 90);
            path.CloseFigure();
            return path;
        }
    }
}
