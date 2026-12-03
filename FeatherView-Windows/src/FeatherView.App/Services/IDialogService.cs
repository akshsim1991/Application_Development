using FeatherView.Core.Settings;
using FeatherView.Core.Updates;

namespace FeatherView.Services;

public enum UpdateChoice { UpdateNow, Later, SkipVersion }

/// <summary>Everything the view-models need from the UI, behind an interface so logic stays out of windows.</summary>
public interface IDialogService
{
    bool Confirm(string title, string message, string confirmText = "OK");
    void Info(string title, string message);
    void Error(string title, string message);
    string? PickFile();
    string? PickFile(string title, string filter);
    string? Prompt(string title, string message, string defaultValue);
    string? PickFolder();
    AppSettings? ShowSettings(AppSettings current, Func<Task> checkUpdatesNow, string engineStatus, Func<Task> installEngine);
    UpdateChoice AskUpdate(UpdateManifest manifest, string currentVersion, long? downloadBytes);
    void ShowMerge(FeatherView.ViewModels.MergeViewModel vm);
    void ShowConvert(FeatherView.ViewModels.ConvertViewModel vm);
    void ShowShortcuts();
    string? ShowCrop(FeatherView.Core.Media.MediaFile file);
    void ShowVideoEdit(FeatherView.ViewModels.VideoEditViewModel vm);
    FeatherView.Core.Imaging.CropBox? PickCrop(System.Windows.Media.Imaging.BitmapSource frame, string title);
    void ShowVideoTools(FeatherView.ViewModels.VideoToolsViewModel vm);
    void ShowDuplicates(FeatherView.ViewModels.DuplicatesViewModel vm);
    void ShowBatchRename(FeatherView.ViewModels.BatchRenameViewModel vm);
    IProgress<double> ShowDownloadProgress(string title, Action cancel);
    void CloseDownloadProgress();
}
