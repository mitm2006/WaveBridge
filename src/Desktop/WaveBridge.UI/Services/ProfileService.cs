using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Web.Script.Serialization;
using WaveBridge.UI.Models;

namespace WaveBridge.UI.Services
{
    public class ProfileService
    {
        private readonly string _profilesDirectory;
        private readonly JavaScriptSerializer _json = new JavaScriptSerializer();

        public ProfileService(string profilesDirectory = null)
        {
            if (!string.IsNullOrEmpty(profilesDirectory))
            {
                _profilesDirectory = profilesDirectory;
            }
            else
            {
                string appData = Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData);
                _profilesDirectory = Path.Combine(appData, "WaveBridge", "profiles");
            }
            Directory.CreateDirectory(_profilesDirectory);
            SeedDefaultProfilesIfEmpty();
        }

        private void SeedDefaultProfilesIfEmpty()
        {
            if (Directory.GetFiles(_profilesDirectory, "*.json").Length > 0)
            {
                return;
            }
            string baseDir = AppDomain.CurrentDomain.BaseDirectory;
            string[] candidateDirs = new[]
            {
                Path.Combine(baseDir, "profiles"),
                Path.GetFullPath(Path.Combine(baseDir, "..", "..", "profiles"))
            };
            foreach (string srcDir in candidateDirs)
            {
                if (!Directory.Exists(srcDir)) continue;
                foreach (string file in Directory.GetFiles(srcDir, "*.json"))
                {
                    string dest = Path.Combine(_profilesDirectory, Path.GetFileName(file));
                    if (!File.Exists(dest))
                    {
                        File.Copy(file, dest);
                    }
                }
                break;
            }
        }

        public string ProfilesDirectory
        {
            get { return _profilesDirectory; }
        }

        public List<string> ListProfileNames()
        {
            if (!Directory.Exists(_profilesDirectory))
            {
                return new List<string>();
            }
            return Directory.GetFiles(_profilesDirectory, "*.json")
                            .Select(Path.GetFileNameWithoutExtension)
                            .OrderBy(n => n, StringComparer.OrdinalIgnoreCase)
                            .ToList();
        }

        public string SaveProfile(MixerProfile profile)
        {
            if (profile == null || string.IsNullOrWhiteSpace(profile.profileName))
            {
                throw new ArgumentException("Profile name is required.");
            }
            string safeName = SanitizeFileName(profile.profileName.Trim());
            profile.profileName = safeName;
            string path = Path.Combine(_profilesDirectory, safeName + ".json");
            string json = _json.Serialize(profile);
            File.WriteAllText(path, FormatJson(json));
            return safeName;
        }

        public MixerProfile LoadProfile(string profileName)
        {
            if (string.IsNullOrWhiteSpace(profileName))
            {
                return null;
            }
            string path = Path.Combine(_profilesDirectory, SanitizeFileName(profileName.Trim()) + ".json");
            if (!File.Exists(path))
            {
                return null;
            }
            string content = File.ReadAllText(path);
            var profile = _json.Deserialize<MixerProfile>(content);
            if (profile != null && profile.applications == null)
            {
                profile.applications = new List<ProfileAppEntry>();
            }
            if (profile != null && profile.microphone == null)
            {
                profile.microphone = new ProfileMicEntry { gain = 1.0 };
            }
            return profile;
        }

        public bool DeleteProfile(string profileName)
        {
            if (string.IsNullOrWhiteSpace(profileName))
            {
                return false;
            }
            string path = Path.Combine(_profilesDirectory, SanitizeFileName(profileName.Trim()) + ".json");
            if (!File.Exists(path))
            {
                return false;
            }
            File.Delete(path);
            return true;
        }

        public static bool MatchesExePath(string runningExePath, string profileProcessPath)
        {
            if (string.IsNullOrWhiteSpace(runningExePath) || string.IsNullOrWhiteSpace(profileProcessPath))
            {
                return false;
            }
            return string.Equals(runningExePath.Trim(), profileProcessPath.Trim(), StringComparison.OrdinalIgnoreCase);
        }

        private static string SanitizeFileName(string name)
        {
            foreach (char c in Path.GetInvalidFileNameChars())
            {
                name = name.Replace(c, '_');
            }
            return name;
        }

        private static string FormatJson(string raw)
        {
            var sb = new System.Text.StringBuilder();
            int indent = 0;
            bool inQuotes = false;
            for (int i = 0; i < raw.Length; i++)
            {
                char ch = raw[i];
                if (ch == '"' && (i == 0 || raw[i - 1] != '\\'))
                {
                    inQuotes = !inQuotes;
                    sb.Append(ch);
                }
                else if (!inQuotes && (ch == '{' || ch == '['))
                {
                    sb.Append(ch);
                    sb.AppendLine();
                    indent++;
                    sb.Append(new string(' ', indent * 2));
                }
                else if (!inQuotes && (ch == '}' || ch == ']'))
                {
                    sb.AppendLine();
                    indent = Math.Max(0, indent - 1);
                    sb.Append(new string(' ', indent * 2));
                    sb.Append(ch);
                }
                else if (!inQuotes && ch == ',')
                {
                    sb.Append(ch);
                    sb.AppendLine();
                    sb.Append(new string(' ', indent * 2));
                }
                else if (!inQuotes && ch == ':')
                {
                    sb.Append(": ");
                }
                else
                {
                    sb.Append(ch);
                }
            }
            return sb.ToString();
        }
    }
}
