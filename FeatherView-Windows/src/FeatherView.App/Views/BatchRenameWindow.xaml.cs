using System.Windows;
using FeatherView.ViewModels;

namespace FeatherView.Views;

public partial class BatchRenameWindow : Window
{
    private readonly BatchRenameViewModel _vm;
    public BatchRenameWindow(BatchRenameViewModel vm) { InitializeComponent(); DataContext = _vm = vm; }
    private void Case0_Checked(object sender, RoutedEventArgs e) { if (_vm != null) _vm.CaseIndex = 0; }
    private void Case1_Checked(object sender, RoutedEventArgs e) { if (_vm != null) _vm.CaseIndex = 1; }
    private void Case2_Checked(object sender, RoutedEventArgs e) { if (_vm != null) _vm.CaseIndex = 2; }
    private void Close_Click(object sender, RoutedEventArgs e) => Close();
}
