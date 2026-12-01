using System.Windows;
using FeatherView.ViewModels;

namespace FeatherView.Views;

public partial class ConvertWindow : Window
{
    private readonly ConvertViewModel _vm;
    public ConvertWindow(ConvertViewModel vm)
    {
        InitializeComponent();
        DataContext = _vm = vm;
        for (int i = 0; i < ConvertViewModel.Sizes.Length; i++)
        {
            int idx = i;
            var r = new System.Windows.Controls.RadioButton { Content = ConvertViewModel.Sizes[i].Label, GroupName = "size", IsChecked = i == vm.SizeIndex };
            r.Checked += (_, _) => _vm.SizeIndex = idx;
            SizePanel.Children.Add(r);
        }
        Closing += (_, _) => _vm.CancelCommand.Execute(null);
    }
    private void Jpeg_Checked(object sender, RoutedEventArgs e) { if (_vm != null) _vm.FormatIndex = 0; }
    private void Png_Checked(object sender, RoutedEventArgs e) { if (_vm != null) _vm.FormatIndex = 1; }
    private void Show_Click(object sender, RoutedEventArgs e)
    {
        try { System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("explorer.exe", $"\"{_vm.FolderForExplorer}\"") { UseShellExecute = true }); } catch { }
    }
    private void Close_Click(object sender, RoutedEventArgs e) => Close();
}
