using System;
using System.Collections;
using System.Collections.Generic;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading.Tasks;
using System.Web.Script.Serialization;
using System.Windows.Threading;
using WaveBridge.UI.Models;
using WaveBridge.UI.Services;
using WaveBridge.UI.ViewModels;

namespace WaveBridge.UI.Tests
{
    internal static class Program
    {
        private static int _passed;
        private static int _failed;

        private static void Assert(bool condition, string message)
        {
            if (!condition)
            {
                throw new Exception("Assertion failed: " + message);
            }
        }

        private static void RunTest(string name, Action test)
        {
            try
            {
                test();
                Console.WriteLine("[PASS] " + name);
                _passed++;
            }
            catch (Exception ex)
            {
                Console.Error.WriteLine("[FAIL] " + name + ": " + ex.GetBaseException().GetType().Name + ": " + ex.GetBaseException().Message);
                Console.Error.WriteLine(ex.GetBaseException().StackTrace);
                _failed++;
            }
        }

        private static void TestProfileRoundTrip()
        {
            string tempDir = Path.Combine(Path.GetTempPath(), "WaveBridge_ProfileTests_" + Guid.NewGuid().ToString("N"));
            try
            {
                var svc = new ProfileService(tempDir);
                var profile = new MixerProfile
                {
                    profileName = "Gaming",
                    masterVolume = 0.85,
                    masterMute = false,
                    sampleRate = 48000,
                    virtualOutputDeviceId = "{virt-id}",
                    monitoringEnabled = true,
                    monitorDeviceId = "{mon-id}",
                    monitorVolume = 0.75,
                    microphone = new ProfileMicEntry
                    {
                        deviceId = "{mic-id}",
                        gain = 1.25,
                        muted = false,
                        enabled = true
                    },
                    applications = new List<ProfileAppEntry>
                    {
                        new ProfileAppEntry
                        {
                            processPath = @"C:\Program Files\Google\Chrome\Application\chrome.exe",
                            volume = 0.7,
                            muted = false,
                            enabled = true
                        }
                    }
                };

                string saved = svc.SaveProfile(profile);
                Assert(saved == "Gaming", "Expected saved name Gaming");
                Assert(svc.ListProfileNames().Contains("Gaming"), "Profile should appear in list");

                var loaded = svc.LoadProfile("Gaming");
                Assert(loaded != null, "Loaded profile must not be null");
                Assert(Math.Abs(loaded.masterVolume - 0.85) < 1e-6, "MasterVolume mismatch");
                Assert(loaded.sampleRate == 48000, "SampleRate mismatch");
                Assert(loaded.monitoringEnabled, "MonitoringEnabled mismatch");
                Assert(loaded.applications.Count == 1, "Applications count mismatch");
                Assert(ProfileService.MatchesExePath(
                    @"c:\program files\google\chrome\application\CHROME.EXE",
                    loaded.applications[0].processPath), "Exe path matching must be case-insensitive");

                Assert(svc.DeleteProfile("Gaming"), "DeleteProfile should return true");
                Assert(!svc.ListProfileNames().Contains("Gaming"), "Deleted profile should not remain");
            }
            finally
            {
                if (Directory.Exists(tempDir))
                {
                    Directory.Delete(tempDir, true);
                }
            }
        }

        private static void TestViewModelStateAndProfileBuild()
        {
            string tempDir = Path.Combine(Path.GetTempPath(), "WaveBridge_VmTests_" + Guid.NewGuid().ToString("N"));
            try
            {
                var svc = new ProfileService(tempDir);
                using (var vm = new MainViewModel(Dispatcher.CurrentDispatcher, svc))
                {
                    Assert(vm.SampleRates.Count == 3, "Expected 44100/48000/96000 sample rates");
                    Assert(vm.StartStopButtonText == "Start Mixer", "Initial button text");
                    vm.MasterVolume = 0.65;
                    vm.SelectedSampleRate = 96000;
                    var built = vm.BuildCurrentProfile("Podcast");
                    Assert(Math.Abs(built.masterVolume - 0.65) < 1e-6, "Built profile volume");
                    Assert(built.sampleRate == 96000, "Built profile sample rate");
                }
            }
            finally
            {
                if (Directory.Exists(tempDir))
                {
                    Directory.Delete(tempDir, true);
                }
            }
        }

        private static void TestEngineExecutableLookup()
        {
            var mgr = new EngineProcessManager();
            string exePath = mgr.FindEngineExecutable();
            Assert(!string.IsNullOrEmpty(exePath) && File.Exists(exePath), "WaveBridge.Engine.exe must exist");

            var dev = new AudioDeviceModel
            {
                Id = "{1}",
                FriendlyName = "CABLE Input (VB-Audio Virtual Cable)",
                Flow = "render",
                IsVirtualCable = true
            };
            Assert(dev.ToString() == "CABLE Input (VB-Audio Virtual Cable) [Virtual]", "ToString() must return DisplayLabel");
        }

        private static void TestPipeClientFramingRoundTrip()
        {
            string pipeName = "WaveBridge_ClientFraming_" + System.Diagnostics.Process.GetCurrentProcess().Id;
            var json = new JavaScriptSerializer();

            using (var server = new NamedPipeServerStream(pipeName, PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous))
            using (var client = new PipeClient())
            {
                var serverTask = Task.Run(async () =>
                {
                    await server.WaitForConnectionAsync();
                    byte[] lenBuf = new byte[4];
                    int r = await server.ReadAsync(lenBuf, 0, 4);
                    if (r != 4) return;
                    int len = BitConverter.ToInt32(lenBuf, 0);
                    byte[] body = new byte[len];
                    int off = 0;
                    while (off < len)
                    {
                        int n = await server.ReadAsync(body, off, len - off);
                        if (n <= 0) break;
                        off += n;
                    }

                    string reqText = Encoding.UTF8.GetString(body);
                    var req = json.Deserialize<Dictionary<string, object>>(reqText);
                    var resp = new Dictionary<string, object>
                    {
                        { "type", "ack" },
                        { "requestId", req["requestId"] },
                        { "ok", true }
                    };
                    byte[] respBytes = Encoding.UTF8.GetBytes(json.Serialize(resp));
                    byte[] respLen = BitConverter.GetBytes(respBytes.Length);
                    await server.WriteAsync(respLen, 0, 4);
                    await server.WriteAsync(respBytes, 0, respBytes.Length);
                    await server.FlushAsync();
                });

                var ackTcs = new TaskCompletionSource<Dictionary<string, object>>();
                client.MessageReceived += msg => ackTcs.TrySetResult(msg);

                client.ConnectAsync(pipeName, 2000).Wait();
                client.SendAsync(new Dictionary<string, object>
                {
                    { "type", "get_snapshot" },
                    { "requestId", "cs-1" }
                }).Wait();

                Assert(ackTcs.Task.Wait(2000), "PipeClient should receive framed ack response");
                var ack = ackTcs.Task.Result;
                Assert(Convert.ToString(ack["type"]) == "ack", "Expected ack");
                Assert(Convert.ToString(ack["requestId"]) == "cs-1", "Expected matching requestId");
                Assert(Convert.ToBoolean(ack["ok"]), "Expected ok=true");
                serverTask.Wait(1000);
            }
        }

        private static int Main()
        {
            RunTest("ProfileService.SaveLoadMatchDelete", TestProfileRoundTrip);
            RunTest("MainViewModel.StateAndProfileBuild", TestViewModelStateAndProfileBuild);
            RunTest("EngineProcessManager.FindsEngineExe", TestEngineExecutableLookup);
            RunTest("PipeClient.LengthPrefixedJsonRoundTrip", TestPipeClientFramingRoundTrip);

            Console.WriteLine();
            Console.WriteLine(string.Format("Summary: {0} passed, {1} failed.", _passed, _failed));
            return _failed == 0 ? 0 : 1;
        }
    }
}
