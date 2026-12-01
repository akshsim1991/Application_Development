using System.Windows;
using FeatherView.ViewModels;

namespace FeatherView.Views;

public partial class DuplicatesWindow : Window
{
    private readonly DuplicatesViewModel _vm;
    public DuplicatesWindow(DuplicatesViewModel vm) { InitializeComponent(); DataContext = _vm = vm; Closing += (_, _) => _vm.CancelCommand.Execute(null); }
    private void Exact_Checked(object sender, RoutedEventArgs e) { if (_vm == null) return; _vm.ModeIndex = 0; SimilarPanel.Visibility = Visibility.Collapsed; }
    private void Similar_Checked(object sender, RoutedEventArgs e) { if (_vm == null) return; _vm.ModeIndex = 1; SimilarPanel.Visibility = Visibility.Visible; }
    private void Close_Click(object sender, RoutedEventArgs e) => Close();
}
