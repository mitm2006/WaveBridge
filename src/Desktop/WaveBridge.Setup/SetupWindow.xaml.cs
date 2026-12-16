using System;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Threading.Tasks;
using System.Windows;
using Microsoft.Win32;

namespace WaveBridge.Setup
{
    public partial class SetupWindow : Window
    {
        private bool _installed;
        private string _installedExePath;

        public SetupWindow()
        {
            InitializeComponent();
            string localPrograms = Path.Combine(
                Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                "Programs",
                "WaveBridge");
            InstallPathBox.Text = localPrograms;
        }

        private void OnBrowseClick(object sender, RoutedEventArgs e)
        {
            using (var dlg = new System.Windows.Forms.FolderBrowserDialog())
            {
                dlg.Description = "Choose WaveBridge installation folder";
                dlg.SelectedPath = InstallPathBox.Text;
                if (dlg.ShowDialog() == System.Windows.Forms.DialogResult.OK)
                {
                    InstallPathBox.Text = Path.Combine(dlg.SelectedPath, "WaveBridge");
                }
            }
        }

        private void OnCancelClick(object sender, RoutedEventArgs e)
        {
            Close();
        }

        private async void OnInstallClick(object sender, RoutedEventArgs e)
        {
            if (_installed)
            {
                if (LaunchAfterInstallCheck.IsChecked == true && !string.IsNullOrEmpty(_installedExePath) && File.Exists(_installedExePath))
                {
                    Process.Start(new ProcessStartInfo
                    {
                        FileName = _installedExePath,
                        WorkingDirectory = Path.GetDirectoryName(_installedExePath)
                    });
                }
                Close();
                return;
            }

            string targetDir = (InstallPathBox.Text ?? string.Empty).Trim();
            if (string.IsNullOrEmpty(targetDir))
            {
                MessageBox.Show("Please enter a valid installation directory.", "WaveBridge Setup",
                    MessageBoxButton.OK, MessageBoxImage.Warning);
                return;
            }

            bool createDesktop = DesktopShortcutCheck.IsChecked == true;
            bool createStartMenu = StartMenuShortcutCheck.IsChecked == true;

            InstallButton.IsEnabled = false;
            BrowseButton.IsEnabled = false;
            InstallPathBox.IsEnabled = false;
            CancelButton.IsEnabled = false;
            StatusText.Text = "Preparing installation...";
            InstallProgress.Value = 15;

            try
            {
                await Task.Run(() => PerformInstall(targetDir, createDesktop, createStartMenu));

                InstallProgress.Value = 100;
                StatusText.Text = "WaveBridge was installed successfully!";
                _installed = true;
                _installedExePath = Path.Combine(targetDir, "WaveBridge.UI.exe");
                InstallButton.Content = "Finish";
                InstallButton.IsEnabled = true;
                CancelButton.Visibility = Visibility.Collapsed;
            }
            catch (Exception ex)
            {
                StatusText.Text = "Installation failed: " + ex.Message;
                InstallProgress.Value = 0;
                InstallButton.IsEnabled = true;
                BrowseButton.IsEnabled = true;
                InstallPathBox.IsEnabled = true;
                CancelButton.IsEnabled = true;
                MessageBox.Show("Installation failed:\n" + ex.Message, "WaveBridge Setup",
                    MessageBoxButton.OK, MessageBoxImage.Error);
            }
        }

        private void PerformInstall(string targetDir, bool createDesktop, bool createStartMenu)
        {
            // Stop any running instance so binaries can be updated cleanly.
            foreach (var proc in Process.GetProcessesByName("WaveBridge.UI"))
            {
                try { proc.Kill(); proc.WaitForExit(1500); } catch { }
            }
            foreach (var proc in Process.GetProcessesByName("WaveBridge.Engine"))
            {
                try { proc.Kill(); proc.WaitForExit(1500); } catch { }
            }

            Directory.CreateDirectory(targetDir);

            Dispatcher.Invoke(() =>
            {
                StatusText.Text = "Extracting WaveBridge files...";
                InstallProgress.Value = 45;
            });

            var asm = Assembly.GetExecutingAssembly();
            using (Stream payload = asm.GetManifestResourceStream("WaveBridgePayload.zip"))
            {
                if (payload == null)
                {
                    throw new InvalidOperationException("Embedded WaveBridgePayload.zip resource is missing.");
                }
                using (var archive = new ZipArchive(payload, ZipArchiveMode.Read))
                {
                    foreach (var entry in archive.Entries)
                    {
                        string destPath = Path.GetFullPath(Path.Combine(targetDir, entry.FullName));
                        if (!destPath.StartsWith(Path.GetFullPath(targetDir), StringComparison.OrdinalIgnoreCase))
                        {
                            continue;
                        }
                        if (string.IsNullOrEmpty(entry.Name))
                        {
                            Directory.CreateDirectory(destPath);
                            continue;
                        }
                        Directory.CreateDirectory(Path.GetDirectoryName(destPath));
                        entry.ExtractToFile(destPath, true);
                    }
                }
            }

            Dispatcher.Invoke(() =>
            {
                StatusText.Text = "Creating shortcuts and registering uninstaller...";
                InstallProgress.Value = 80;
            });

            string mainExe = Path.Combine(targetDir, "WaveBridge.UI.exe");
            string uninstallExe = Path.Combine(targetDir, "Uninstall.exe");
            string selfExe = Assembly.GetExecutingAssembly().Location;
            if (!string.IsNullOrEmpty(selfExe) && File.Exists(selfExe) &&
                !string.Equals(Path.GetFullPath(selfExe), Path.GetFullPath(uninstallExe), StringComparison.OrdinalIgnoreCase))
            {
                File.Copy(selfExe, uninstallExe, true);
            }

            if (createDesktop)
            {
                string desktopLnk = Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory),
                    "WaveBridge.lnk");
                CreateShortcut(desktopLnk, mainExe, targetDir, string.Empty, "WaveBridge Virtual Audio Mixer");
            }

            if (createStartMenu)
            {
                string startMenuDir = Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.Programs),
                    "WaveBridge");
                Directory.CreateDirectory(startMenuDir);
                CreateShortcut(Path.Combine(startMenuDir, "WaveBridge.lnk"), mainExe, targetDir, string.Empty, "WaveBridge Virtual Audio Mixer");
                CreateShortcut(Path.Combine(startMenuDir, "Uninstall WaveBridge.lnk"), uninstallExe, targetDir, "--uninstall", "Uninstall WaveBridge");
            }

            RegisterUninstallEntry(targetDir, mainExe, uninstallExe);
        }

        private static void CreateShortcut(string lnkPath, string targetPath, string workingDir, string args, string description)
        {
            Type shellType = Type.GetTypeFromProgID("WScript.Shell");
            if (shellType == null) return;
            object shell = Activator.CreateInstance(shellType);
            object shortcut = shellType.InvokeMember("CreateShortcut", BindingFlags.InvokeMethod, null, shell, new object[] { lnkPath });
            Type scType = shortcut.GetType();
            scType.InvokeMember("TargetPath", BindingFlags.SetProperty, null, shortcut, new object[] { targetPath });
            scType.InvokeMember("WorkingDirectory", BindingFlags.SetProperty, null, shortcut, new object[] { workingDir });
            if (!string.IsNullOrEmpty(args))
            {
                scType.InvokeMember("Arguments", BindingFlags.SetProperty, null, shortcut, new object[] { args });
            }
            scType.InvokeMember("Description", BindingFlags.SetProperty, null, shortcut, new object[] { description });
            scType.InvokeMember("IconLocation", BindingFlags.SetProperty, null, shortcut, new object[] { targetPath + ",0" });
            scType.InvokeMember("Save", BindingFlags.InvokeMethod, null, shortcut, null);
        }

        private static void RegisterUninstallEntry(string installDir, string mainExe, string uninstallExe)
        {
            using (var key = Registry.CurrentUser.CreateSubKey(@"Software\Microsoft\Windows\CurrentVersion\Uninstall\WaveBridge"))
            {
                if (key == null) return;
                key.SetValue("DisplayName", "WaveBridge");
                key.SetValue("DisplayVersion", "0.1.0");
                key.SetValue("Publisher", "Mit Mhatre");
                key.SetValue("DisplayIcon", mainExe);
                key.SetValue("InstallLocation", installDir);
                key.SetValue("UninstallString", "\"" + uninstallExe + "\" --uninstall");
                key.SetValue("NoModify", 1, RegistryValueKind.DWord);
                key.SetValue("NoRepair", 1, RegistryValueKind.DWord);
            }
        }
    }
}
