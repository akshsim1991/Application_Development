using System.Windows;
using FeatherView.ViewModels;

namespace FeatherView.Views;

public partial class VideoAdjustWindow : Window
{
    private readonly VideoPlayerViewModel _vm;
    public VideoAdjustWindow(VideoPlayerViewModel vm) { InitializeComponent(); DataContext = _vm = vm; }
    private void Reset_Click(object sender, RoutedEventArgs e) => _vm.ResetAdjustments();
    private void Close_Click(object sender, RoutedEventArgs e) => Close();
}
