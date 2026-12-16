# WaveBridge IPC Protocol

Transport: Local-only Windows Named Pipe (`\\.\pipe\WaveBridge_IPC_<ui_pid>`, `PIPE_REJECT_REMOTE_CLIENTS`).  
Framing: `[4-byte uint32 little-endian length][UTF-8 JSON payload]`.

## Commands (UI -> Engine)
- `get_snapshot` — Request current `state`, `apps`, `devices`, `mic`, and `mixer` settings.
- `set_app_capture` (`pid`, `enabled`) — Enable or disable process-loopback capture for `pid`.
- `set_app_controls` (`pid`, `volume`, `muted`) — Update linear gain (`0.0–2.0`) and mute state.
- `set_mic_settings` (`deviceId`, `enabled`, `gain`, `muted`) — Configure microphone capture.
- `set_mixer_settings` (`masterVolume`, `masterMute`, `sampleRate`, `virtualOutputDeviceId`, `monitoringEnabled`, `monitorDeviceId`, `monitorVolume`) — Update master/output/monitoring settings.
- `start_mixer` / `stop_mixer` — Start or stop the mixing pipeline.
- `shutdown` — Cleanly stop the engine and exit.

## Events (Engine -> UI)
- `snapshot` — Full initial state response.
- `apps_updated` — Updated list of discovered audio-session applications.
- `devices_updated` — Updated list of render/capture audio endpoints.
- `meter_frame` — Throttled (~33 Hz) array of `{ sourceId, rmsL, rmsR, peakL, peakR, clipped }`.
- `engine_state` — `{ state: "Stopped" | "Starting" | "Running" | "Error" }`.
- `error` / `ack` — Command acknowledgments and error notifications.
