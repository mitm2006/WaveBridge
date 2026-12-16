using System;
using System.Globalization;
using System.Windows;
using System.Windows.Data;
using System.Windows.Media;

namespace WaveBridge.UI.Converters
{
    public class BoolToVisibilityConverter : IValueConverter
    {
        public bool Invert { get; set; }

        public object Convert(object value, Type targetType, object parameter, CultureInfo culture)
        {
            bool flag = value is bool && (bool)value;
            if (Invert) flag = !flag;
            return flag ? Visibility.Visible : Visibility.Collapsed;
        }

        public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture)
        {
            return value is Visibility && (Visibility)value == Visibility.Visible;
        }
    }

    public class InverseBoolConverter : IValueConverter
    {
        public object Convert(object value, Type targetType, object parameter, CultureInfo culture)
        {
            return !(value is bool && (bool)value);
        }

        public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture)
        {
            return !(value is bool && (bool)value);
        }
    }

    public class LinearGainToDisplayConverter : IValueConverter
    {
        public object Convert(object value, Type targetType, object parameter, CultureInfo culture)
        {
            double gain = System.Convert.ToDouble(value, CultureInfo.InvariantCulture);
            int pct = (int)Math.Round(gain * 100.0);
            if (gain <= 0.0001)
            {
                return "0% (-inf dB)";
            }
            double db = 20.0 * Math.Log10(gain);
            return string.Format(CultureInfo.InvariantCulture, "{0}% ({1:+0.0;-0.0;0.0} dB)", pct, db);
        }

        public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture)
        {
            return Binding.DoNothing;
        }
    }

    public class PlayingStateBrushConverter : IValueConverter
    {
        private static readonly SolidColorBrush PlayingBrush = new SolidColorBrush(Color.FromRgb(16, 185, 129));
        private static readonly SolidColorBrush IdleBrush = new SolidColorBrush(Color.FromRgb(100, 116, 139));

        public object Convert(object value, Type targetType, object parameter, CultureInfo culture)
        {
            bool playing = value is bool && (bool)value;
            return playing ? PlayingBrush : IdleBrush;
        }

        public object ConvertBack(object value, Type targetType, object parameter, CultureInfo culture)
        {
            return Binding.DoNothing;
        }
    }
}
