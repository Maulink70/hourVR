using System;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using Microsoft.Win32;

namespace HourVR
{
    /// <summary>
    /// Puts hourVR in C:\ProgramData\hourVR and declares the overlay to OpenXR.
    /// Only the OpenXR declaration (one registry value) needs administrator rights.
    /// </summary>
    internal static class Installer
    {
        public const string LayerDllName = "XR_APILAYER_MAULINK_hourvr.dll";
        public const string LayerJsonName = "XR_APILAYER_MAULINK_hourvr.json";
        private const string ImplicitLayersKey = @"SOFTWARE\Khronos\OpenXR\1\ApiLayers\Implicit";

        public static string InstallDir
        {
            get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData), "hourVR"); }
        }
        public static string InstalledExe { get { return Path.Combine(InstallDir, "hourVR.exe"); } }
        public static string LayerDll { get { return Path.Combine(InstallDir, LayerDllName); } }
        public static string LayerJson { get { return Path.Combine(InstallDir, LayerJsonName); } }
        public static string IniPath { get { return Path.Combine(InstallDir, "hourVR.ini"); } }
        public static string LogPath { get { return Path.Combine(InstallDir, "hourVR.log"); } }
        public static string CurrentExe { get { return Assembly.GetExecutingAssembly().Location; } }

        public static bool RunningFromInstallDir
        {
            get { return SamePath(CurrentExe, InstalledExe); }
        }

        public static bool SamePath(string a, string b)
        {
            return string.Equals(Path.GetFullPath(a), Path.GetFullPath(b), StringComparison.OrdinalIgnoreCase);
        }

        /// <summary>Build number of the installed program, -1 when there is none.</summary>
        public static int InstalledBuild()
        {
            try
            {
                if (!File.Exists(InstalledExe)) return -1;
                return FileVersionInfo.GetVersionInfo(InstalledExe).FilePrivatePart;
            }
            catch (Exception)
            {
                return -1;
            }
        }

        // OpenXR declaration ----------------------------------------------------------------------

        private static RegistryKey OpenMachine()
        {
            return RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64);
        }

        /// <summary>
        /// What OpenXR knows about the overlay. The declaration is one registry value named after the
        /// manifest file: 0 = games load the overlay, anything else = declared but switched off.
        /// </summary>
        public enum LayerState { Absent, Enabled, Disabled }

        public static LayerState GetLayerState()
        {
            try
            {
                using (RegistryKey hklm = OpenMachine())
                using (RegistryKey key = hklm.OpenSubKey(ImplicitLayersKey))
                {
                    if (key == null) return LayerState.Absent;
                    foreach (string name in key.GetValueNames())
                    {
                        if (!SamePath(name, LayerJson)) continue;
                        object value = key.GetValue(name);
                        return value is int && (int)value == 0 ? LayerState.Enabled : LayerState.Disabled;
                    }
                }
            }
            catch (Exception)
            {
            }
            return LayerState.Absent;
        }

        /// <summary>Runs elevated (see Program.Main): writes or removes the registry value.</summary>
        public static int SetLayerElevated(LayerState wanted)
        {
            try
            {
                using (RegistryKey hklm = OpenMachine())
                using (RegistryKey key = hklm.CreateSubKey(ImplicitLayersKey))
                {
                    foreach (string name in key.GetValueNames())
                    {
                        if (SamePath(name, LayerJson)) key.DeleteValue(name, false);
                    }
                    if (wanted != LayerState.Absent) key.SetValue(LayerJson, wanted == LayerState.Enabled ? 0 : 1, RegistryValueKind.DWord);
                }
                return 0;
            }
            catch (Exception)
            {
                return 1;
            }
        }

        /// <summary>
        /// Switches the overlay off for all games without removing anything, or back on.
        /// Returns an error text or null. Takes effect the next time a game starts.
        /// </summary>
        public static string SetLayerEnabled(bool enabled)
        {
            LayerState wanted = enabled ? LayerState.Enabled : LayerState.Disabled;
            if (GetLayerState() == LayerState.Absent) return "hourVR n'est pas installé : clique d'abord sur « Réparer l'installation ».";
            if (GetLayerState() != wanted) RunElevated(enabled ? "--register" : "--disable");
            return GetLayerState() == wanted ? null : "Il faut accepter la demande d'autorisation de Windows : rien n'a été changé.";
        }

        /// <summary>Asks Windows for administrator rights (one confirmation) to change the declaration.</summary>
        private static bool RunElevated(string argument)
        {
            try
            {
                var info = new ProcessStartInfo(CurrentExe, argument) { UseShellExecute = true, Verb = "runas" };
                using (Process p = Process.Start(info))
                {
                    p.WaitForExit();
                    return p.ExitCode == 0;
                }
            }
            catch (Win32Exception)
            {
                return false; // the confirmation was refused
            }
        }

        // Files -----------------------------------------------------------------------------------

        private static byte[] ReadResource(string name)
        {
            using (Stream s = Assembly.GetExecutingAssembly().GetManifestResourceStream(name))
            {
                if (s == null) return null;
                using (var ms = new MemoryStream())
                {
                    s.CopyTo(ms);
                    return ms.ToArray();
                }
            }
        }

        /// <summary>0 when the overlay files are packed inside this program.</summary>
        public static int SelfTest()
        {
            byte[] dll = ReadResource("hourVR.layer.dll");
            byte[] json = ReadResource("hourVR.layer.json");
            if (dll == null || dll.Length < 10000 || dll[0] != 'M' || dll[1] != 'Z') return 2;
            if (json == null || !System.Text.Encoding.UTF8.GetString(json).Contains(LayerDllName)) return 3;
            return BuildInfo.Version.Length > 0 ? 0 : 4;
        }

        private static bool SameContent(string path, byte[] data)
        {
            try
            {
                var info = new FileInfo(path);
                if (!info.Exists || info.Length != data.Length) return false;
                byte[] existing = File.ReadAllBytes(path);
                for (int i = 0; i < data.Length; i++) if (existing[i] != data[i]) return false;
                return true;
            }
            catch (IOException)
            {
                return false;
            }
        }

        /// <summary>
        /// Writes a file even when a running game holds the old one: Windows lets a file in use be
        /// renamed, so the old copy is moved aside and removed at a later start.
        /// </summary>
        private static void ReplaceFile(string path, byte[] data)
        {
            if (SameContent(path, data)) return;
            try
            {
                File.WriteAllBytes(path, data);
            }
            catch (Exception e)
            {
                if (!(e is IOException) && !(e is UnauthorizedAccessException)) throw;
                File.Move(path, path + ".old" + DateTime.Now.Ticks);
                File.WriteAllBytes(path, data);
            }
        }

        /// <summary>Removes the copies left aside by earlier updates.</summary>
        public static void CleanOldFiles()
        {
            try
            {
                if (!Directory.Exists(InstallDir)) return;
                foreach (string file in Directory.GetFiles(InstallDir))
                {
                    string name = Path.GetFileName(file);
                    if (name.Contains(".old") || name.Contains(".tmp") || name.EndsWith(".new.exe", StringComparison.OrdinalIgnoreCase))
                    {
                        try { File.Delete(file); }
                        catch (IOException) { }
                        catch (UnauthorizedAccessException) { }
                    }
                }
            }
            catch (Exception)
            {
            }
        }

        /// <summary>Writes the overlay files carried inside this program. Returns an error text or null.</summary>
        public static string ExtractLayer()
        {
            byte[] dll = ReadResource("hourVR.layer.dll");
            byte[] json = ReadResource("hourVR.layer.json");
            if (dll == null || json == null) return "Ce programme ne contient pas l'overlay (compilation incomplète).";
            try
            {
                Directory.CreateDirectory(InstallDir);
                ReplaceFile(LayerDll, dll);
                ReplaceFile(LayerJson, json);
                return null;
            }
            catch (Exception e)
            {
                return "Impossible d'écrire dans " + InstallDir + " : " + e.Message;
            }
        }

        private static void CreateShortcut(string linkPath)
        {
            // WScript.Shell through late binding: no extra reference needed.
            Type shellType = Type.GetTypeFromProgID("WScript.Shell");
            if (shellType == null) return;
            object shell = Activator.CreateInstance(shellType);
            object link = shellType.InvokeMember("CreateShortcut", BindingFlags.InvokeMethod, null, shell, new object[] { linkPath });
            Type linkType = link.GetType();
            linkType.InvokeMember("TargetPath", BindingFlags.SetProperty, null, link, new object[] { InstalledExe });
            linkType.InvokeMember("WorkingDirectory", BindingFlags.SetProperty, null, link, new object[] { InstallDir });
            linkType.InvokeMember("Description", BindingFlags.SetProperty, null, link, new object[] { "hourVR - l'heure dans les jeux VR" });
            linkType.InvokeMember("Save", BindingFlags.InvokeMethod, null, link, null);
        }

        private static string[] ShortcutPaths()
        {
            return new[]
            {
                Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Programs), "hourVR.lnk"),
                Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "hourVR.lnk"),
            };
        }

        // Install / uninstall ---------------------------------------------------------------------

        /// <summary>Installs or repairs. Returns an error text, or null when everything is in place.</summary>
        public static string Install()
        {
            try
            {
                Directory.CreateDirectory(InstallDir);
                if (!RunningFromInstallDir) ReplaceFile(InstalledExe, File.ReadAllBytes(CurrentExe));
            }
            catch (Exception e)
            {
                return "Impossible de copier le programme dans " + InstallDir + " : " + e.Message;
            }

            string error = ExtractLayer();
            if (error != null) return error;

            try
            {
                if (!File.Exists(IniPath)) Settings.WriteDefaults(IniPath);
            }
            catch (Exception e)
            {
                return "Impossible de créer le fichier de réglages : " + e.Message;
            }

            // An overlay switched off on purpose stays off: installing a newer version must not turn it back on.
            if (GetLayerState() == LayerState.Absent)
            {
                RunElevated("--register");
                if (GetLayerState() == LayerState.Absent)
                    return "L'overlay n'a pas pu être déclaré à OpenXR. Il faut accepter la demande d'autorisation de Windows (une seule fois).";
            }

            try
            {
                foreach (string link in ShortcutPaths()) CreateShortcut(link);
            }
            catch (Exception)
            {
                // A missing shortcut does not prevent anything from working.
            }
            return null;
        }

        /// <summary>Removes the declaration, the shortcuts and the files. Returns an error text or null.</summary>
        public static string Uninstall(bool keepSettings)
        {
            if (GetLayerState() != LayerState.Absent)
            {
                RunElevated("--unregister");
                if (GetLayerState() != LayerState.Absent) return "La désinstallation a besoin de l'autorisation de Windows : rien n'a été retiré.";
            }
            foreach (string link in ShortcutPaths())
            {
                try { File.Delete(link); } catch (Exception) { }
            }
            try
            {
                // A game that is still running keeps the DLL: move it aside, it goes with the folder later.
                foreach (string file in new[] { LayerDll, LayerJson })
                {
                    if (!File.Exists(file)) continue;
                    try { File.Delete(file); }
                    catch (Exception) { File.Move(file, file + ".old" + DateTime.Now.Ticks); }
                }
            }
            catch (Exception)
            {
            }
            // The running program cannot delete itself: a hidden command does it once we have quit. It tries
            // again every second for two minutes, so a message still on screen does not leave the program behind.
            string exe = "\"" + InstalledExe + "\"";
            string wait = "(for /l %i in (1,1,120) do @if exist " + exe + " (del /q " + exe + " >nul 2>&1 & ping -n 2 127.0.0.1 >nul))";
            string temp = " & rmdir /s /q \"" + Path.Combine(Path.GetTempPath(), "hourVR") + "\" >nul 2>&1"; // copy used to read the controllers
            string command = keepSettings
                ? "/c " + wait + " & del /q \"" + LogPath + "\" \"" + Path.Combine(InstallDir, "*.old*") + "\"" + temp
                : "/c " + wait + " & rmdir /s /q \"" + InstallDir + "\"" + temp;
            try
            {
                Process.Start(new ProcessStartInfo("cmd.exe", command)
                {
                    CreateNoWindow = true,
                    UseShellExecute = false,
                    WorkingDirectory = Environment.GetFolderPath(Environment.SpecialFolder.Windows),
                });
            }
            catch (Exception)
            {
            }
            return null;
        }
    }
}
