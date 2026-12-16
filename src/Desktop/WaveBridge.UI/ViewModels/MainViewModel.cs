using System;
using System.Collections;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Linq;
using System.Threading.Tasks;
using System.Windows.Input;
using System.Windows.Threading;
using WaveBridge.UI.Models;
using WaveBridge.UI.Services;

namespace WaveBridge.UI.ViewModels
{
    public class MainViewModel : ObservableObject, IDisposable
    {
        private const uint MicMeterId = 0xFFFFFFFFu;
        private const uint MasterMeterId = 0xFFFFFFFEu;

        private readonly Dispatcher _dispatcher;
        private readonly EngineProcessManager _engineManager;
        private readonly PipeClient _pipeClient;
        private readonly ProfileService _profileService;
        private readonly IconCacheService _iconCache;

        private readonly Dictionary<uint, AppSourceViewModel> _appLookup = new Dictionary<uint, AppSourceViewModel>();
        private List<ProfileAppEntry> _pendingProfileApps = new List<ProfileAppEntry>();

        private bool _suppressSend;
        private string _engineState = "Stopped";
        private string _statusMessage = "Initializing WaveBridge engine...";
        private string _errorMessage;
        private bool _hasError;
        private bool _hasVirtualCableWarning;

        private AudioDeviceModel _selectedMicDevice;
        private bool _micEnabled;
        private double _micGain = 1.0;
        private bool _micMuted;
        private double _micRmsL;
        private double _micRmsR;
        private double _micPeakL;
        private double _micPeakR;

        private AudioDeviceModel _selectedVirtualOutputDevice;
        private double _masterVolume = 1.0;
        private bool _masterMuted;
        private double _masterRmsL;
        private double _masterRmsR;
        private double _masterPeakL;
        private double _masterPeakR;
        private bool _masterClipped;

        private bool _monitoringEnabled;
        private AudioDeviceModel _selectedMonitorDevice;
        private double _monitorVolume = 1.0;
        private int _selectedSampleRate = 48000;

        private string _profileNameInput = "Default";
        private string _selectedProfileName;

        public MainViewModel(Dispatcher dispatcher,
                             ProfileService profileService = null,
                             PipeClient pipeClient = null,
                             EngineProcessManager engineManager = null)
        {
            _dispatcher = dispatcher ?? Dispatcher.CurrentDispatcher;
            _profileService = profileService ?? new ProfileService();
            _pipeClient = pipeClient ?? new PipeClient();
            _engineManager = engineManager ?? new EngineProcessManager();
            _iconCache = new IconCacheService();

            AppSources = new ObservableCollection<AppSourceViewModel>();
            MicDevices = new ObservableCollection<AudioDeviceModel>();
            RenderDevices = new ObservableCollection<AudioDeviceModel>();
            SampleRates = new ObservableCollection<int> { 44100, 48000, 96000 };
            ProfileNames = new ObservableCollection<string>();

            StartStopCommand = new RelayCommand(async () => await ToggleMixerAsync());
            RefreshCommand = new RelayCommand(async () => await RequestSnapshotAsync());
            DismissErrorCommand = new RelayCommand(() => { ErrorMessage = null; HasError = false; });
            SaveProfileCommand = new RelayCommand(SaveCurrentProfile);
            LoadProfileCommand = new RelayCommand(async () => await LoadSelectedProfileAsync(), () => !string.IsNullOrWhiteSpace(SelectedProfileName));
            DeleteProfileCommand = new RelayCommand(DeleteSelectedProfile, () => !string.IsNullOrWhiteSpace(SelectedProfileName));

            _pipeClient.MessageReceived += OnPipeMessageReceived;
            _pipeClient.Disconnected += OnPipeDisconnected;

            RefreshProfileList();
        }

        public ObservableCollection<AppSourceViewModel> AppSources { get; private set; }
        public ObservableCollection<AudioDeviceModel> MicDevices { get; private set; }
        public ObservableCollection<AudioDeviceModel> RenderDevices { get; private set; }
        public ObservableCollection<int> SampleRates { get; private set; }
        public ObservableCollection<string> ProfileNames { get; private set; }

        public ICommand StartStopCommand { get; private set; }
        public ICommand RefreshCommand { get; private set; }
        public ICommand DismissErrorCommand { get; private set; }
        public ICommand SaveProfileCommand { get; private set; }
        public ICommand LoadProfileCommand { get; private set; }
        public ICommand DeleteProfileCommand { get; private set; }

        public string EngineState
        {
            get { return _engineState; }
            set
            {
                if (SetProperty(ref _engineState, value))
                {
                    OnPropertyChanged("IsRunning");
                    OnPropertyChanged("StartStopButtonText");
                }
            }
        }

        public bool IsRunning
        {
            get { return string.Equals(_engineState, "Running", StringComparison.OrdinalIgnoreCase); }
        }

        public string StartStopButtonText
        {
            get { return IsRunning ? "Stop Mixer" : "Start Mixer"; }
        }

        public bool HasAnyApps
        {
            get { return AppSources.Count > 0; }
        }

        public string StatusMessage
        {
            get { return _statusMessage; }
            set { SetProperty(ref _statusMessage, value); }
        }

        public string ErrorMessage
        {
            get { return _errorMessage; }
            set { SetProperty(ref _errorMessage, value); }
        }

        public bool HasError
        {
            get { return _hasError; }
            set { SetProperty(ref _hasError, value); }
        }

        public bool HasVirtualCableWarning
        {
            get { return _hasVirtualCableWarning; }
            set { SetProperty(ref _hasVirtualCableWarning, value); }
        }

        public AudioDeviceModel SelectedMicDevice
        {
            get { return _selectedMicDevice; }
            set
            {
                if (SetProperty(ref _selectedMicDevice, value) && !_suppressSend)
                {
                    SendMicSettingsFireAndForget();
                }
            }
        }

        public bool MicEnabled
        {
            get { return _micEnabled; }
            set
            {
                if (SetProperty(ref _micEnabled, value) && !_suppressSend)
                {
                    SendMicSettingsFireAndForget();
                }
            }
        }

        public double MicGain
        {
            get { return _micGain; }
            set
            {
                if (SetProperty(ref _micGain, value) && !_suppressSend)
                {
                    SendMicSettingsFireAndForget();
                }
            }
        }

        public bool MicMuted
        {
            get { return _micMuted; }
            set
            {
                if (SetProperty(ref _micMuted, value) && !_suppressSend)
                {
                    SendMicSettingsFireAndForget();
                }
            }
        }

        public double MicRmsL { get { return _micRmsL; } set { SetProperty(ref _micRmsL, value); } }
        public double MicRmsR { get { return _micRmsR; } set { SetProperty(ref _micRmsR, value); } }
        public double MicPeakL { get { return _micPeakL; } set { SetProperty(ref _micPeakL, value); } }
        public double MicPeakR { get { return _micPeakR; } set { SetProperty(ref _micPeakR, value); } }

        public AudioDeviceModel SelectedVirtualOutputDevice
        {
            get { return _selectedVirtualOutputDevice; }
            set
            {
                if (SetProperty(ref _selectedVirtualOutputDevice, value) && !_suppressSend)
                {
                    SendMixerSettingsFireAndForget();
                }
            }
        }

        public double MasterVolume
        {
            get { return _masterVolume; }
            set
            {
                if (SetProperty(ref _masterVolume, value) && !_suppressSend)
                {
                    SendMixerSettingsFireAndForget();
                }
            }
        }

        public bool MasterMuted
        {
            get { return _masterMuted; }
            set
            {
                if (SetProperty(ref _masterMuted, value) && !_suppressSend)
                {
                    SendMixerSettingsFireAndForget();
                }
            }
        }

        public double MasterRmsL { get { return _masterRmsL; } set { SetProperty(ref _masterRmsL, value); } }
        public double MasterRmsR { get { return _masterRmsR; } set { SetProperty(ref _masterRmsR, value); } }
        public double MasterPeakL { get { return _masterPeakL; } set { SetProperty(ref _masterPeakL, value); } }
        public double MasterPeakR { get { return _masterPeakR; } set { SetProperty(ref _masterPeakR, value); } }
        public bool MasterClipped { get { return _masterClipped; } set { SetProperty(ref _masterClipped, value); } }

        public bool MonitoringEnabled
        {
            get { return _monitoringEnabled; }
            set
            {
                if (SetProperty(ref _monitoringEnabled, value) && !_suppressSend)
                {
                    SendMixerSettingsFireAndForget();
                }
            }
        }

        public AudioDeviceModel SelectedMonitorDevice
        {
            get { return _selectedMonitorDevice; }
            set
            {
                if (SetProperty(ref _selectedMonitorDevice, value) && !_suppressSend)
                {
                    SendMixerSettingsFireAndForget();
                }
            }
        }

        public double MonitorVolume
        {
            get { return _monitorVolume; }
            set
            {
                if (SetProperty(ref _monitorVolume, value) && !_suppressSend)
                {
                    SendMixerSettingsFireAndForget();
                }
            }
        }

        public int SelectedSampleRate
        {
            get { return _selectedSampleRate; }
            set
            {
                if (SetProperty(ref _selectedSampleRate, value) && !_suppressSend)
                {
                    SendMixerSettingsFireAndForget();
                }
            }
        }

        public string ProfileNameInput
        {
            get { return _profileNameInput; }
            set { SetProperty(ref _profileNameInput, value); }
        }

        public string SelectedProfileName
        {
            get { return _selectedProfileName; }
            set
            {
                if (SetProperty(ref _selectedProfileName, value))
                {
                    CommandManager.InvalidateRequerySuggested();
                }
            }
        }

        public async Task InitializeAsync()
        {
            if (!_engineManager.StartEngine())
            {
                ShowError("Could not find or launch WaveBridge.Engine.exe. Build the C++ engine first.");
                StatusMessage = "Engine executable missing";
                return;
            }

            Exception lastEx = null;
            for (int attempt = 0; attempt < 20; attempt++)
            {
                bool failed = false;
                try
                {
                    await _pipeClient.ConnectAsync(_engineManager.PipeName, 1000);
                    StatusMessage = "Connected to audio engine";
                    await RequestSnapshotAsync();
                    return;
                }
                catch (Exception ex)
                {
                    lastEx = ex;
                    failed = true;
                }
                if (failed)
                {
                    await Task.Delay(150);
                }
            }

            ShowError("Failed to connect to WaveBridge.Engine IPC pipe: " + (lastEx != null ? lastEx.Message : "timeout"));
            StatusMessage = "Disconnected";
        }

        public async Task RequestSnapshotAsync()
        {
            await _pipeClient.SendAsync(new Dictionary<string, object>
            {
                { "type", "get_snapshot" },
                { "requestId", Guid.NewGuid().ToString("N") }
            });
        }

        public async Task ToggleMixerAsync()
        {
            string cmd = IsRunning ? "stop_mixer" : "start_mixer";
            if (!IsRunning)
            {
                await SendMixerSettingsAsync();
                await SendMicSettingsAsync();
            }
            await _pipeClient.SendAsync(new Dictionary<string, object>
            {
                { "type", cmd },
                { "requestId", Guid.NewGuid().ToString("N") }
            });
        }

        public async Task ShutdownAsync()
        {
            try
            {
                if (_pipeClient.IsConnected)
                {
                    await _pipeClient.SendAsync(new Dictionary<string, object> { { "type", "shutdown" } });
                    await Task.Delay(120);
                }
            }
            catch
            {
            }
            _pipeClient.Disconnect();
            _engineManager.StopEngine();
        }

        public void SaveCurrentProfile()
        {
            try
            {
                string name = string.IsNullOrWhiteSpace(ProfileNameInput) ? SelectedProfileName : ProfileNameInput;
                if (string.IsNullOrWhiteSpace(name))
                {
                    ShowError("Enter a profile name before saving.");
                    return;
                }

                var profile = BuildCurrentProfile(name.Trim());
                string savedName = _profileService.SaveProfile(profile);
                RefreshProfileList();
                SelectedProfileName = savedName;
                ProfileNameInput = savedName;
                StatusMessage = "Saved profile '" + savedName + "'";
            }
            catch (Exception ex)
            {
                ShowError("Failed to save profile: " + ex.Message);
            }
        }

        public MixerProfile BuildCurrentProfile(string name)
        {
            var profile = new MixerProfile
            {
                profileName = name,
                masterVolume = MasterVolume,
                masterMute = MasterMuted,
                sampleRate = SelectedSampleRate,
                virtualOutputDeviceId = SelectedVirtualOutputDevice != null ? SelectedVirtualOutputDevice.Id : string.Empty,
                monitoringEnabled = MonitoringEnabled,
                monitorDeviceId = SelectedMonitorDevice != null ? SelectedMonitorDevice.Id : string.Empty,
                monitorVolume = MonitorVolume,
                microphone = new ProfileMicEntry
                {
                    deviceId = SelectedMicDevice != null ? SelectedMicDevice.Id : string.Empty,
                    gain = MicGain,
                    muted = MicMuted,
                    enabled = MicEnabled
                }
            };

            foreach (var app in AppSources)
            {
                if (!string.IsNullOrWhiteSpace(app.ExePath) && (app.Selected || Math.Abs(app.Volume - 1.0) > 0.01 || app.Muted))
                {
                    profile.applications.Add(new ProfileAppEntry
                    {
                        processPath = app.ExePath,
                        volume = app.Volume,
                        muted = app.Muted,
                        enabled = app.Selected
                    });
                }
            }
            return profile;
        }

        public async Task LoadSelectedProfileAsync()
        {
            if (string.IsNullOrWhiteSpace(SelectedProfileName))
            {
                return;
            }
            var profile = _profileService.LoadProfile(SelectedProfileName);
            if (profile == null)
            {
                ShowError("Could not load profile '" + SelectedProfileName + "'.");
                return;
            }

            await ApplyProfileAsync(profile);
            ProfileNameInput = profile.profileName;
            StatusMessage = "Loaded profile '" + profile.profileName + "'";
        }

        public async Task ApplyProfileAsync(MixerProfile profile)
        {
            _suppressSend = true;
            try
            {
                MasterVolume = profile.masterVolume;
                MasterMuted = profile.masterMute;
                SelectedSampleRate = SampleRates.Contains(profile.sampleRate) ? profile.sampleRate : 48000;
                MonitoringEnabled = profile.monitoringEnabled;
                MonitorVolume = profile.monitorVolume > 0 ? profile.monitorVolume : 1.0;

                if (!string.IsNullOrEmpty(profile.virtualOutputDeviceId))
                {
                    var vdev = RenderDevices.FirstOrDefault(d => string.Equals(d.Id, profile.virtualOutputDeviceId, StringComparison.OrdinalIgnoreCase));
                    if (vdev != null) SelectedVirtualOutputDevice = vdev;
                }
                if (!string.IsNullOrEmpty(profile.monitorDeviceId))
                {
                    var mdev = RenderDevices.FirstOrDefault(d => string.Equals(d.Id, profile.monitorDeviceId, StringComparison.OrdinalIgnoreCase));
                    if (mdev != null) SelectedMonitorDevice = mdev;
                }
                if (profile.microphone != null)
                {
                    MicEnabled = profile.microphone.enabled;
                    MicGain = profile.microphone.gain;
                    MicMuted = profile.microphone.muted;
                    if (!string.IsNullOrEmpty(profile.microphone.deviceId))
                    {
                        var micDev = MicDevices.FirstOrDefault(d => string.Equals(d.Id, profile.microphone.deviceId, StringComparison.OrdinalIgnoreCase));
                        if (micDev != null) SelectedMicDevice = micDev;
                    }
                }
            }
            finally
            {
                _suppressSend = false;
            }

            await SendMixerSettingsAsync();
            await SendMicSettingsAsync();

            // Match running apps by executable path; retain unmatched entries to auto-bind later.
            _pendingProfileApps = new List<ProfileAppEntry>(profile.applications ?? new List<ProfileAppEntry>());
            await MatchPendingProfileAppsAsync();
        }

        private async Task MatchPendingProfileAppsAsync()
        {
            if (_pendingProfileApps.Count == 0)
            {
                return;
            }
            var remaining = new List<ProfileAppEntry>();
            foreach (var entry in _pendingProfileApps)
            {
                var matches = AppSources.Where(a => ProfileService.MatchesExePath(a.ExePath, entry.processPath)).ToList();
                if (matches.Count == 0)
                {
                    remaining.Add(entry);
                    continue;
                }
                var target = matches[0];
                target.ApplyControlsSilently(entry.volume, entry.muted, entry.enabled);
                await SendAppControlsAsync(target);
                await SendAppSelectionAsync(target);
            }
            _pendingProfileApps = remaining;
        }

        public void DeleteSelectedProfile()
        {
            if (string.IsNullOrWhiteSpace(SelectedProfileName))
            {
                return;
            }
            if (_profileService.DeleteProfile(SelectedProfileName))
            {
                StatusMessage = "Deleted profile '" + SelectedProfileName + "'";
                SelectedProfileName = null;
                RefreshProfileList();
            }
        }

        private void RefreshProfileList()
        {
            ProfileNames.Clear();
            foreach (string name in _profileService.ListProfileNames())
            {
                ProfileNames.Add(name);
            }
        }

        private void OnPipeMessageReceived(Dictionary<string, object> msg)
        {
            _dispatcher.BeginInvoke(new Action(() => HandleEngineMessage(msg)));
        }

        private void OnPipeDisconnected()
        {
            _dispatcher.BeginInvoke(new Action(() =>
            {
                EngineState = "Stopped";
                StatusMessage = "Engine pipe disconnected";
                ResetAllMeters();
            }));
        }

        private void HandleEngineMessage(Dictionary<string, object> msg)
        {
            string type = GetString(msg, "type");
            if (type == "snapshot")
            {
                EngineState = GetString(msg, "state", "Stopped");
                ApplyDevicesList(msg.ContainsKey("devices") ? msg["devices"] as ArrayList : null);
                ApplyAppsList(msg.ContainsKey("apps") ? msg["apps"] as ArrayList : null);
                ApplyInitialSettings(msg);
            }
            else if (type == "apps_updated")
            {
                ApplyAppsList(msg.ContainsKey("apps") ? msg["apps"] as ArrayList : null);
                var _ = MatchPendingProfileAppsAsync();
            }
            else if (type == "devices_updated")
            {
                ApplyDevicesList(msg.ContainsKey("devices") ? msg["devices"] as ArrayList : null);
            }
            else if (type == "meter_frame")
            {
                ApplyMeterFrame(msg.ContainsKey("meters") ? msg["meters"] as ArrayList : null);
            }
            else if (type == "engine_state")
            {
                EngineState = GetString(msg, "state", "Stopped");
                StatusMessage = "Mixer " + EngineState.ToLowerInvariant();
                if (!IsRunning)
                {
                    ResetAllMeters();
                }
            }
            else if (type == "error")
            {
                string message = GetString(msg, "message", "Unknown engine error");
                ShowError(message);
            }
        }

        private void ApplyInitialSettings(Dictionary<string, object> msg)
        {
            _suppressSend = true;
            try
            {
                var mic = msg.ContainsKey("mic") ? msg["mic"] as Dictionary<string, object> : null;
                if (mic != null)
                {
                    MicGain = GetDouble(mic, "gain", 1.0);
                    MicMuted = GetBool(mic, "muted", false);
                    MicEnabled = GetBool(mic, "enabled", false);
                    string micId = GetString(mic, "deviceId");
                    if (!string.IsNullOrEmpty(micId))
                    {
                        var found = MicDevices.FirstOrDefault(d => string.Equals(d.Id, micId, StringComparison.OrdinalIgnoreCase));
                        if (found != null) SelectedMicDevice = found;
                    }
                }

                var mixer = msg.ContainsKey("mixer") ? msg["mixer"] as Dictionary<string, object> : null;
                if (mixer != null)
                {
                    MasterVolume = GetDouble(mixer, "masterVolume", 1.0);
                    MasterMuted = GetBool(mixer, "masterMute", false);
                    SelectedSampleRate = (int)GetDouble(mixer, "sampleRate", 48000);
                    MonitoringEnabled = GetBool(mixer, "monitoringEnabled", false);
                    MonitorVolume = GetDouble(mixer, "monitorVolume", 1.0);

                    string vId = GetString(mixer, "virtualOutputDeviceId");
                    if (!string.IsNullOrEmpty(vId))
                    {
                        var foundV = RenderDevices.FirstOrDefault(d => string.Equals(d.Id, vId, StringComparison.OrdinalIgnoreCase));
                        if (foundV != null) SelectedVirtualOutputDevice = foundV;
                    }
                    string mId = GetString(mixer, "monitorDeviceId");
                    if (!string.IsNullOrEmpty(mId))
                    {
                        var foundM = RenderDevices.FirstOrDefault(d => string.Equals(d.Id, mId, StringComparison.OrdinalIgnoreCase));
                        if (foundM != null) SelectedMonitorDevice = foundM;
                    }
                }
            }
            finally
            {
                _suppressSend = false;
            }
        }

        private void ApplyDevicesList(ArrayList list)
        {
            if (list == null) return;

            string prevMicId = SelectedMicDevice != null ? SelectedMicDevice.Id : null;
            string prevVirtId = SelectedVirtualOutputDevice != null ? SelectedVirtualOutputDevice.Id : null;
            string prevMonId = SelectedMonitorDevice != null ? SelectedMonitorDevice.Id : null;

            _suppressSend = true;
            try
            {
                MicDevices.Clear();
                RenderDevices.Clear();

                foreach (object item in list)
                {
                    var d = item as Dictionary<string, object>;
                    if (d == null) continue;
                    var model = new AudioDeviceModel
                    {
                        Id = GetString(d, "id"),
                        FriendlyName = GetString(d, "friendlyName"),
                        Flow = GetString(d, "flow"),
                        IsDefault = GetBool(d, "isDefault"),
                        IsVirtualCable = GetBool(d, "isVirtualCable")
                    };
                    if (model.Flow == "capture")
                    {
                        MicDevices.Add(model);
                    }
                    else
                    {
                        RenderDevices.Add(model);
                    }
                }

                SelectedMicDevice = MicDevices.FirstOrDefault(d => d.Id == prevMicId)
                                    ?? MicDevices.FirstOrDefault(d => d.IsDefault && !d.IsVirtualCable)
                                    ?? MicDevices.FirstOrDefault();

                SelectedVirtualOutputDevice = RenderDevices.FirstOrDefault(d => d.Id == prevVirtId)
                                              ?? RenderDevices.FirstOrDefault(d => d.IsVirtualCable && d.FriendlyName.IndexOf("CABLE Input", StringComparison.OrdinalIgnoreCase) >= 0)
                                              ?? RenderDevices.FirstOrDefault(d => d.IsVirtualCable)
                                              ?? RenderDevices.FirstOrDefault(d => d.IsDefault)
                                              ?? RenderDevices.FirstOrDefault();

                SelectedMonitorDevice = RenderDevices.FirstOrDefault(d => d.Id == prevMonId)
                                        ?? RenderDevices.FirstOrDefault(d => d.IsDefault && !d.IsVirtualCable)
                                        ?? RenderDevices.FirstOrDefault();

                HasVirtualCableWarning = !RenderDevices.Any(d => d.IsVirtualCable);
            }
            finally
            {
                _suppressSend = false;
            }
        }

        private void ApplyAppsList(ArrayList list)
        {
            if (list == null) return;

            var seenPids = new HashSet<uint>();
            var nextOrdered = new List<AppSourceViewModel>();

            foreach (object item in list)
            {
                var d = item as Dictionary<string, object>;
                if (d == null) continue;

                var model = new AppSourceModel
                {
                    Pid = (uint)GetDouble(d, "pid"),
                    ParentPid = (uint)GetDouble(d, "parentPid"),
                    AppName = GetString(d, "appName"),
                    DisplayName = GetString(d, "displayName"),
                    ExePath = GetString(d, "exePath"),
                    IsPlaying = GetBool(d, "isPlaying"),
                    Selected = GetBool(d, "selected"),
                    IsCapturing = GetBool(d, "isCapturing"),
                    BlockedByAncestor = GetBool(d, "blockedByAncestor")
                };

                seenPids.Add(model.Pid);
                AppSourceViewModel vm;
                if (_appLookup.TryGetValue(model.Pid, out vm))
                {
                    vm.UpdateFromModel(model);
                }
                else
                {
                    vm = new AppSourceViewModel(
                        model,
                        _iconCache.GetIconForExecutable(model.ExePath),
                        OnAppSelectionChanged,
                        OnAppControlsChanged);
                    _appLookup[model.Pid] = vm;
                }
                nextOrdered.Add(vm);
            }

            foreach (uint oldPid in _appLookup.Keys.Where(p => !seenPids.Contains(p)).ToList())
            {
                _appLookup.Remove(oldPid);
            }

            AppSources.Clear();
            foreach (var vm in nextOrdered)
            {
                AppSources.Add(vm);
            }
            OnPropertyChanged("HasAnyApps");
        }

        private void ApplyMeterFrame(ArrayList list)
        {
            if (list == null) return;

            foreach (object item in list)
            {
                var d = item as Dictionary<string, object>;
                if (d == null) continue;

                uint sourceId = (uint)GetDouble(d, "sourceId");
                double rmsL = GetDouble(d, "rmsL");
                double rmsR = GetDouble(d, "rmsR");
                double peakL = GetDouble(d, "peakL");
                double peakR = GetDouble(d, "peakR");
                bool clipped = GetBool(d, "clipped");

                if (sourceId == MasterMeterId)
                {
                    MasterRmsL = rmsL;
                    MasterRmsR = rmsR;
                    MasterPeakL = peakL;
                    MasterPeakR = peakR;
                    MasterClipped = clipped;
                }
                else if (sourceId == MicMeterId)
                {
                    MicRmsL = rmsL;
                    MicRmsR = rmsR;
                    MicPeakL = peakL;
                    MicPeakR = peakR;
                }
                else
                {
                    AppSourceViewModel vm;
                    if (_appLookup.TryGetValue(sourceId, out vm))
                    {
                        vm.RmsL = rmsL;
                        vm.RmsR = rmsR;
                        vm.PeakL = peakL;
                        vm.PeakR = peakR;
                    }
                }
            }
        }

        private void ResetAllMeters()
        {
            MicRmsL = MicRmsR = MicPeakL = MicPeakR = 0;
            MasterRmsL = MasterRmsR = MasterPeakL = MasterPeakR = 0;
            MasterClipped = false;
            foreach (var app in AppSources)
            {
                app.ResetMeters();
            }
        }

        private async void OnAppSelectionChanged(AppSourceViewModel app)
        {
            await SendAppSelectionAsync(app);
        }

        private async void OnAppControlsChanged(AppSourceViewModel app)
        {
            await SendAppControlsAsync(app);
        }

        private Task SendAppSelectionAsync(AppSourceViewModel app)
        {
            return _pipeClient.SendAsync(new Dictionary<string, object>
            {
                { "type", "set_app_capture" },
                { "pid", app.Pid },
                { "enabled", app.Selected }
            });
        }

        private Task SendAppControlsAsync(AppSourceViewModel app)
        {
            return _pipeClient.SendAsync(new Dictionary<string, object>
            {
                { "type", "set_app_controls" },
                { "pid", app.Pid },
                { "volume", app.Volume },
                { "muted", app.Muted }
            });
        }

        private async void SendMicSettingsFireAndForget()
        {
            await SendMicSettingsAsync();
        }

        private Task SendMicSettingsAsync()
        {
            return _pipeClient.SendAsync(new Dictionary<string, object>
            {
                { "type", "set_mic_settings" },
                { "deviceId", SelectedMicDevice != null ? SelectedMicDevice.Id : string.Empty },
                { "enabled", MicEnabled },
                { "gain", MicGain },
                { "muted", MicMuted }
            });
        }

        private async void SendMixerSettingsFireAndForget()
        {
            await SendMixerSettingsAsync();
        }

        private Task SendMixerSettingsAsync()
        {
            return _pipeClient.SendAsync(new Dictionary<string, object>
            {
                { "type", "set_mixer_settings" },
                { "masterVolume", MasterVolume },
                { "masterMute", MasterMuted },
                { "sampleRate", SelectedSampleRate },
                { "virtualOutputDeviceId", SelectedVirtualOutputDevice != null ? SelectedVirtualOutputDevice.Id : string.Empty },
                { "monitoringEnabled", MonitoringEnabled },
                { "monitorDeviceId", SelectedMonitorDevice != null ? SelectedMonitorDevice.Id : string.Empty },
                { "monitorVolume", MonitorVolume }
            });
        }

        private void ShowError(string message)
        {
            ErrorMessage = message;
            HasError = !string.IsNullOrWhiteSpace(message);
        }

        private static string GetString(Dictionary<string, object> d, string key, string fallback = "")
        {
            object val;
            if (d != null && d.TryGetValue(key, out val) && val != null)
            {
                return Convert.ToString(val);
            }
            return fallback;
        }

        private static bool GetBool(Dictionary<string, object> d, string key, bool fallback = false)
        {
            object val;
            if (d != null && d.TryGetValue(key, out val) && val != null)
            {
                return Convert.ToBoolean(val);
            }
            return fallback;
        }

        private static double GetDouble(Dictionary<string, object> d, string key, double fallback = 0.0)
        {
            object val;
            if (d != null && d.TryGetValue(key, out val) && val != null)
            {
                return Convert.ToDouble(val);
            }
            return fallback;
        }

        public void Dispose()
        {
            _pipeClient.Dispose();
            _engineManager.Dispose();
        }
    }
}
