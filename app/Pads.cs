using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace HourVR
{
    /// <summary>
    /// Reads the game controllers (steering wheel, throttle...) to let the player choose a button by
    /// pressing it. The reading itself is done by the overlay file packed inside this program, so the
    /// program and the overlay name the controllers the same way.
    /// </summary>
    internal static class Pads
    {
        [DllImport("kernel32", SetLastError = true, CharSet = CharSet.Unicode)]
        private static extern IntPtr LoadLibraryW(string path);

        [DllImport("kernel32", CharSet = CharSet.Ansi, ExactSpelling = true)]
        private static extern IntPtr GetProcAddress(IntPtr module, string name);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int BeginFn();

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate int PollFn(byte[] device, int deviceSize, byte[] name, int nameSize, out int button);

        [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
        private delegate void StopFn();

        private static bool tried;
        private static BeginFn begin;
        private static PollFn poll;
        private static StopFn stop;

        private static bool Load()
        {
            if (tried) return begin != null;
            tried = true;
            try
            {
                // A copy of its own: the installed overlay file must stay free to be replaced by an update.
                string folder = Path.Combine(Path.GetTempPath(), "hourVR");
                string path = Path.Combine(folder, "manettes-" + BuildInfo.Build + ".dll");
                byte[] dll;
                using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream("hourVR.layer.dll"))
                {
                    if (s == null) return false;
                    using (var ms = new MemoryStream())
                    {
                        s.CopyTo(ms);
                        dll = ms.ToArray();
                    }
                }
                Directory.CreateDirectory(folder);
                foreach (string old in Directory.GetFiles(folder, "manettes-*.dll"))
                {
                    if (string.Equals(old, path, StringComparison.OrdinalIgnoreCase)) continue;
                    try { File.Delete(old); } catch (Exception) { } // left by an earlier version
                }
                try
                {
                    if (!File.Exists(path) || new FileInfo(path).Length != dll.Length) File.WriteAllBytes(path, dll);
                }
                catch (IOException)
                {
                    if (!File.Exists(path)) return false; // in use by another window of the program: the same file
                }
                IntPtr module = LoadLibraryW(path);
                if (module == IntPtr.Zero) return false;
                IntPtr b = GetProcAddress(module, "hourvr_pads_learn_begin");
                IntPtr p = GetProcAddress(module, "hourvr_pads_learn_poll");
                IntPtr e = GetProcAddress(module, "hourvr_pads_stop");
                if (b == IntPtr.Zero || p == IntPtr.Zero || e == IntPtr.Zero) return false;
                poll = (PollFn)Marshal.GetDelegateForFunctionPointer(p, typeof(PollFn));
                stop = (StopFn)Marshal.GetDelegateForFunctionPointer(e, typeof(StopFn));
                begin = (BeginFn)Marshal.GetDelegateForFunctionPointer(b, typeof(BeginFn));
                return true;
            }
            catch (Exception)
            {
                begin = null;
                return false;
            }
        }

        /// <summary>Starts waiting for a button. Returns the number of controllers found, -1 when they cannot be read.</summary>
        public static int Begin()
        {
            try
            {
                return Load() ? begin() : -1;
            }
            catch (Exception)
            {
                return -1;
            }
        }

        /// <summary>The first button newly pressed since Begin, as written in the settings file ("device|number|name").</summary>
        public static string Poll()
        {
            if (begin == null) return null;
            try
            {
                var device = new byte[256];
                var name = new byte[512];
                int button;
                if (poll(device, device.Length, name, name.Length, out button) == 0) return null;
                string id = Text(device), label = Text(name).Replace('|', ' ').Trim();
                return id.Length == 0 || button < 0 ? null : id + "|" + button.ToString(System.Globalization.CultureInfo.InvariantCulture) + "|" + label;
            }
            catch (Exception)
            {
                return null;
            }
        }

        public static void Stop()
        {
            if (begin == null) return;
            try { stop(); } catch (Exception) { }
        }

        private static string Text(byte[] utf8)
        {
            int length = Array.IndexOf(utf8, (byte)0);
            return Encoding.UTF8.GetString(utf8, 0, length < 0 ? utf8.Length : length);
        }
    }
}
