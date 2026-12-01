using System.Windows;
using FeatherView.Services;
using FeatherView.ViewModels;

namespace FeatherView.Views;

public partial class VideoToolsWindow : Window
{
    private readonly VideoToolsViewModel _vm;
    public VideoToolsWindow(VideoToolsViewModel vm)
    {
        InitializeComponent();
        DataContext = _vm = vm;
        Closing += (_, _) => _vm.CancelCommand.Execute(null);
    }

    private void SetMode(int mode)
    {
        if (_vm == null) return;
        _vm.ModeIndex = mode;
        TimesPanel.Visibility = mode == 1 ? Visibility.Collapsed : Visibility.Visible;
        CutPanel.Visibility = mode == 0 ? Visibility.Visible : Visibility.Collapsed;
        SoundPanel.Visibility = mode == 1 ? Visibility.Visible : Visibility.Collapsed;
        GifPanel.Visibility = mode == 2 ? Visibility.Visible : Visibility.Collapsed;
    }
    private void Cut_Checked(object sender, RoutedEventArgs e) => SetMode(0);
    private void Sound_Checked(object sender, RoutedEventArgs e) => SetMode(1);
    private void Gif_Checked(object sender, RoutedEventArgs e) => SetMode(2);
    private void Show_Click(object sender, RoutedEventArgs e) { if (_vm.OutputPath != null) FileOperations.ShowInExplorer(_vm.OutputPath); }
    private void Close_Click(object sender, RoutedEventArgs e) => Close();
}
