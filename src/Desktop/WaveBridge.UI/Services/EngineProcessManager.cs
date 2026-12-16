using System;
using System.Diagnostics;
using System.IO;

namespace WaveBridge.UI.Services
{
    public class EngineProcessManager : IDisposable
    {
        private Process _process;
        public string PipeName { get; private set; }

        public bool IsRunning
        {
            get { return _process != null && !_process.HasExited; }
        }

        public string FindEngineExecutable()
        {
            string baseDir = AppDomain.CurrentDomain.BaseDirectory;
            string[] candidates = new[]
            {
                Path.Combine(baseDir, "WaveBridge.Engine.exe"),
                Path.GetFullPath(Path.Combine(baseDir, "..", "WaveBridge.Engine.exe")),
                Path.GetFullPath(Path.Combine(baseDir, "..", "..", "build", "WaveBridge.Engine.exe")),
                Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "build", "WaveBridge.Engine.exe"))
            };

            foreach (string path in candidates)
            {
                if (File.Exists(path))
                {
                    return path;
                }
            }
            return null;
        }

        public bool StartEngine()
        {
            if (IsRunning)
            {
                return true;
            }

            string exePath = FindEngineExecutable();
            if (string.IsNullOrEmpty(exePath))
            {
                return false;
            }

            PipeName = "WaveBridge_IPC_" + Process.GetCurrentProcess().Id;
            var psi = new ProcessStartInfo
            {
                FileName = exePath,
                Arguments = "--pipe " + PipeName,
                UseShellExecute = false,
                CreateNoWindow = true,
                WorkingDirectory = Path.GetDirectoryName(exePath)
            };

            _process = Process.Start(psi);
            return _process != null;
        }

        public void StopEngine()
        {
            if (_process == null)
            {
                return;
            }
            try
            {
                if (!_process.HasExited)
                {
                    if (!_process.WaitForExit(1500))
                    {
                        _process.Kill();
                    }
                }
            }
            catch
            {
            }
            finally
            {
                _process.Dispose();
                _process = null;
            }
        }

        public void Dispose()
        {
            StopEngine();
        }
    }
}
