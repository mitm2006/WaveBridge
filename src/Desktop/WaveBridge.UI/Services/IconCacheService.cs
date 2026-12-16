using System;
using System.Collections.Concurrent;
using System.Drawing;
using System.IO;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace WaveBridge.UI.Services
{
    public class IconCacheService
    {
        private readonly ConcurrentDictionary<string, ImageSource> _cache =
            new ConcurrentDictionary<string, ImageSource>(StringComparer.OrdinalIgnoreCase);

        public ImageSource GetIconForExecutable(string exePath)
        {
            if (string.IsNullOrWhiteSpace(exePath))
            {
                return null;
            }

            return _cache.GetOrAdd(exePath, path =>
            {
                try
                {
                    if (!File.Exists(path))
                    {
                        return null;
                    }
                    using (Icon icon = Icon.ExtractAssociatedIcon(path))
                    {
                        if (icon == null)
                        {
                            return null;
                        }
                        BitmapSource src = Imaging.CreateBitmapSourceFromHIcon(
                            icon.Handle,
                            Int32Rect.Empty,
                            BitmapSizeOptions.FromWidthAndHeight(24, 24));
                        src.Freeze();
                        return src;
                    }
                }
                catch
                {
                    return null;
                }
            });
        }
    }
}
