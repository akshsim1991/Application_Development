using System.Windows;
using FeatherView.Core.Media;
using FeatherView.Core.Settings;
using FeatherView.Core.Updates;
using FeatherView.Views;
using Microsoft.Win32;

namespace FeatherView.Services;

public sealed class WpfDialogService : IDialogService
{
    private readonly ThemeService _theme;
    private ProgressWindow? _progress;

    public WpfDialogService(ThemeService theme) { _theme = theme; }

    private static Window? Owner => Application.Current?.MainWindow is { IsVisible: true } w ? w : null;

    private T Prepare<T>(T w) where T : Window { w.Owner = Owner; _theme.ApplyToWindow(w); return w; }

    public bool Confirm(string title, string message, string confirmText = "OK") =>
        Prepare(new MessageWindow(title, message, confirmText, showCancel: true)).ShowDialog() == true;

    public void Info(string title, string message) => Prepare(new MessageWindow(title, message, "OK", showCancel: false)).ShowDialog();
    public void Error(string title, string message) => Prepare(new MessageWindow(title, message, "OK", showCancel: false)).ShowDialog();

    public string? PickFile()
    {
        var exts = string.Join(";", MediaTypes.ImageExtensions.Concat(MediaTypes.VideoExtensions).Select(e => "*" + e));
        var dlg = new OpenFileDialog { Title = "Open photo or video", Filter = $"Photos and videos|{exts}|All files|*.*" };
        return dlg.ShowDialog(Owner) == true ? dlg.FileName : null;
    }

    public string? PickFile(string title, string filter)
    {
        var dlg = new OpenFileDialog { Title = title, Filter = filter };
        return dlg.ShowDialog(Owner) == true ? dlg.FileName : null;
    }

    public string? Prompt(string title, string message, string defaultValue)
    {
        var w = Prepare(new PromptWindow(title, message, defaultValue));
        return w.ShowDialog() == true ? w.Value : null;
    }

    public string? PickFolder()
    {
        var dlg = new OpenFolderDialog { Title = "Open folder" };
        return dlg.ShowDialog(Owner) == true ? dlg.FolderName : null;
    }

    public AppSettings? ShowSettings(AppSettings current, Func<Task> checkUpdatesNow, string engineStatus, Func<Task> installEngine)
    {
        var w = Prepare(new SettingsWindow(current, checkUpdatesNow, engineStatus, installEngine));
        return w.ShowDialog() == true ? w.Edited : null;
    }

    public UpdateChoice AskUpdate(UpdateManifest manifest, string currentVersion, long? downloadBytes)
    {
        var w = Prepare(new UpdateWindow(manifest, currentVersion, downloadBytes));
        w.ShowDialog();
        return w.Choice;
    }

    public void ShowConvert(FeatherView.ViewModels.ConvertViewModel vm) => Prepare(new ConvertWindow(vm)).ShowDialog();
    public void ShowVideoEdit(FeatherView.ViewModels.VideoEditViewModel vm) => Prepare(new VideoEditWindow(vm)).ShowDialog();
    public FeatherView.Core.Imaging.CropBox? PickCrop(System.Windows.Media.Imaging.BitmapSource frame, string title)
    {
        var w = Prepare(new CropWindow(frame, title));
        w.Owner = System.Windows.Application.Current.Windows.OfType<Window>().FirstOrDefault(x => x.IsActive) ?? Owner;   // above the video editor that asked
        w.ShowDialog();
        return w.Result;
    }
    public void ShowVideoTools(FeatherView.ViewModels.VideoToolsViewModel vm) => Prepare(new VideoToolsWindow(vm)).ShowDialog();
    public void ShowDuplicates(FeatherView.ViewModels.DuplicatesViewModel vm) => Prepare(new DuplicatesWindow(vm)).ShowDialog();
    public void ShowBatchRename(FeatherView.ViewModels.BatchRenameViewModel vm) => Prepare(new BatchRenameWindow(vm)).ShowDialog();
    public string? ShowCrop(FeatherView.Core.Media.MediaFile file)
    {
        var w = Prepare(new CropWindow(file));
        w.ShowDialog();
        return w.SavedPath;
    }
    public void ShowShortcuts() => Prepare(new ShortcutsWindow()).ShowDialog();

    public void ShowMerge(FeatherView.ViewModels.MergeViewModel vm) => Prepare(new MergeWindow(vm)).ShowDialog();

    public IProgress<double> ShowDownloadProgress(string title, Action cancel)
    {
        _progress = Prepare(new ProgressWindow(title, cancel));
        _progress.Show();
        var p = _progress;
        return new Progress<double>(v => p.SetProgress(v));
    }

    public void CloseDownloadProgress() { _progress?.Close(); _progress = null; }
}
