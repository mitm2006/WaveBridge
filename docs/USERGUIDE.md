# WaveBridge User Guide

## Prerequisites
- **Windows 11 (x64)** (or Windows 10 build 20348+ for per-app process loopback).
- **Virtual Audio Cable:** Install [VB-Audio VB-Cable](https://vb-audio.com/Cable/) (or another virtual audio cable driver) so other applications (Discord, Zoom, OBS) see a virtual microphone input (`CABLE Output`).

## Quick Start
1. Launch `WaveBridge.UI.exe`.
2. In **Master & Virtual Mic**, select your virtual cable playback device (e.g., `CABLE Input (VB-Audio Virtual Cable)`).
3. Check the applications you want to route into the mix under **Application Audio Sources** and adjust their volume sliders or Mute toggles.
4. Optionally check **Microphone Input**, choose your physical mic, and set its gain.
5. Optionally enable **Headphone Monitoring** and pick your headphones (never select your microphone or virtual cable output to avoid feedback).
6. Click **Start Mixer**.
7. In Discord, Zoom, or OBS, select `CABLE Output (VB-Audio Virtual Cable)` as your Microphone input.

## Profiles
- Enter a name in the **Profiles** panel and click **Save** to store configurations to `%AppData%\WaveBridge\profiles\`.
- Loading a profile restores master volume, sample rate, devices, mic settings, and matches saved application executable paths (if an app isn't running yet, WaveBridge automatically binds it once started).
