using System.Collections.ObjectModel;
using System.IO;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Media;
using FeatherView.Core.Mvvm;
using FeatherView.Services;

namespace FeatherView.ViewModels;

/// <summary>Logic of "Resize / convert pictures": makes smaller or converted copies in a folder of your choice.</summary>
public sealed class ConvertViewModel : ObservableObject
{
    public static readonly (string Label, int Edge)[] Sizes = { ("Original size", 0), ("4K (3840 px)", 3840), ("QHD (2560 px)", 2560), ("Full HD (1920 px)", 1920), ("HD (1280 px)", 1280), ("Small (800 px)", 800) };
    private readonly IDialogService _dialogs;
    private readonly ILog _log;
    private CancellationTokenSource? _cts;
    private string _outputFolder, _status = "";
    private double _progress;
    private bool _running, _done;

    public ConvertViewModel(IEnumerable<MediaFile> files, IDialogService dialogs, ILog log)
    {
        _dialogs = dialogs; _log = log;
        Files = files.Where(f => f.Kind == MediaKind.Image).ToList();
        _outputFolder = Path.Combine(Path.GetDirectoryName(Files[0].Path) ?? "", "Feather View exports");
        StartCommand = new AsyncRelayCommand(StartAsync, ex => { _log.Error("Export failed", ex); Status = "Something went wrong: " + ex.Message; Running = false; });
        CancelCommand = new RelayCommand(() => _cts?.Cancel(), () => Running);
        BrowseCommand = new RelayCommand(() => { var p = _dialogs.PickFolder(); if (p != null) OutputFolder = p; }, () => !Running);
    }

    public IReadOnlyList<MediaFile> Files { get; }
    public string Summary => $"{Files.Count} picture{(Files.Count == 1 ? "" : "s")}";
    public string OutputFolder { get => _outputFolder; set => Set(ref _outputFolder, value); }
    public int FormatIndex { get; set; }          // 0 JPEG, 1 PNG
    public int SizeIndex { get; set; } = 3;       // Full HD
    public int Quality { get; set; } = 88;
    public string Status { get => _status; private set => Set(ref _status, value); }
    public double Progress { get => _progress; private set => Set(ref _progress, value); }
    public bool Running { get => _running; private set { if (Set(ref _running, value)) { OnPropertyChanged(nameof(CanEdit)); CancelCommand.RaiseCanExecuteChanged(); BrowseCommand.RaiseCanExecuteChanged(); } } }
    public bool Done { get => _done; private set { if (Set(ref _done, value)) OnPropertyChanged(nameof(CanEdit)); } }
    public bool CanEdit => !Running && !Done;
    public AsyncRelayCommand StartCommand { get; }
    public RelayCommand CancelCommand { get; }
    public RelayCommand BrowseCommand { get; }

    private async Task StartAsync()
    {
        if (Running || Done) return;
        var folder = OutputFolder.Trim();
        if (folder.Length == 0) { Status = "Choose a folder for the new pictures."; return; }
        var format = FormatIndex == 1 ? ExportFormat.Png : ExportFormat.Jpeg;
        int edge = Sizes[Math.Clamp(SizeIndex, 0, Sizes.Length - 1)].Edge, q = Quality;
        _cts = new CancellationTokenSource(); var ct = _cts.Token;
        Running = true; Progress = 0; Status = "Working...";
        int ok = 0, failed = 0;
        await Task.Run(() =>
        {
            for (int i = 0; i < Files.Count && !ct.IsCancellationRequested; i++)
            {
                try { ImageExport.Export(Files[i].Path, folder, format, edge, q); ok++; }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException or InvalidOperationException or System.Runtime.InteropServices.COMException) { failed++; _log.Warn($"Export failed ({ex.GetType().Name})."); }
                var p = (i + 1.0) / Files.Count;
                System.Windows.Application.Current.Dispatcher.BeginInvoke(new Action(() => Progress = p));
            }
        });
        Running = false;
        if (ct.IsCancellationRequested) { Status = $"Cancelled after {ok} picture{(ok == 1 ? "" : "s")}."; Done = ok > 0; return; }
        Done = true;
        Status = $"Done: {ok} picture{(ok == 1 ? "" : "s")} saved in {folder}" + (failed > 0 ? $" ({failed} could not be converted)" : "") + ". The originals were not changed.";
    }

    public string FolderForExplorer => OutputFolder;
}
