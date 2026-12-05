using System;
using System.Diagnostics;
using System.Linq;
using System.Threading;
using System.Windows.Forms;

namespace HourVR
{
    internal static class Program
    {
        [STAThread]
        private static int Main(string[] args)
        {
            // Started with administrator rights by Installer, only to write one registry value.
            if (args.Contains("--register")) return Installer.RegisterLayerElevated(true);
            if (args.Contains("--unregister")) return Installer.RegisterLayerElevated(false);
            // Used by the automated build: is the overlay really packed inside this exe?
            if (args.Contains("--selftest")) return Installer.SelfTest();

            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            // Double-clicked from the Downloads folder: install (or update the installed copy), then hand over.
            if (!Installer.RunningFromInstallDir)
            {
                FirstRun();
                return 0;
            }

            bool justUpdated = args.Contains("--updated");
            using (var mutex = new Mutex(false, "hourVR-settings-program"))
            {
                bool owned;
                try
                {
                    // After an update the previous program needs a moment to quit.
                    owned = mutex.WaitOne(justUpdated || args.Contains("--installed") ? 8000 : 0);
                }
                catch (AbandonedMutexException)
                {
                    owned = true;
                }
                if (!owned)
                {
                    MessageBox.Show("hourVR est déjà ouvert.", "hourVR", MessageBoxButtons.OK, MessageBoxIcon.Information);
                    return 0;
                }
                try
                {
                    Installer.CleanOldFiles();
                    // Keeps the overlay files in step with this program (after an update, for instance).
                    string error = Installer.ExtractLayer();
                    Application.Run(new MainForm(justUpdated, error));
                }
                finally
                {
                    mutex.ReleaseMutex();
                }
            }
            return 0;
        }

        private static void FirstRun()
        {
            int installed = Installer.InstalledBuild();
            bool complete = installed >= 0 && Installer.IsLayerRegistered();
            if (complete && installed >= BuildInfo.Build)
            {
                // Same or newer version already installed: just open it.
                StartInstalled("");
                return;
            }

            string question = installed < 0
                ? "Installer hourVR sur ce PC ?\r\n\r\n"
                  + "• Le programme est copié dans " + Installer.InstallDir + "\r\n"
                  + "• L'overlay est déclaré à OpenXR : Windows demandera une autorisation, une seule fois\r\n"
                  + "• Un raccourci « hourVR » est créé sur le bureau et dans le menu Démarrer"
                : "Mettre à jour hourVR vers la version " + BuildInfo.Version + " (build " + BuildInfo.Build + ") ?";
            if (MessageBox.Show(question, "hourVR", MessageBoxButtons.YesNo, MessageBoxIcon.Question) != DialogResult.Yes) return;

            string error = Installer.Install();
            if (error != null)
            {
                MessageBox.Show(error, "hourVR", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                if (!System.IO.File.Exists(Installer.InstalledExe)) return;
            }
            StartInstalled("--installed");
        }

        private static void StartInstalled(string arguments)
        {
            try
            {
                Process.Start(new ProcessStartInfo(Installer.InstalledExe, arguments) { UseShellExecute = false, WorkingDirectory = Installer.InstallDir });
            }
            catch (Exception e)
            {
                MessageBox.Show("Impossible d'ouvrir " + Installer.InstalledExe + " : " + e.Message, "hourVR", MessageBoxButtons.OK, MessageBoxIcon.Warning);
            }
        }
    }
}
