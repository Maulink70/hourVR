using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Net;
using System.Security.Cryptography;
using System.Text;

namespace HourVR
{
    /// <summary>A build published on GitHub.</summary>
    internal sealed class UpdateInfo
    {
        public string Version = "";
        public string Name = ""; // as shown to the player
        public int Build;
        public string Sha256 = "";
        public string BaseUrl = "";
        public bool Test;

        public string Label
        {
            // The name as published ("1.0 (build 01)", "1.0-test (build 19)"); "Build" only says which one is newer.
            get { return Name.Length > 0 ? Name : Version + " (build " + Build.ToString(CultureInfo.InvariantCulture) + ")"; }
        }
    }

    /// <summary>
    /// Updates from GitHub. A normal version is a release of the project; a test version is not shown
    /// there: it sits on a branch of its own, read file by file. Both carry "hourVR.exe" and a small
    /// "version.txt" (version, build number, SHA-256 of the exe).
    /// </summary>
    internal static class Updater
    {
        public const string ProjectUrl = "https://github.com/Maulink70/hourVR";
        private const string StableUrl = ProjectUrl + "/releases/latest/download/";
        private const string TestUrl = "https://raw.githubusercontent.com/Maulink70/hourVR/versions-test/";

        // Files read from a branch are kept a few minutes by GitHub's servers; a changing address asks for the current one.
        private static string Fresh(string url)
        {
            return url.StartsWith(TestUrl, StringComparison.Ordinal) ? url + "?t=" + DateTime.UtcNow.Ticks.ToString(CultureInfo.InvariantCulture) : url;
        }

        private static WebClient NewClient()
        {
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            var client = new WebClient();
            client.Headers[HttpRequestHeader.UserAgent] = "hourVR-updater";
            client.Headers[HttpRequestHeader.CacheControl] = "no-cache";
            return client;
        }

        public static UpdateInfo ParseVersionFile(string text, string baseUrl, bool test)
        {
            var info = new UpdateInfo { BaseUrl = baseUrl, Test = test };
            foreach (string raw in text.Split('\n'))
            {
                string line = raw.Trim();
                int eq = line.IndexOf('=');
                if (eq <= 0) continue;
                string key = line.Substring(0, eq).Trim().ToLowerInvariant();
                string value = line.Substring(eq + 1).Trim();
                if (key == "version") info.Version = value;
                else if (key == "build") int.TryParse(value, NumberStyles.Integer, CultureInfo.InvariantCulture, out info.Build);
                else if (key == "sha256") info.Sha256 = value.ToLowerInvariant();
                else if (key == "nom") info.Name = value;
            }
            return info.Build > 0 && info.Sha256.Length == 64 ? info : null;
        }

        private static UpdateInfo Fetch(string baseUrl, bool test)
        {
            try
            {
                using (WebClient client = NewClient())
                {
                    string text = client.DownloadString(Fresh(baseUrl + "version.txt"));
                    return ParseVersionFile(text, baseUrl, test);
                }
            }
            catch (WebException e)
            {
                // No release published on this channel yet: not an error.
                var response = e.Response as HttpWebResponse;
                if (response != null && response.StatusCode == HttpStatusCode.NotFound) return null;
                throw;
            }
        }

        /// <summary>
        /// The newest build that is newer than this program, or null when up to date.
        /// Throws WebException when GitHub cannot be reached.
        /// </summary>
        public static UpdateInfo Check(bool includeTestBuilds)
        {
            UpdateInfo best = Fetch(StableUrl, false);
            if (includeTestBuilds)
            {
                UpdateInfo test = Fetch(TestUrl, true);
                if (test != null && (best == null || test.Build > best.Build)) best = test;
            }
            return best != null && best.Build > CurrentBuild() ? best : null;
        }

        // The automated tests pretend to be an older build to exercise a real update.
        private static bool TestMode { get { return Environment.GetEnvironmentVariable("HOURVR_TEST") == "1"; } }

        private static int CurrentBuild()
        {
            int build;
            string forced = Environment.GetEnvironmentVariable("HOURVR_TEST_BUILD");
            return TestMode && int.TryParse(forced, out build) ? build : BuildInfo.Build;
        }

        public static string Sha256Of(string path)
        {
            using (SHA256 sha = SHA256.Create())
            using (FileStream stream = File.OpenRead(path))
            {
                var sb = new StringBuilder();
                foreach (byte b in sha.ComputeHash(stream)) sb.Append(b.ToString("x2", CultureInfo.InvariantCulture));
                return sb.ToString();
            }
        }

        /// <summary>
        /// Downloads the new program, checks it, swaps it with the running one and starts it.
        /// Returns an error text, or null when the new program has been started (the caller then quits).
        /// </summary>
        public static string Apply(UpdateInfo update)
        {
            string dir = Installer.InstallDir;
            string fresh = Path.Combine(dir, "hourVR.new.exe");
            try
            {
                Directory.CreateDirectory(dir);
                using (WebClient client = NewClient()) client.DownloadFile(Fresh(update.BaseUrl + "hourVR.exe"), fresh);
            }
            catch (Exception e)
            {
                return "Le téléchargement a échoué : " + e.Message;
            }

            try
            {
                if (Sha256Of(fresh) != update.Sha256)
                {
                    File.Delete(fresh);
                    return "Le fichier téléchargé ne correspond pas à la version annoncée. Rien n'a été changé ; réessaie plus tard.";
                }
                // A running program cannot be overwritten, but it can be renamed.
                string target = Installer.InstalledExe;
                string aside = target + ".old" + DateTime.Now.Ticks;
                bool moved = File.Exists(target);
                if (moved) File.Move(target, aside);
                try
                {
                    File.Move(fresh, target);
                }
                catch (Exception)
                {
                    if (moved) File.Move(aside, target); // put the current program back
                    throw;
                }
                Process.Start(new ProcessStartInfo(target, TestMode ? "--selftest" : "--updated") { UseShellExecute = false, WorkingDirectory = dir });
                return null;
            }
            catch (Exception e)
            {
                return "La mise à jour n'a pas pu être installée : " + e.Message;
            }
        }
    }
}
