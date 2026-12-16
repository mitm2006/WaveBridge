using System;
using System.Diagnostics;
using System.IO;
using System.Windows;
using Microsoft.Win32;

namespace WaveBridge.Setup
{
    public partial class App : Application
    {
        private void OnStartup(object sender, StartupEventArgs e)
        {
            if (e.Args.Length > 0 && string.Equals(e.Args[0], "--uninstall", StringComparison.OrdinalIgnoreCase))
            {
                RunUninstall();
                Shutdown();
                return;
            }

            var win = new SetupWindow();
            MainWindow = win;
            win.Show();
        }

        private static void RunUninstall()
        {
            var result = MessageBox.Show(
                "Are you sure you want to uninstall WaveBridge?",
                "WaveBridge Uninstall",
                MessageBoxButton.YesNo,
                MessageBoxImage.Question);

            if (result != MessageBoxResult.Yes)
            {
                return;
            }

            try
            {
                foreach (var proc in Process.GetProcessesByName("WaveBridge.UI"))
                {
                    try { proc.Kill(); proc.WaitForExit(1500); } catch { }
                }
                foreach (var proc in Process.GetProcessesByName("WaveBridge.Engine"))
                {
                    try { proc.Kill(); proc.WaitForExit(1500); } catch { }
                }

                string desktopLnk = Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                    "WaveBridge.lnk");
                if (File.Exists(desktopLnk)) File.Delete(desktopLnk);

                string startMenuDir = Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.Programs),
                    "WaveBridge");
                if (Directory.Exists(startMenuDir)) Directory.Delete(startMenuDir, true);

                string installDir = null;
                using (var key = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Uninstall\WaveBridge"))
                {
                    if (key != null)
                    {
                        installDir = key.GetValue("InstallLocation") as string;
                    }
                }
                Registry.CurrentUser.DeleteSubKeyTree(@"Software\Microsoft\Windows\CurrentVersion\Uninstall\WaveBridge", false);

                if (!string.IsNullOrWhiteSpace(installDir) && Directory.Exists(installDir))
                {
                    // Schedule removal of install folder after this Uninstall.exe process exits.
                    string cmd = string.Format("/c ping -n 2 127.0.0.1 >nul & rmdir /s /q \"{0}\"", installDir);
                    Process.Start(new ProcessStartInfo
                    {
                        FileName = "cmd.exe",
                        Arguments = cmd,
                        CreateNoWindow = true,
                        UseShellExecute = false
                    });
                }

                MessageBox.Show("WaveBridge has been uninstalled.", "WaveBridge Uninstall",
                    MessageBoxButton.OK, MessageBoxImage.Information);
            }
            catch (Exception ex)
            {
                MessageBox.Show("Uninstall failed: " + ex.Message, "WaveBridge Uninstall",
                    MessageBoxButton.OK, MessageBoxImage.Error);
            }
        }
    }
}
