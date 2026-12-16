using System;
using System.Collections.Generic;

namespace WaveBridge.UI.Models
{
    public class AppSourceModel
    {
        public uint Pid { get; set; }
        public uint ParentPid { get; set; }
        public string AppName { get; set; }
        public string DisplayName { get; set; }
        public string ExePath { get; set; }
        public bool IsPlaying { get; set; }
        public bool Selected { get; set; }
        public bool IsCapturing { get; set; }
        public bool BlockedByAncestor { get; set; }
    }

    public class AudioDeviceModel
    {
        public string Id { get; set; }
        public string FriendlyName { get; set; }
        public string Flow { get; set; } // "render" or "capture"
        public bool IsDefault { get; set; }
        public bool IsVirtualCable { get; set; }

        public string DisplayLabel
        {
            get
            {
                if (IsVirtualCable) return FriendlyName + " [Virtual]";
                if (IsDefault) return FriendlyName + " (Default)";
                return FriendlyName;
            }
        }

        public override string ToString()
        {
            return DisplayLabel ?? FriendlyName ?? Id ?? string.Empty;
        }
    }

    public class MeterSample
    {
        public uint SourceId { get; set; }
        public float RmsL { get; set; }
        public float RmsR { get; set; }
        public float PeakL { get; set; }
        public float PeakR { get; set; }
        public bool Clipped { get; set; }
    }

    public class ProfileAppEntry
    {
        public string processPath { get; set; }
        public double volume { get; set; }
        public bool muted { get; set; }
        public bool enabled { get; set; }
    }

    public class ProfileMicEntry
    {
        public string deviceId { get; set; }
        public double gain { get; set; }
        public bool muted { get; set; }
        public bool enabled { get; set; }
    }

    public class MixerProfile
    {
        public string profileName { get; set; }
        public double masterVolume { get; set; }
        public bool masterMute { get; set; }
        public int sampleRate { get; set; }
        public string virtualOutputDeviceId { get; set; }
        public bool monitoringEnabled { get; set; }
        public string monitorDeviceId { get; set; }
        public double monitorVolume { get; set; }
        public List<ProfileAppEntry> applications { get; set; }
        public ProfileMicEntry microphone { get; set; }

        public MixerProfile()
        {
            masterVolume = 1.0;
            sampleRate = 48000;
            monitorVolume = 1.0;
            applications = new List<ProfileAppEntry>();
            microphone = new ProfileMicEntry { gain = 1.0 };
        }
    }
}
