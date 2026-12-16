using System;
using System.ComponentModel;
using System.Windows;
using WaveBridge.UI.ViewModels;

namespace WaveBridge.UI.Views
{
    public partial class MainWindow : Window
    {
        private readonly MainViewModel _viewModel;
        private bool _closingHandled;

        public MainWindow()
        {
            InitializeComponent();
            _viewModel = new MainViewModel(Dispatcher);
            DataContext = _viewModel;
            Loaded += OnLoaded;
            Closing += OnClosing;
        }

        private async void OnLoaded(object sender, RoutedEventArgs e)
        {
            await _viewModel.InitializeAsync();
        }

        private async void OnClosing(object sender, CancelEventArgs e)
        {
            if (_closingHandled)
            {
                return;
            }
            _closingHandled = true;
            e.Cancel = true;
            await _viewModel.ShutdownAsync();
            _viewModel.Dispose();
            Close();
        }
    }
}
