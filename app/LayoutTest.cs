using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Text;
using System.Windows.Forms;

namespace HourVR
{
    /// <summary>
    /// Automated check of the settings window ("hourVR.exe --layout-test folder"): builds it at several
    /// screen scales, checks that no text is cut, nothing overlaps and nothing leaves the window, and
    /// saves pictures of every tab. Other scales are imitated by enlarging the font by the same factor,
    /// which is what Windows does.
    /// </summary>
    internal static class LayoutTest
    {
        private static readonly int[] Scales = { 100, 125, 150, 175, 200, 250, 300 };
        private static readonly int[] PictureScales = { 100, 150 };

        public static int Run(string folder)
        {
            var report = new StringBuilder();
            int problems = 0;
            try
            {
                Directory.CreateDirectory(folder);
                foreach (int percent in Scales)
                {
                    using (var form = new MainForm(false, null, percent / 100f))
                    {
                        form.StartPosition = FormStartPosition.Manual;
                        form.Location = new Point(0, 0);
                        form.ShowInTaskbar = false;
                        form.ShowEverything();
                        form.Show();
                        Application.DoEvents();

                        var found = new List<string>();
                        for (int i = 0; i < form.Tabs.TabCount; i++)
                        {
                            form.Tabs.SelectedIndex = i;
                            Application.DoEvents();
                            // On a small screen the window scrolls: its content then starts at a negative position.
                            if (i == 0) CheckChildren(form, new Rectangle(form.AutoScrollPosition, form.WantedClientSize), "fenêtre", found);
                            TabPage page = form.Tabs.TabPages[i];
                            CheckChildren(page, page.ClientRectangle, page.Text, found);
                            if (Array.IndexOf(PictureScales, percent) < 0) continue;
                            try
                            {
                                SavePicture(form, Path.Combine(folder, "fenetre_" + percent + "_" + (i + 1) + "_" + page.Text.ToLowerInvariant() + ".png"));
                            }
                            catch (Exception e)
                            {
                                // The pictures are a help for the eye, not part of the verdict.
                                report.AppendLine("  (image " + percent + " % « " + page.Text + " » non enregistrée : " + e.Message + ")");
                            }
                        }
                        report.AppendLine(percent + " % : " + (found.Count == 0 ? "ok" : found.Count + " problem(s)"));
                        foreach (string line in found) report.AppendLine("  " + line);
                        problems += found.Count;
                        form.Close();
                    }
                }
            }
            catch (Exception e)
            {
                report.AppendLine(e.ToString());
                problems++;
            }
            // The backup of the profiles, on made-up settings: saved, read back, restored.
            string backup;
            try
            {
                backup = Backup.SelfTest();
            }
            catch (Exception e)
            {
                backup = e.Message;
            }
            report.AppendLine("sauvegarde des profils : " + (backup ?? "ok"));
            if (backup != null) problems++;
            report.AppendLine(problems == 0 ? "layout: ok" : "layout: " + problems + " problem(s)");
            try
            {
                File.WriteAllText(Path.Combine(folder, "layout.txt"), report.ToString());
            }
            catch (Exception)
            {
            }
            return problems == 0 ? 0 : 1;
        }

        private static string Name(Control c)
        {
            string text = c.Text ?? "";
            if (text.Length > 30) text = text.Substring(0, 30) + "…";
            return c.GetType().Name + " « " + text + " » " + c.Bounds;
        }

        private static void CheckChildren(Control parent, Rectangle inside, string where, List<string> found)
        {
            var shown = new List<Control>();
            foreach (Control c in parent.Controls) if (c.Visible) shown.Add(c);

            foreach (Control c in shown)
            {
                if (!inside.Contains(c.Bounds)) found.Add(where + " : sort du cadre " + inside.Size + " : " + Name(c));
                string cut = TextCut(c);
                if (cut != null) found.Add(where + " : texte coupé (" + cut + ") : " + Name(c));
            }
            for (int i = 0; i < shown.Count; i++)
                for (int j = i + 1; j < shown.Count; j++)
                    if (shown[i].Bounds.IntersectsWith(shown[j].Bounds))
                        found.Add(where + " : se chevauchent : " + Name(shown[i]) + " et " + Name(shown[j]));
        }

        /// <summary>Null when the text of the control fits in it, else what is missing.</summary>
        private static string TextCut(Control c)
        {
            string text = c.Text ?? "";
            if (text.Length == 0) return null;
            Size need;
            Size room = c.ClientSize;
            if (c is Label)
            {
                var label = (Label)c;
                if (label.AutoSize || label.AutoEllipsis) return null; // sized by its text, or shortened on purpose
                need = TextRenderer.MeasureText(text, c.Font, new Size(room.Width, 100000), TextFormatFlags.WordBreak);
            }
            else if (c is CheckBox)
            {
                if (((CheckBox)c).AutoSize) return null;
                need = TextRenderer.MeasureText(text, c.Font);
                need.Width += need.Height + 4; // the box itself
            }
            else if (c is Button)
            {
                need = TextRenderer.MeasureText(text, c.Font);
                need.Width += 6;
                need.Height += 4;
            }
            else if (c is KeyOrButtonBox)
            {
                // The longest of its own texts; the name of a controller may be cut, the box then shows its start.
                need = TextRenderer.MeasureText("Appuie sur une touche ou un bouton…", c.Font);
                need.Width += 6;
            }
            else
            {
                return null;
            }
            if (need.Width <= room.Width && need.Height <= room.Height) return null;
            return "il faut " + need.Width + "x" + need.Height + ", il y a " + room.Width + "x" + room.Height;
        }

        private static void SavePicture(MainForm form, string path)
        {
            Size size = form.WantedClientSize;
            using (var picture = new Bitmap(size.Width, size.Height))
            {
                if (Type.GetType("Mono.Runtime") != null)
                {
                    // Mono (used to preview on Linux) cannot draw a window into a picture.
                    using (Graphics g = Graphics.FromImage(picture))
                        g.CopyFromScreen(form.PointToScreen(Point.Empty), Point.Empty, size);
                }
                else
                {
                    // Part by part: this also works when the window is larger than the screen.
                    using (Graphics g = Graphics.FromImage(picture)) g.Clear(form.BackColor);
                    Point scrolled = form.AutoScrollPosition;
                    foreach (Control c in form.Controls)
                    {
                        if (!c.Visible) continue;
                        Rectangle place = c.Bounds;
                        place.Offset(-scrolled.X, -scrolled.Y);
                        c.DrawToBitmap(picture, place);
                    }
                }
                picture.Save(path, ImageFormat.Png);
            }
        }
    }
}
