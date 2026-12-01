using System.Diagnostics;
using System.Windows;
using FeatherView.Core.Settings;

namespace FeatherView.Views;

public partial class SettingsWindow : Window
{
    private readonly Func<Task> _checkNow, _installEngine;
    public AppSettings Edited { get; }

    public SettingsWindow(AppSettings settings, Func<Task> checkNow, string engineStatus, Func<Task> installEngine)
    {
        InitializeComponent();
        Edited = settings; _checkNow = checkNow; _installEngine = installEngine; DataContext = settings;
        EngineStatus.Text = engineStatus;
        foreach (var r in new[] { Web2160, Web1080, Web720, Web480, Web0 }) r.IsChecked = int.Parse((string)r.Tag) == settings.WebVideoMaxHeight;
    }

    private async void InstallEngine_Click(object sender, RoutedEventArgs e)
    {
        var b = (System.Windows.Controls.Button)sender; b.IsEnabled = false;
        try { await _installEngine(); } finally { b.IsEnabled = true; }
    }

    private void ExportSettings_Click(object sender, RoutedEventArgs e)
    {
        var d = new Microsoft.Win32.SaveFileDialog { Title = "Export settings", Filter = "Feather View settings|*.json", FileName = "FeatherView-settings.json" };
        if (d.ShowDialog(this) != true) return;
        try { SettingsTransfer.Export(Edited, d.FileName); MessageBox.Show(this, "Settings saved.", "Feather View"); }
        catch (Exception ex) when (ex is System.IO.IOException or UnauthorizedAccessException) { MessageBox.Show(this, "The file could not be written.", "Feather View"); }
    }

    private void ImportSettings_Click(object sender, RoutedEventArgs e)
    {
        var d = new Microsoft.Win32.OpenFileDialog { Title = "Import settings", Filter = "Feather View settings|*.json|All files|*.*" };
        if (d.ShowDialog(this) != true) return;
        var imported = SettingsTransfer.Import(d.FileName);
        if (imported == null) { MessageBox.Show(this, "That is not a Feather View settings file.", "Feather View"); return; }
        foreach (var p in typeof(AppSettings).GetProperties().Where(p => p.CanWrite && p.GetIndexParameters().Length == 0
                 && p.Name is not (nameof(AppSettings.OpenSubtitlesPasswordProtected) or nameof(AppSettings.OpenWithRegisteredFor) or nameof(AppSettings.RecentFiles) or nameof(AppSettings.Favorites))))
            p.SetValue(Edited, p.GetValue(imported));
        DataContext = null; DataContext = Edited;           // show the imported values
        MessageBox.Show(this, "Settings imported. Press Save to keep them.", "Feather View");
    }

    private void WebQuality_Click(object sender, RoutedEventArgs e)
    {
        if (sender is System.Windows.Controls.RadioButton { Tag: string t }) Edited.WebVideoMaxHeight = int.Parse(t);
    }

    private void Save_Click(object sender, RoutedEventArgs e) => DialogResult = true;
    private void Cancel_Click(object sender, RoutedEventArgs e) => DialogResult = false;
    private async void CheckNow_Click(object sender, RoutedEventArgs e)
    {
        var b = (System.Windows.Controls.Button)sender; b.IsEnabled = false;
        try { await _checkNow(); } finally { b.IsEnabled = true; }
    }
    private void DefaultApps_Click(object sender, RoutedEventArgs e)
    {
        try { Process.Start(new ProcessStartInfo("ms-settings:defaultapps") { UseShellExecute = true }); } catch { }
    }
}
