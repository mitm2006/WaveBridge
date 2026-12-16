# WaveBridge: Windows Virtual Audio Mixer

This plan details the design and implementation of **WaveBridge**, a Windows 11 desktop application (C++ audio engine + C# WPF UI) that captures audio from selected applications and a physical microphone, mixes them in real time, and exposes the combined signal as a new **virtual microphone input**.  Key features include multi-app capture, per-source volume/mute, microphone gain, master volume, real-time meters, start/stop control, save/load profiles, selectable sample rate, and optional headphone monitoring.  We explicitly exclude “startup with Windows” from scope.

Key goals and constraints: 
- Use the Windows Audio Session API (WASAPI) to capture individual application audio streams and the microphone.  
- Mix audio safely (resampling, synchronization, gain, limiting).  
- Output the mix via a virtual audio device (virtual mic) so other apps (Zoom, Discord, OBS, etc.) see it as a normal input.  
- Provide a responsive WPF UI for controls and meters.  
- Follow an incremental development roadmap with clear milestones and tests.

The plan is organized into sections on audio architecture, modules, data flow, development phases, testing, and risks. Authoritative Microsoft documentation is cited for WASAPI and driver topics.

## 1. Requirements and Architecture

**Requirements (P0/P1 priority):** We support **multiple apps** capturing (e.g. Chrome, Spotify), with each source having its own **gain slider and mute toggle**.  The user can also select a **physical microphone** or line-in, with its own gain/mute.  All sources mix into a **master output**.  The master output is exposed as a **virtual microphone (Windows audio input device)**. The app shows **real-time RMS/peak meters** for each source and for the master mix. The user can **start/stop** the mixer, **save/load profiles** (configuration of sources, gains, sample rate, etc.), **choose sample rate** (44.1/48/96 kHz), and enable/disable **headphone monitoring** of the mix. (P0 = core features; P1 = monitoring, profiles, sample-rate.) **Excluded:** auto-start with Windows or other unrelated features.

**High-level architecture:**  

- **WaveBridge UI (C# WPF):** Lists discovered audio-app processes and mic, lets user enable/disable each source, adjust volumes and mute, set master volume, choose sample rate, save/load profiles, and start/stop the mixer. Shows level meters and engine status.  
- **Audio Engine (C++):** A separate native process or DLL handling real-time audio. It manages capture of each selected app, capture of mic, resamples formats, mixes streams with gains/limits, and outputs the result. It also handles optional headphone output. The mixed audio is sent to a **virtual audio driver** endpoint representing the virtual microphone.  
- **Inter-process Communication:** The UI and engine communicate via a light-weight IPC channel (e.g. Named Pipes). The UI sends commands (e.g. select app, set volume, start/stop), and the engine sends status updates (e.g. detected apps, meter levels, errors).

**Data model (example structures):**  

```cpp
// Represents an audio source (application process).
struct AppSourceInfo {
    uint32_t sourceId;            // internal ID
    uint32_t processId;           // OS process ID
    std::wstring appName;         // e.g. L"chrome.exe"
    std::wstring displayName;     // e.g. L"Google Chrome"
    bool selected;                // user has enabled capture
    bool isCapturing;             // currently capturing
};

// Per-source control settings:
struct SourceControls {
    float volume = 1.0f;          // linear gain (0.0 – 1.0+)
    bool muted = false;
};

// Microphone settings:
struct MicSettings {
    std::wstring deviceId;        // IMMDevice ID for mic
    float gain = 1.0f;
    bool muted = false;
    bool enabled = false;
};

// Mixer-level settings:
struct MixerSettings {
    float masterVolume = 1.0f;
    bool masterMute = false;
    uint32_t sampleRate = 48000;  // internal processing/sample-rate
    bool monitoringEnabled = false;
    std::wstring monitorDeviceId; // Output device ID for headphones
};
```

**Processing pipeline (conceptual):** 

```
[Chrome Capture]      \                         /→ Virtual Mic (Windows sees it as a microphone)
[Spotify Capture] ──▶ [Gain+Mix+Limit] ───────▶
[VLC Capture]         /                         \→ Headphones (monitor output, if enabled)

                      +→ Meters (compute RMS/Peak)
```

Each capture source (apps or mic) feeds audio buffers into the mixer, which applies per-source gain and mute, sums them, applies master gain and a limiter, and writes the result to the virtual output. A parallel branch optionally sends the mixed buffer to a real device for headphone monitoring. Meters compute RMS/peak of each source and of the mix at ~30–60 Hz for the UI.

## 2. Windows Audio API and Session Concepts

**WASAPI (Windows Audio Session API):** All real-time audio work uses WASAPI for low-level access. In shared mode, the Windows *audio engine* (user-mode component) mixes all rendering streams from applications into a global endpoint buffer. Our app will use **WASAPI loopback capture** to grab audio from specific processes.

**Audio Sessions:**  In WASAPI, each audio stream belongs to an *audio session*. Typically, an application's streams share one session (process-specific session). Sessions can cross processes, but this is rare. Through the *audio session API*, we can enumerate active sessions, control volume/mute per session, and receive notifications when sessions start or stop. For WaveBridge, we will identify audio sources by their process ID (via session control) and grouping, rather than by session GUID, because the goal is per-application capture.

**Process-Loopback Capture:** Windows 10 (build 20348+) introduced process-specific loopback capture via `AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK`. Using [`ActivateAudioInterfaceAsync`](https://learn.microsoft.com/windows/win32/api/audioclientactivationparams/ne-audioclientactivationparams-audioclient_activation_type) with this flag allows capturing only the audio rendered by a given process (and optionally its child processes). This eliminates the need to capture the entire system mix. For example, the Microsoft sample “ApplicationLoopback” shows how to use a process ID with `includetree` to capture just that process’s audio. If the specified process has no audio output, the capture stream yields silence (safe).

**Implementation notes:**  
- We will run WASAPI in *shared mode* for all streams, as exclusive mode is unnecessary and not supported for loopback.  
- To capture app audio, use `ActivateAudioInterfaceAsync` with `AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK` and the target process ID (with `includetree` to also grab child processes).  
- Each selected app (process) will have its own WASAPI capture client and thread, so we can control them independently.  
- We must prevent duplicate capture: if process A’s capture includes its child process B, we should not separately capture B again, or we would double-count. The UI will enforce that a parent/child selection is not used simultaneously.  
- WASAPI requires careful COM threading: to get audio session notifications, we initialize COM on an MTA (multithreaded apartment) thread. Our engine will have worker threads that call `CoInitializeEx(NULL, COINIT_MULTITHREADED)` so we can receive `IAudioSessionNotification` callbacks for session creation/destruction.  

## 3. Application Discovery and Selection (Phase 1)

**Goal:** Enumerate and display currently audio-playing applications, allow user to select multiple for capture.

**Steps:**  
1. **Enumerate sessions:** Use MMDevice API to get the default render endpoint (e.g. speakers), then `Activate` it with `IID_IAudioSessionManager2`. From the session manager, call `GetSessionEnumerator()`.  
2. **Get sessions and processes:** For each audio session, obtain `IAudioSessionControl2` and call `GetProcessId()` to find which process owns that session. Also use `GetDisplayName` or `GetState` to filter active streams. Store mapping from PID to session(s).   
3. **Group by process:** Multiple sessions might belong to the same process (e.g. Chrome may have several tabs). We will group these by process ID so the UI shows one entry per application. For display, retrieve the process executable name/path (via Win32 APIs) and possibly an icon.  
4. **Session notifications:** Register an `IAudioSessionNotification` callback to detect new sessions or ended sessions, updating the list dynamically (requires COM MTA). Maintain an up-to-date list of active sessions. Note: Microsoft docs warn that sessions can change during enumeration, so maintain your own list and update via notifications.  
5. **UI list:** Show each application (process) in a checkbox list. Indicate if it is *playing audio* (session active). The user can check boxes to select which apps to capture.  

**Accepted output:** A UI showing entries like “chrome.exe (PID 1234)”, “Spotify.exe (PID 5678)”, etc. Both processes appear if they are outputting sound. The user can check/uncheck them. When the list is refreshed (e.g. new app starts playing sound), entries appear or disappear appropriately.  

*References:* Windows Core Audio documentation on sessions and notifications; Microsoft loopback sample about process capture.

## 4. Individual Application Capture (Phase 2)

**Goal:** For each selected app, start a WASAPI loopback capture and verify audio data is received.

**Design:** When the user starts the mixer (or starts capture for an app), do the following for each selected process:

- Call `ActivateAudioInterfaceAsync` with parameters including `AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK` and the target process ID (includetree). This returns an `IAudioClient`. Initialize it in shared loopback mode.  
- Call `GetService(IID_IAudioCaptureClient)` to get the capture client.  
- Start a real-time thread that repeatedly calls `CaptureClient->GetBuffer` to fetch audio frames.  
- Immediately after retrieving buffers, release them (we’ll copy into our own buffer).  
- Enqueue or ring-buffer the captured audio frames into the mixing engine.  
- Handle format: likely the loopback will use the default endpoint format (e.g. 48 kHz stereo). Confirm the format with `IAudioClient::GetMixFormat()`.  

**Challenges and solutions:**  
- **Buffering:** The capture callback should use a small buffer (target ~10 ms), but actual latency may be larger (Windows scheduling, etc.). Buffering must be lock-free or carefully synchronized.  
- **Clock drift:** If capturing multiple apps (from same endpoint) and microphone (separate device), their clocks may drift. The engine will resample and align streams. Using floating-point mixing helps smooth differences.  
- **Thread safety:** Each capture runs on its own thread, copying into a central mixer. Use thread-safe queues or lock-free structures to pass audio to the mixer.  

**Verification:** As a test, capture audio from Chrome (e.g. play a YouTube video) and separately from Spotify. Save the raw captured data to WAV files (as the loopback sample does) and play them back. They should contain only the respective app’s audio, with silence or no echo of other apps. Capturing two apps concurrently should produce two distinct files.  

*Reference:* Microsoft’s Application Loopback sample shows how to capture by process ID. It notes that no separate client per endpoint is needed (process loopback is endpoint-independent). We must avoid capturing overlapping process trees to prevent double-counting audio. 

## 5. Microphone Capture

**Goal:** Capture audio from a selected physical or virtual recording device (microphone, headset, line-in).

**Design:**  
- Enumerate available capture devices via `IMMDeviceEnumerator` (data-flow eCapture, role eCommunications or eMultimedia). List these in the UI under “Microphone”.  
- Allow the user to select one (or multiple, if desired) device(s). For MVP, one input is sufficient.  
- For the chosen mic, use WASAPI `IAudioClient` in shared capture mode. Similar to app capture but using `AUDCLNT_SHAREMODE_SHARED`.  
- Use `IAudioCaptureClient` on the capture endpoint. Run a thread to fetch microphone buffers.  
- Feed microphone buffers into the same mixing engine, with its own gain and mute controls.  

**Controls:** The UI shows the chosen mic name, a gain slider, and a mute checkbox. Also show a level meter for the mic.  

**Device handling:** Detect disconnection (Receive AUDCLNT_E_DEVICE_INVALIDATED or session notifications) and handle recovery (re-enumerate devices, let user re-select).  

**Verification:** Test with a live mic: start the mixer, speak into the mic. Verify that the mixed output contains your voice (using headphone monitoring or recording). Muting the mic should silence it without affecting app audio.  

## 6. Audio Mixing Engine

**Goal:** Mix captured streams (multiple apps + mic) into a single output stream with individual gains/mutes and master gain.

**Internal format:** Use 32-bit floating-point samples internally for mixing quality. The engine’s processing rate is set by the chosen sample rate (e.g. 48 kHz) and channel count (stereo).  

**Steps per audio callback:** (This happens on the engine’s audio processing thread, e.g. triggered by a high-priority periodic timer or the output device’s buffer callback.)

1. **Collect buffers:** For each source (app or mic) that has data available, dequeue or read frames from its capture queue. If the source’s capture is silent or muted, skip or fill with zeros.  
2. **Resample/convert:** If a source’s buffer sample rate or channel count differs from the engine’s (target) format, convert it. This may involve:  
   - Sample-rate conversion (e.g. 44.1→48 kHz) using a high-quality resampler.  
   - Channel mapping (mono→stereo duplication, or downmix stereo→mono if needed).  
3. **Gain and mute:** Multiply each source buffer by its volume factor (`G_i`) and apply mute (`M_i = 0 or 1`).  
4. **Sum streams:** Compute the sum of all source signals (including mic if enabled).  
5. **Master volume:** Multiply the mixed sum by the master gain `G_master`.  
6. **Limiter:** Optionally apply a soft limiter or clamping to prevent clipping. This avoids distortion if the sum exceeds [-1.0, 1.0].  
7. **Metering:** Compute RMS and peak levels for each source buffer (pre-mix) and for the final output (post-mix), on a short window (e.g. every 512 samples). Send these values to the UI (with smoothing).  
8. **Output:** Write the mixed float buffer to the virtual output stream (and to the monitoring stream, if enabled).

**Synchronization:** Ensure that each source’s buffers are aligned in time. This may require timestamp tracking if sources have drift. In practice, if all capture streams and output use shared mode on the same engine, the drift is small. The engine will accumulate small buffers in its own ring buffers to align by timestamp.  

**Performance:** Use lock-free circular buffers (FIFO queues) between capture threads and the mixer thread to avoid blocking. The mixing thread should pre-allocate buffers and avoid dynamic allocations to maintain low latency.  

**Latency target:** Aim for ~10 ms engine buffer, but actual total latency may be ~20–50 ms including OS scheduling and driver latency. (Note: buffer size ≠ end-to-end latency; the audio subsystem often adds additional buffering.) We will measure end-to-end latency in testing.  

*Reference:* General WASAPI mixing flow. We will implement our own mixing rather than rely on WASAPI’s built-in mixer, because we need custom per-source control.  

## 7. Master Volume and Meters

**Master controls:** In the UI, provide a master volume slider and mute toggle. This applies an overall gain to the mixed stream just before output. Muting the master should silence all output but keep capture running.

**Level meters:** Show real-time level meters for each app source, microphone, and the master output. Calculate each meter from the mixed audio blocks:  
- **Peak:** the maximum absolute sample value in the interval.  
- **RMS:** sqrt(mean(x²)).  
Convert to dB (or use linear level bars). Optionally include a peak-hold indicator. The UI should smoothly animate these at ~30–60 updates per second.  

**Clipping indicator:** If the combined signal hits or exceeds 0 dBFS (clipping), indicate on the master meter. The limiter should make this rare, but if aggressive gains are used, clipping is possible.  

**Implementation:** The audio engine will compute meter values for each source before mixing, and for the final mix. It will send these periodically via the IPC channel to the UI, which renders them in the meter display.  

## 8. Virtual Audio Output (Virtual Microphone)

**Goal:** Expose the mixed audio as a new Windows “Recording” device (e.g. “WaveBridge Virtual Mic”). Other apps can select this device to receive the mix as if it were a microphone.

**Options:** There is no direct user-mode API to create a new endpoint device. Two approaches:

1. **Use an existing virtual audio cable product:** For example, [VB-Audio’s VB-Cable](https://vb-audio.com/Cable/) or Virtual Audio Cable (VAC) are popular solutions that create virtual input/output pairs. These are third-party drivers. We could instruct users to install one and then route our mixed output to it (e.g. configure our engine to play mix into VB-Cable’s playback endpoint). However, these are not open-source and have licensing terms. (VB-Cable is donationware but not freely redistributable without credit. VAC is commercial.) Embedding or redistributing such drivers requires license compliance.  
2. **Develop a custom virtual audio driver:** Use Microsoft’s [SysVAD sample](https://learn.microsoft.com/samples/microsoft/windows-driver-samples/sysvad-virtual-audio-device-driver-sample/) as a starting point. SysVAD is a kernel-mode WDM audio driver framework for virtual devices. We could build a driver that exposes one virtual render endpoint (to feed our mix into) and one virtual capture endpoint (the “virtual mic” that apps see). However, SysVAD is complex: it requires the Windows Driver Kit (WDK) and driver signing, and the sample driver as-is does not actually output audio to speakers (it writes to WAV files). Significant customization would be needed to replace its sample sink with our engine’s data. Also, distributing a custom driver requires code signing and careful testing.

**Recommendation (MVP):** In the first version, use an **existing virtual cable** driver to expose the mix. For example, ask the user to install VB-Cable (a free virtual audio cable); the engine can then output the mixed stream to VB-Cable’s playback endpoint (using standard WASAPI render). VB-Cable’s paired recording endpoint will appear as “CABLE Output (VB-Audio Virtual Cable)”, which WaveBridge can label as the virtual mic. This avoids writing a driver initially. (We must document this requirement and licensing caution.) 

For a **long-term solution**, we can later integrate a custom driver using SysVAD code as a reference. The SysVAD sample “shows how to develop a WDM audio driver with a virtual audio device”. However, note that the stock SysVAD sample’s render endpoint only writes to file, and its loopback mic generates a test tone (not real sound). We would need to modify it heavily or write our own driver to route the engine’s data to the virtual endpoint. Driver development and signing is a major task and is out of scope for initial releases.

**Implementation (MVP with VB-Cable):** The audio engine will create a WASAPI render client to the virtual cable’s endpoint (selectable in settings). Each mixed buffer is written to this endpoint buffer. The virtual cable presents a new input device to Windows, which WaveBridge names “WaveBridge Virtual Mic”.  

**Monitoring:** For headphone monitoring, open a separate WASAPI render client to the chosen physical output device. Write the same mixed audio buffer there (adjust volume if needed). Ensure this is independent: the monitor output is not fed back into any capture. If the user inadvertently selects a monitor device that’s being recorded, that will create feedback – we must warn or prevent selecting the same device for input and monitoring.  

*References:* The SysVAD driver sample description; user reports of SysVAD behavior (indicating it doesn’t natively play sound). Use of process-loopback is documented by Microsoft.

## 9. User Interface (C# WPF)

**Overview:** The WPF application provides the user controls and status display. The main screen includes:

- **Source list:** A list or grid of application sources (Chrome, Spotify, etc.) with checkboxes to select capture. Each row has an icon, name (e.g. “chrome.exe”), a volume slider (0–100%), and a mute button. There is also a row for the microphone with its own slider/mute.  
- **Master controls:** A global volume slider and mute, and a dropdown to select the virtual output device (with a default label like “WaveBridge Virtual Mic”). A toggle for headphone monitoring and a volume slider for it, plus a dropdown for output device (speakers/headphones).  
- **Meters:** Level meters next to each source row, and a master-level meter.  
- **Status area:** Indicates whether the mixer is running, and shows any errors.  
- **Profiles:** Buttons or a pane to save the current setup as a profile, load an existing profile, delete or rename.  

**MVVM pattern:** Use ViewModels bound to the audio engine service. The UI code should never perform audio capture or processing. Instead, it sends commands via IPC (e.g. “SELECT_APP pid=1234”, “SET_VOLUME pid=1234 0.75”, “SET_MIC_GAIN 1.2”, “START_MIXER”, etc.). The engine sends events back (e.g. “APP_DETECTED pid=1234 name=chrome.exe”, “LEVEL_UPDATE pid=1234 peak=0.3”, “MIXER_STARTED”, “DEVICE_DISCONNECTED mic”). We may define a lightweight command/response protocol in JSON or binary over pipes.  

**Safety:** UI updates for meters should be throttled (e.g. 30 Hz) to avoid overwhelming WPF. Use `Dispatcher.Invoke` or data-binding on the WPF side to update levels smoothly.

## 10. Profiles and Configuration

**Profiles:** Save the mixer setup (selected apps, volumes, mutes, mic device/gain, master volume, sample rate, monitoring setting, output device) to a named profile file (JSON). Example format:

```json
{
  "profileName": "Gaming",
  "masterVolume": 0.85,
  "sampleRate": 48000,
  "monitoringEnabled": true,
  "monitorDeviceId": "{Device-ID-for-headphones}",
  "applications": [
    {"processPath": "C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
     "volume": 0.7, "muted": false, "enabled": true},
    {"processPath": "C:\\Users\\User\\AppData\\Roaming\\Spotify\\Spotify.exe",
     "volume": 0.5, "muted": false, "enabled": false}
  ],
  "microphone": {
    "deviceId": "{Mic-Device-ID}",
    "gain": 1.2,
    "muted": false,
    "enabled": true
  }
}
```

**Notes:** Identify apps by executable path (not PID), since PIDs change each run. On loading a profile, attempt to match `processPath` to a running process or remember to start it later. Save device IDs (from `IMMDevice`) for mic and monitor. Provide defaults if devices are missing. 

**Sample-rate selection:** Allow user to pick 44.1 kHz, 48 kHz (default), or 96 kHz. The engine will reconfigure its internal processing accordingly. Since WASAPI streams often run at 48 kHz, picking 44.1 kHz will trigger resampling of captured streams. We should only allow the virtual output device to be opened with a supported format; if 96 kHz is not supported by that device, we may have to internally convert to 48 kHz when writing to it.

*Reference:* WASAPI’s `IAudioClient::Initialize` supports specifying the desired format. We will convert all sources to the engine’s chosen format and then (if needed) convert again to the output device’s format.

## 11. Development Roadmap and Milestones

We will develop WaveBridge in iterative phases, verifying each before proceeding. Phases may overlap slightly, but we list them linearly:

1. **Phase 1 – Audio Session Enumeration (this phase):**  
   - Enumerate and display audio sessions (processes).  
   - Show them in UI (or a console app) and handle dynamic updates.  
   *Acceptance:* Running the app with Chrome/Spotify playing should list both processes with their PIDs. Starting/stopping a video/music should dynamically add/remove them in the list. Selection state can be toggled.  

2. **Phase 2 – Application Loopback Capture:**  
   - Implement WASAPI process-loopback capture for a single app.  
   - Capture data and write to a WAV file (for testing).  
   - Allow multiple apps (start one thread per app).  
   *Acceptance:* Selecting two apps and “starting capture” should produce two WAV files (e.g. `capture_chrome.wav`, `capture_spotify.wav`). Each file should contain only the respective app’s audio, verified by playback. Stopping one capture should not affect the other.  

3. **Phase 3 – Microphone Capture:**  
   - Enumerate input devices, allow selection.  
   - Capture mic audio and test by writing to a file.  
   - Mute/unmute and gain control (non-destructive to other streams).  
   *Acceptance:* With mixer off, capturing mic alone and speaking should record voice to file. Changing mic gain should scale volume. Muting mic should produce silence.  

4. **Phase 4 – Audio Mixing Core:**  
   - Integrate app and mic captures into a mixing engine.  
   - Apply per-source gain/mute and a master gain.  
   - Implement mixing, limiting, and meters.  
   - Do *not* output yet to virtual device. Output could be to system speakers for testing.  
   *Acceptance:* With two sources playing, mixed output (recorded or monitored) should contain both signals at their set volumes. Individual volume sliders should only affect that source. Clipping should be limited.  

5. **Phase 5 – Virtual Microphone Output:**  
   - Integrate with a virtual cable or driver.  
   - Output the mixed stream to a new virtual device.  
   - Other apps (e.g. Zoom, Voice Recorder) should see “WaveBridge Virtual Mic”.  
   *Acceptance:* In a separate program (Discord or Zoom), select the WaveBridge virtual mic. Speak and play media in sources; all audio should go into Discord. Test by recording from the virtual mic with another app.  

6. **Phase 6 – Headphone Monitoring:**  
   - Add optional monitoring: write the mixed stream also to a selected real output device.  
   - Ensure no feedback loops.  
   *Acceptance:* If “monitoring” is enabled, the user hears the mixed audio in headphones. Disabling it silences headphones while keeping virtual mic alive.  

7. **Phase 7 – WPF Desktop UI:**  
   - Build the full UI with source list, controls, meters, device selection, start/stop, etc.  
   - Hook up commands to the engine via IPC.  
   - Refine UX (icons, layout).  
   *Acceptance:* The UI reflects engine status. Adjusting sliders instantly changes levels. Starting/stopping the mixer works. Meters animate in sync with sound.  

8. **Phase 8 – Profiles, Settings, Polish:**  
   - Implement save/load of profiles (JSON or similar).  
   - Allow sample-rate selection and device selection (virtual out, mic, monitor).  
   - Add help tooltips and error handling for missing devices.  
   *Acceptance:* After saving a profile, closing and re-opening app, loading it should restore all settings. UI updates accordingly. Changing sample rate restarts engine with new rate.  

9. **Phase 9 – Testing and Release:**  
   - Perform stress and latency testing. Optimize buffer sizes and thread priorities.  
   - Test edge cases (device disconnects, too many sources, different audio hardware).  
   - Prepare installer including any virtual driver or instructions (see below).  
   - Write user documentation.  
   *Acceptance:* The app runs stably on Windows 11 (x64). Audio is glitch-free. All listed features work as specified. Provide example scenarios.  

Each phase has clear deliverables and tests. We will not proceed to UI or profiles until core audio mixing is stable. This ensures a strong foundation.

## 12. Development Environment

- **Languages:** C++17 (or later) for the audio engine, C# with .NET (6/7) and WPF for UI.  
- **Build:** Use CMake for C++ (Visual Studio 2022 Community with Windows 11 SDK). For the UI, Visual Studio .NET build.  
- **Testing:** Use GoogleTest (C++) or equivalent for engine unit tests (e.g. buffer mixing).  
- **Tools:** WASAPI headers (audioclient.h, audiopolicy.h), Windows SDK. For driver work (Phase 5+), Windows Driver Kit (WDK).

## 13. Repository Structure (example)

```
WaveBridge/
│
├── src/
│   ├── AudioEngine/            (C++ audio engine project)
│   │   ├── Capture/            (WASAPI capture code)
│   │   │   ├── AppCapture.cpp
│   │   │   └── MicCapture.cpp
│   │   ├── Mixer/              (mixing, resampling, limiting)
│   │   │   ├── AudioMixer.cpp
│   │   │   └── Resampler.cpp
│   │   ├── Output/             (virtual device and monitor output)
│   │   │   ├── VirtualOutput.cpp
│   │   │   └── MonitorOutput.cpp
│   │   ├── IPC/                (named pipe server/client)
│   │   │   └── PipeServer.cpp
│   │   └── AudioEngine.cpp     (main engine logic)
│   │
│   ├── Desktop/WaveBridge.UI/  (C# WPF UI project)
│   │   ├── Views/
│   │   ├── ViewModels/
│   │   ├── Models/
│   │   └── App.xaml
│   │
│   └── VirtualDriver/          (placeholder for future driver code)
│
├── profiles/                  (saved profile JSON files)
│
├── tests/                     (unit/integration tests)
│
├── docs/
│   ├── ARCHITECTURE.md
│   ├── API.md
│   └── USERGUIDE.md
│
├── CMakeLists.txt
└── README.md
```

## 14. Acceptance Criteria

We will validate with these tests and metrics:

- **Application discovery:** Apps playing audio (Chrome, Spotify, etc.) appear in the UI list with correct names and active/inactive state.  
- **Capture correctness:** Recording each source individually yields only that app’s sound. Playing multiple sources mixes them.  
- **Independence:** Muting one source does not mute others. Disabling Chrome capture while Spotify plays should not disturb Spotify.  
- **Microphone:** Captures voice with correct gain. Muting it or unplugging the mic only removes the voice, preserving apps’ audio.  
- **Volume controls:** Changing a source’s slider dynamically changes its level in the output. Master volume affects overall loudness.  
- **Latency:** End-to-end delay (source→virtual mic) is reasonably low (ideally <50 ms). We will measure this using loopback tests or latency utilities.  
- **Meter accuracy:** Level meters roughly follow actual audio intensity (peaks when sound plays, zero on silence).  
- **Virtual mic operation:** Other applications see “WaveBridge Virtual Mic” (or configured name) as an input. Audio sent there matches the mix.  
- **Monitoring:** When enabled, the mixed audio is heard on the selected output device in real time (with minimal delay). Disabling it stops headphone output without affecting the virtual mic.  
- **Profiles:** Saving a profile and reloading reproduces the same configuration.  
- **Stability:** Engine runs without glitches or crashes during continuous use. Starting/stopping the mixer multiple times behaves predictably.  
- **Error handling:** If a device is disconnected (mic or output), the engine stops that stream and notifies the UI without freezing.  

## 15. Risk Register

We identify potential risks and mitigations:

- **Duplicate capture (parent/child):** If user selects a process and also its child, audio may be double-captured. *Mitigation:* The UI will detect and prevent selecting overlapping process trees. Document that limitation, or modify engine to filter duplicates (complex).  
- **Clock drift/sync issues:** Independent capture streams may drift. *Mitigation:* Use engine timestamps and resample alignment. Keep processing buffer small and periodic to minimize drift.  
- **Audio glitches under load:** High CPU or too many sources may cause underruns. *Mitigation:* Optimize processing (use floats, avoid locks in audio path). If needed, limit max sources (8?). Use high-priority thread for audio.  
- **Microphone feedback:** If monitor output is not silenced, mic may pick up speaker sound. *Mitigation:* Advise user to use headphones. Also, treat monitor output as separate and do not feed it back.  
- **Virtual driver complexity:** Implementing a driver is hard, and driver signing is a hurdle. *Mitigation:* Start with a user-installable virtual cable (VB-Cable). If we later bundle a driver, ensure code signing (requires certificate). Document driver installation steps.  
- **Licensing of virtual cable:** If relying on VB-Cable or VAC, must respect their license. *Mitigation:* Include a disclaimer that users must obtain/install their own virtual audio device; do not ship non-free driver without license.  
- **Process identification:** PIDs change and executable names may not be unique (e.g. multiple chrome.exe). *Mitigation:* Store full path + a count or session ID if needed. On matching profile, try to match by path. Warn user if ambiguous.  
- **WASAPI limitations:** Process-loopback requires Windows 10 build 20348+. Older systems won’t work. *Mitigation:* Detect Windows version and disable app-selection, or fall back to system loopback (if needed). For Windows 11 (given), it’s fine.  
- **Device invalidation:** If the user changes default audio device mid-mix, existing `IAudioClient` may report `AUDCLNT_E_DEVICE_INVALIDATED`. *Mitigation:* Catch this, re-enumerate devices, and restart streams gracefully.  
- **High latency perception:** A 10 ms buffer does not guarantee 10 ms latency. *Mitigation:* Measure actual latency end-to-end. Optimize by minimizing internal buffering. If too high, consider increasing IAudioClient3 periodicity (advanced).  
- **Resource cleanup:** Stopping the mixer must release all COM objects. *Mitigation:* On stop, explicitly stop and release each IAudioClient and free buffers. Use RAII and careful shutdown sequence.  
- **Security (IPC):** Named pipes or similar could require proper permissions. *Mitigation:* Run engine and UI under same user context. Do not expose pipes network-wide, use local-only pipes.

By addressing these in design and testing, we minimize surprises late in development.

## 16. References

Key documentation and samples used in this plan:

- Microsoft WASAPI documentation and Core Audio Interfaces (audio sessions, endpoints).  
- “Application Loopback” sample (WASAPI process-loopback).  
- `AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK` enum (Win32 API).  
- IAudioSessionManager2 and session notification (Win32 API).  
- SysVAD Virtual Audio Device Driver Sample (Microsoft).  

Each cited reference provides authoritative guidance on the Windows audio APIs or driver framework and has been used to ensure the implementation plan is accurate. 

