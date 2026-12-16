using System;
using System.Windows.Media;
using WaveBridge.UI.Models;

namespace WaveBridge.UI.ViewModels
{
    public class AppSourceViewModel : ObservableObject
    {
        private readonly Action<AppSourceViewModel> _onSelectionChanged;
        private readonly Action<AppSourceViewModel> _onControlsChanged;

        private bool _selected;
        private bool _isPlaying;
        private bool _isCapturing;
        private bool _blockedByAncestor;
        private double _volume = 1.0;
        private bool _muted;
        private double _rmsL;
        private double _rmsR;
        private double _peakL;
        private double _peakR;
        private ImageSource _icon;
        private bool _suppressCallbacks;

        public AppSourceViewModel(AppSourceModel model,
                                  ImageSource icon,
                                  Action<AppSourceViewModel> onSelectionChanged,
                                  Action<AppSourceViewModel> onControlsChanged)
        {
            Pid = model.Pid;
            ParentPid = model.ParentPid;
            AppName = model.AppName ?? string.Empty;
            DisplayName = model.DisplayName ?? AppName;
            ExePath = model.ExePath ?? string.Empty;
            _icon = icon;
            _onSelectionChanged = onSelectionChanged;
            _onControlsChanged = onControlsChanged;
            UpdateFromModel(model);
        }

        public uint Pid { get; private set; }
        public uint ParentPid { get; private set; }
        public string AppName { get; private set; }
        public string DisplayName { get; private set; }
        public string ExePath { get; private set; }

        public ImageSource Icon
        {
            get { return _icon; }
            set { SetProperty(ref _icon, value); }
        }

        public bool Selected
        {
            get { return _selected; }
            set
            {
                if (SetProperty(ref _selected, value) && !_suppressCallbacks && _onSelectionChanged != null)
                {
                    _onSelectionChanged(this);
                }
            }
        }

        public bool IsPlaying
        {
            get { return _isPlaying; }
            set { SetProperty(ref _isPlaying, value); }
        }

        public bool IsCapturing
        {
            get { return _isCapturing; }
            set { SetProperty(ref _isCapturing, value); }
        }

        public bool BlockedByAncestor
        {
            get { return _blockedByAncestor; }
            set
            {
                if (SetProperty(ref _blockedByAncestor, value))
                {
                    OnPropertyChanged("CanToggleCapture");
                }
            }
        }

        public bool CanToggleCapture
        {
            get { return !BlockedByAncestor || Selected; }
        }

        public double Volume
        {
            get { return _volume; }
            set
            {
                if (SetProperty(ref _volume, value) && !_suppressCallbacks && _onControlsChanged != null)
                {
                    _onControlsChanged(this);
                }
            }
        }

        public bool Muted
        {
            get { return _muted; }
            set
            {
                if (SetProperty(ref _muted, value) && !_suppressCallbacks && _onControlsChanged != null)
                {
                    _onControlsChanged(this);
                }
            }
        }

        public double RmsL { get { return _rmsL; } set { SetProperty(ref _rmsL, value); } }
        public double RmsR { get { return _rmsR; } set { SetProperty(ref _rmsR, value); } }
        public double PeakL { get { return _peakL; } set { SetProperty(ref _peakL, value); } }
        public double PeakR { get { return _peakR; } set { SetProperty(ref _peakR, value); } }

        public void UpdateFromModel(AppSourceModel model)
        {
            _suppressCallbacks = true;
            try
            {
                Selected = model.Selected;
                IsPlaying = model.IsPlaying;
                IsCapturing = model.IsCapturing;
                BlockedByAncestor = model.BlockedByAncestor;
            }
            finally
            {
                _suppressCallbacks = false;
            }
        }

        public void ApplyControlsSilently(double volume, bool muted, bool selected)
        {
            _suppressCallbacks = true;
            try
            {
                Volume = volume;
                Muted = muted;
                Selected = selected;
            }
            finally
            {
                _suppressCallbacks = false;
            }
        }

        public void ResetMeters()
        {
            RmsL = 0;
            RmsR = 0;
            PeakL = 0;
            PeakR = 0;
        }
    }
}
