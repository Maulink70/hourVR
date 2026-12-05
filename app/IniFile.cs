using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using System.Threading;

namespace HourVR
{
    /// <summary>
    /// The settings file shared with the overlay (UTF-8, "key=value", "[section]").
    /// Same rules as the C++ side: order and unknown keys are preserved.
    /// </summary>
    internal sealed class IniFile
    {
        private sealed class Section
        {
            public string Name;
            public readonly List<KeyValuePair<string, string>> Entries = new List<KeyValuePair<string, string>>();
        }

        private readonly List<Section> sections = new List<Section>();

        public static IniFile Load(string path)
        {
            var ini = new IniFile();
            if (!File.Exists(path)) return ini;
            // The overlay may be saving at the same moment: share the file and retry briefly.
            for (int attempt = 0; ; attempt++)
            {
                try
                {
                    using (var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                    using (var reader = new StreamReader(stream, new UTF8Encoding(false), true))
                    {
                        ini.Parse(reader.ReadToEnd());
                    }
                    return ini;
                }
                catch (IOException)
                {
                    if (attempt >= 5) return ini;
                    Thread.Sleep(40);
                }
            }
        }

        public void Parse(string text)
        {
            sections.Clear();
            string current = "";
            foreach (string raw in text.Split('\n'))
            {
                string line = raw.Trim();
                if (line.Length == 0 || line[0] == ';' || line[0] == '#') continue;
                if (line[0] == '[' && line[line.Length - 1] == ']')
                {
                    current = line.Substring(1, line.Length - 2).Trim().ToLowerInvariant();
                    if (Find(current) == null) sections.Add(new Section { Name = current });
                    continue;
                }
                int eq = line.IndexOf('=');
                if (eq < 0) continue;
                Set(current, line.Substring(0, eq).Trim(), line.Substring(eq + 1).Trim());
            }
        }

        public string Serialize()
        {
            var sb = new StringBuilder();
            foreach (Section s in sections)
            {
                if (sb.Length > 0) sb.Append("\r\n");
                if (s.Name.Length > 0) sb.Append('[').Append(s.Name).Append("]\r\n");
                foreach (var e in s.Entries) sb.Append(e.Key).Append('=').Append(e.Value).Append("\r\n");
            }
            return sb.ToString();
        }

        public void Save(string path)
        {
            string tmp = path + ".tmp" + System.Diagnostics.Process.GetCurrentProcess().Id;
            File.WriteAllText(tmp, Serialize(), new UTF8Encoding(false));
            for (int attempt = 0; ; attempt++)
            {
                try
                {
                    if (File.Exists(path)) File.Replace(tmp, path, null);
                    else File.Move(tmp, path);
                    return;
                }
                catch (IOException)
                {
                    if (attempt >= 5)
                    {
                        try { File.Delete(tmp); } catch (IOException) { }
                        throw;
                    }
                    Thread.Sleep(40);
                }
            }
        }

        private Section Find(string name)
        {
            string n = name.ToLowerInvariant();
            foreach (Section s in sections) if (s.Name == n) return s;
            return null;
        }

        public bool Has(string section, string key)
        {
            Section s = Find(section);
            if (s == null) return false;
            foreach (var e in s.Entries) if (string.Equals(e.Key, key, StringComparison.OrdinalIgnoreCase)) return true;
            return false;
        }

        public string Get(string section, string key, string def)
        {
            Section s = Find(section);
            if (s == null) return def;
            foreach (var e in s.Entries) if (string.Equals(e.Key, key, StringComparison.OrdinalIgnoreCase)) return e.Value;
            return def;
        }

        public void Set(string section, string key, string value)
        {
            Section s = Find(section);
            if (s == null)
            {
                s = new Section { Name = section.ToLowerInvariant() };
                sections.Add(s);
            }
            for (int i = 0; i < s.Entries.Count; i++)
            {
                if (string.Equals(s.Entries[i].Key, key, StringComparison.OrdinalIgnoreCase))
                {
                    s.Entries[i] = new KeyValuePair<string, string>(s.Entries[i].Key, value);
                    return;
                }
            }
            s.Entries.Add(new KeyValuePair<string, string>(key, value));
        }

        public void RemoveSection(string section)
        {
            string n = section.ToLowerInvariant();
            sections.RemoveAll(s => s.Name == n);
        }

        /// <summary>Replaces a section by the one of the same name in another file.</summary>
        public void CopySectionFrom(IniFile other, string section)
        {
            Section source = other.Find(section);
            if (source == null) return;
            RemoveSection(section);
            var copy = new Section { Name = source.Name };
            copy.Entries.AddRange(source.Entries);
            sections.Add(copy);
        }

        public List<string> SectionNames()
        {
            var names = new List<string>();
            foreach (Section s in sections) names.Add(s.Name);
            return names;
        }

        // Typed helpers ---------------------------------------------------------------------------

        public bool GetBool(string section, string key, bool def)
        {
            int v;
            return int.TryParse(Get(section, key, ""), NumberStyles.Integer, CultureInfo.InvariantCulture, out v) ? v != 0 : def;
        }

        public int GetInt(string section, string key, int def, int min, int max)
        {
            int v;
            if (!int.TryParse(Get(section, key, ""), NumberStyles.Integer, CultureInfo.InvariantCulture, out v)) return def;
            return Math.Max(min, Math.Min(max, v));
        }

        public double GetDouble(string section, string key, double def, double min, double max)
        {
            double v;
            string text = Get(section, key, "").Replace(',', '.');
            if (!double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out v)) return def;
            return Math.Max(min, Math.Min(max, v));
        }

        public static string FormatDouble(double v)
        {
            return v.ToString("0.0", CultureInfo.InvariantCulture);
        }
    }
}
