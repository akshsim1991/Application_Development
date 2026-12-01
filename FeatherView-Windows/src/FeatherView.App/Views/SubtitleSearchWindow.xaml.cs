using System.Windows;
using System.Windows.Input;
using FeatherView.ViewModels;

namespace FeatherView.Views;

public partial class SubtitleSearchWindow : Window
{
    private readonly SubtitleSearchViewModel _vm;
    public SubtitleSearchWindow(SubtitleSearchViewModel vm)
    {
        InitializeComponent();
        DataContext = _vm = vm;
        PasswordBox.Password = vm.Password;
    }
    private void Password_Changed(object sender, RoutedEventArgs e) => _vm.Password = PasswordBox.Password;
    private void Close_Click(object sender, RoutedEventArgs e) => Close();
    private void List_DoubleClick(object sender, MouseButtonEventArgs e) { if (_vm.Selected != null) _vm.DownloadCommand.Execute(null); }
}
