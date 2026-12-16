using System;
using System.Windows;
using System.Windows.Controls;

namespace WaveBridge.UI.Views.Controls
{
    public partial class LevelMeterControl : UserControl
    {
        public static readonly DependencyProperty RmsLProperty =
            DependencyProperty.Register("RmsL", typeof(double), typeof(LevelMeterControl),
                new PropertyMetadata(0.0, OnLevelChanged));

        public static readonly DependencyProperty RmsRProperty =
            DependencyProperty.Register("RmsR", typeof(double), typeof(LevelMeterControl),
                new PropertyMetadata(0.0, OnLevelChanged));

        public static readonly DependencyProperty PeakLProperty =
            DependencyProperty.Register("PeakL", typeof(double), typeof(LevelMeterControl),
                new PropertyMetadata(0.0, OnLevelChanged));

        public static readonly DependencyProperty PeakRProperty =
            DependencyProperty.Register("PeakR", typeof(double), typeof(LevelMeterControl),
                new PropertyMetadata(0.0, OnLevelChanged));

        public double RmsL { get { return (double)GetValue(RmsLProperty); } set { SetValue(RmsLProperty, value); } }
        public double RmsR { get { return (double)GetValue(RmsRProperty); } set { SetValue(RmsRProperty, value); } }
        public double PeakL { get { return (double)GetValue(PeakLProperty); } set { SetValue(PeakLProperty, value); } }
        public double PeakR { get { return (double)GetValue(PeakRProperty); } set { SetValue(PeakRProperty, value); } }

        public LevelMeterControl()
        {
            InitializeComponent();
            SizeChanged += (s, e) => UpdateVisuals();
        }

        private static void OnLevelChanged(DependencyObject d, DependencyPropertyChangedEventArgs e)
        {
            ((LevelMeterControl)d).UpdateVisuals();
        }

        private void UpdateVisuals()
        {
            double width = RootGrid.ActualWidth;
            if (width <= 0)
            {
                return;
            }

            LeftBar.Width = width * NormalizeDb(RmsL);
            RightBar.Width = width * NormalizeDb(RmsR);

            double pL = NormalizeDb(PeakL);
            double pR = NormalizeDb(PeakR);
            LeftPeakTick.Margin = new Thickness(Math.Max(0, width * pL - 2), 0, 0, 0);
            RightPeakTick.Margin = new Thickness(Math.Max(0, width * pR - 2), 0, 0, 0);
            LeftPeakTick.Visibility = pL > 0.01 ? Visibility.Visible : Visibility.Collapsed;
            RightPeakTick.Visibility = pR > 0.01 ? Visibility.Visible : Visibility.Collapsed;
        }

        private static double NormalizeDb(double linear)
        {
            if (linear <= 0.0005)
            {
                return 0.0;
            }
            double db = 20.0 * Math.Log10(linear);
            // Map [-60 dBFS, 0 dBFS] -> [0.0, 1.0]
            double norm = (db + 60.0) / 60.0;
            return Math.Max(0.0, Math.Min(1.0, norm));
        }
    }
}
