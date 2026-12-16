# WaveBridge Architecture

## Process Model
- **`WaveBridge.UI.exe` (C# WPF / .NET 4.8):** Presentation layer following MVVM (`MainViewModel`, `AppSourceViewModel`). Spawns `WaveBridge.Engine.exe` via `EngineProcessManager` and exchanges commands/events over a local Named Pipe (`PipeClient`).
- **`WaveBridge.Engine.exe` (C++20 / WASAPI):** Real-time audio host running MMCSS `"Pro Audio"` threads (`AvSetMmThreadCharacteristicsW`) completely isolated from UI GC pauses.

## Audio Dataflow
1. **Discovery (`SessionEnumerator`, `DeviceEnumerator`, `ProcessTree`):**
   - MTA COM watcher enumerates active `eRender` audio sessions and capture/render hardware endpoints.
   - `ProcessTree` tracks ancestor/descendant PIDs so overlapping parent/child trees cannot be double-captured.
2. **Capture (`AppCapture`, `MicCapture`):**
   - Each selected app uses `ActivateAudioInterfaceAsync` with `VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK` (`PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE`) and an explicit 32-bit float `WAVEFORMATEXTENSIBLE`.
   - Captured packets are converted to float and pushed wait-free into each `MixSource`'s SPSC `LockFreeRingBuffer<float>`.
3. **Mixing (`AudioMixer`, `PolyphaseResampler`, `SoftLimiter`, `MeterCalculator`):**
   - Runs on a 10 ms high-resolution waitable timer cadence.
   - Pulls from each source ring buffer, resamples (`44.1 / 48 / 96 kHz` + ring-buffer fill-level drift compensation), ramps gain/mute, sums to stereo float, applies soft-knee limiting, and computes RMS/peak meters (~33 Hz UI telemetry).
4. **Output (`WasapiRenderSink`, `VirtualOutput`, `MonitorOutput`):**
   - Each sink consumes from its own lock-free ring buffer on an event-driven WASAPI render thread, resampling if the endpoint mix format differs from the engine sample rate.
