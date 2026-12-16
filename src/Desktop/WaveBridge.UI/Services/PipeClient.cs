using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using Microsoft.Win32.SafeHandles;

namespace WaveBridge.UI.Services
{
    public class PipeClient : IDisposable
    {
        private const uint GenericRead = 0x80000000;
        private const uint GenericWrite = 0x40000000;
        private const uint OpenExisting = 3;
        private const uint FileFlagOverlapped = 0x40000000;
        private const int ErrorFileNotFound = 2;
        private const int ErrorPipeBusy = 231;

        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern SafePipeHandle CreateFileW(
            string lpFileName,
            uint dwDesiredAccess,
            uint dwShareMode,
            IntPtr lpSecurityAttributes,
            uint dwCreationDisposition,
            uint dwFlagsAndAttributes,
            IntPtr hTemplateFile);

        private NamedPipeClientStream _pipe;
        private readonly SemaphoreSlim _sendLock = new SemaphoreSlim(1, 1);
        private CancellationTokenSource _cts;
        private Task _readTask;
        private readonly JavaScriptSerializer _json = new JavaScriptSerializer { MaxJsonLength = 10485760 };

        public event Action<Dictionary<string, object>> MessageReceived;
        public event Action Disconnected;

        public bool IsConnected
        {
            get { return _pipe != null && _pipe.IsConnected; }
        }

        public async Task ConnectAsync(string pipeName, int timeoutMs = 5000)
        {
            Disconnect();
            _cts = new CancellationTokenSource();
            string fullPath = pipeName.StartsWith(@"\\.\pipe\", StringComparison.OrdinalIgnoreCase)
                ? pipeName
                : @"\\.\pipe\" + pipeName;

            int deadline = Environment.TickCount + timeoutMs;
            SafePipeHandle handle = null;
            int lastErr = 0;

            while (true)
            {
                _cts.Token.ThrowIfCancellationRequested();
                handle = CreateFileW(
                    fullPath,
                    GenericRead | GenericWrite,
                    0,
                    IntPtr.Zero,
                    OpenExisting,
                    FileFlagOverlapped,
                    IntPtr.Zero);

                if (handle != null && !handle.IsInvalid)
                {
                    break;
                }

                lastErr = Marshal.GetLastWin32Error();
                if (handle != null)
                {
                    handle.Dispose();
                    handle = null;
                }

                if ((lastErr != ErrorFileNotFound && lastErr != ErrorPipeBusy) ||
                    Environment.TickCount - deadline >= 0)
                {
                    throw new TimeoutException(string.Format("Failed to connect to named pipe '{0}' (Win32 error {1}).", fullPath, lastErr));
                }

                await Task.Delay(25, _cts.Token).ConfigureAwait(false);
            }

            _pipe = new NamedPipeClientStream(PipeDirection.InOut, true, true, handle);
            _readTask = Task.Run(() => ReadLoopAsync(_cts.Token));
        }

        public async Task SendAsync(Dictionary<string, object> payload)
        {
            if (_pipe == null || !_pipe.IsConnected)
            {
                return;
            }

            string text = _json.Serialize(payload);
            byte[] body = Encoding.UTF8.GetBytes(text);
            byte[] lenBytes = BitConverter.GetBytes(body.Length);

            await _sendLock.WaitAsync().ConfigureAwait(false);
            try
            {
                if (_pipe == null || !_pipe.IsConnected)
                {
                    return;
                }
                await _pipe.WriteAsync(lenBytes, 0, 4).ConfigureAwait(false);
                await _pipe.WriteAsync(body, 0, body.Length).ConfigureAwait(false);
                await _pipe.FlushAsync().ConfigureAwait(false);
            }
            catch
            {
                // Read loop handles disconnect cleanup.
            }
            finally
            {
                _sendLock.Release();
            }
        }

        private async Task ReadLoopAsync(CancellationToken ct)
        {
            byte[] lenBuf = new byte[4];
            try
            {
                while (!ct.IsCancellationRequested && _pipe != null && _pipe.IsConnected)
                {
                    if (!await ReadExactAsync(_pipe, lenBuf, 4, ct).ConfigureAwait(false))
                    {
                        break;
                    }
                    int len = BitConverter.ToInt32(lenBuf, 0);
                    if (len <= 0 || len > 4 * 1024 * 1024)
                    {
                        break;
                    }
                    byte[] body = new byte[len];
                    if (!await ReadExactAsync(_pipe, body, len, ct).ConfigureAwait(false))
                    {
                        break;
                    }
                    string text = Encoding.UTF8.GetString(body);
                    var dict = _json.Deserialize<Dictionary<string, object>>(text);
                    if (dict != null && MessageReceived != null)
                    {
                        MessageReceived(dict);
                    }
                }
            }
            catch
            {
                // Pipe closed or cancelled
            }
            finally
            {
                if (Disconnected != null)
                {
                    Disconnected();
                }
            }
        }

        private static async Task<bool> ReadExactAsync(Stream stream, byte[] buffer, int count, CancellationToken ct)
        {
            int offset = 0;
            while (offset < count)
            {
                int read = await stream.ReadAsync(buffer, offset, count - offset, ct).ConfigureAwait(false);
                if (read == 0)
                {
                    return false;
                }
                offset += read;
            }
            return true;
        }

        public void Disconnect()
        {
            if (_cts != null)
            {
                _cts.Cancel();
                _cts.Dispose();
                _cts = null;
            }
            if (_pipe != null)
            {
                try { _pipe.Dispose(); } catch { }
                _pipe = null;
            }
        }

        public void Dispose()
        {
            Disconnect();
            _sendLock.Dispose();
        }
    }
}
