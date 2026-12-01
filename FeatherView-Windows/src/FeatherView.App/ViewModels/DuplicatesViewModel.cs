using System.Collections.ObjectModel;
using System.IO;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Media;
using FeatherView.Core.Mvvm;
using FeatherView.Services;

namespace FeatherView.ViewModels;

public sealed class DupItemViewModel : ObservableObject
{
    private bool _marked;
    public DupItemViewModel(MediaFile file, bool marked) { File = file; _marked = marked; }
    public MediaFile File { get; }
    public string Name => File.Name;
    public string Folder => Path.GetDirectoryName(File.Path) ?? "";
    public string Info => $"{MainViewModel.FormatSize(File.Length)}  ·  {File.LastWriteUtc.ToLocalTime():g}";
    public bool Marked { get => _marked; set => Set(ref _marked, value); }
}

public sealed class DupGroupViewModel
{
    public DupGroupViewModel(string title, IEnumerable<DupItemViewModel> items) { Title = title; Items = new ObservableCollection<DupItemViewModel>(items); }
    public string Title { get; }
    public ObservableCollection<DupItemViewModel> Items { get; }
}

/// <summary>Logic of the duplicate finder: exact copies (same content) or similar pictures; you tick what to remove and it goes to the Recycle Bin.</summary>
public sealed class DuplicatesViewModel : ObservableObject
{
    private readonly IReadOnlyList<MediaFile> _files;
    private readonly IDialogService _dialogs;
    private readonly ILog _log;
    private CancellationTokenSource? _cts;
    private string _status = "Choose what to look for and press Search.";
    private double _progress;
    private bool _running;

    public DuplicatesViewModel(IReadOnlyList<MediaFile> files, IDialogService dialogs, ILog log)
    {
        _files = files; _dialogs = dialogs; _log = log;
        SearchCommand = new AsyncRelayCommand(SearchAsync, ex => { _log.Error("Duplicate search failed", ex); Status = "Something went wrong: " + ex.Message; Running = false; });
        CancelCommand = new RelayCommand(() => _cts?.Cancel(), () => Running);
        RemoveCommand = new RelayCommand(RemoveMarked, () => !Running);
        Removed = new List<string>();
    }

    public ObservableCollection<DupGroupViewModel> Groups { get; } = new();
    public List<string> Removed { get; }
    public int ModeIndex { get; set; }                  // 0 exact copies, 1 similar pictures
    public int Similarity { get; set; } = 5;            // allowed fingerprint difference (0-12 bits)
    public string Summary => $"{_files.Count} files in this folder";
    public string Status { get => _status; private set => Set(ref _status, value); }
    public double Progress { get => _progress; private set => Set(ref _progress, value); }
    public bool Running { get => _running; private set { if (Set(ref _running, value)) { CancelCommand.RaiseCanExecuteChanged(); RemoveCommand.RaiseCanExecuteChanged(); OnPropertyChanged(nameof(CanEdit)); } } }
    public bool CanEdit => !Running;
    public AsyncRelayCommand SearchCommand { get; }
    public RelayCommand CancelCommand { get; }
    public RelayCommand RemoveCommand { get; }

    private async Task SearchAsync()
    {
        if (Running) return;
        _cts = new CancellationTokenSource(); var ct = _cts.Token;
        Running = true; Progress = 0; Groups.Clear(); Status = "Searching...";
        var progress = new Progress<double>(v => Progress = v);
        List<DuplicateGroup> found;
        try
        {
            if (ModeIndex == 0) found = await Task.Run(() => DuplicateFinder.FindExact(_files, progress, ct), ct);
            else
            {
                var images = _files.Where(f => f.Kind == MediaKind.Image).ToList();
                var hashes = new (MediaFile, ulong)?[images.Count]; int done = 0;
                await Task.Run(() => Parallel.For(0, images.Count, new ParallelOptions { MaxDegreeOfParallelism = Math.Max(1, Environment.ProcessorCount / 2), CancellationToken = ct }, i =>
                {
                    if (ImageHash.Compute(images[i].Path) is ulong h) hashes[i] = (images[i], h);
                    ((IProgress<double>)progress).Report(Interlocked.Increment(ref done) / (double)Math.Max(1, images.Count));
                }), ct);
                var items = hashes.Where(x => x != null).Select(x => x!.Value).ToList();
                found = await Task.Run(() => DuplicateFinder.ClusterSimilar(items, Math.Clamp(Similarity, 0, 12)), ct);
            }
        }
        catch (OperationCanceledException) { Running = false; Status = "Cancelled."; return; }
        foreach (var g in found)
        {
            // keep the first (exact copies: the one that sorts first; similar pictures: the largest file); the others start ticked
            var items = g.Files.Select((f, i) => new DupItemViewModel(f, i > 0));
            Groups.Add(new DupGroupViewModel($"{g.Files.Count} {(g.Exact ? "identical files" : "similar pictures")}  ·  {MainViewModel.FormatSize(g.Files[0].Length)}", items));
        }
        Running = false; Progress = 1;
        Status = Groups.Count == 0 ? "No duplicates found." : $"{Groups.Count} group{(Groups.Count == 1 ? "" : "s")} found. The ticked files are the ones that would be removed; untick any you want to keep.";
    }

    private void RemoveMarked()
    {
        var marked = Groups.SelectMany(g => g.Items).Where(i => i.Marked).ToList();
        if (marked.Count == 0) { Status = "Nothing is ticked."; return; }
        if (!_dialogs.Confirm("Remove duplicates", $"Move {marked.Count} file{(marked.Count == 1 ? "" : "s")} to the Recycle Bin?\n\nThe first file of each group is kept unless you ticked it too.", "Move to Recycle Bin")) return;
        int ok = 0, failed = 0;
        foreach (var m in marked)
        {
            try { FileOperations.Recycle(m.File.Path); Removed.Add(m.File.Path); ok++; foreach (var g in Groups) g.Items.Remove(m); }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or OperationCanceledException) { failed++; _log.Warn($"Duplicate removal failed ({ex.GetType().Name})."); }
        }
        foreach (var g in Groups.Where(g => g.Items.Count < 2).ToList()) Groups.Remove(g);
        Status = $"{ok} file{(ok == 1 ? "" : "s")} moved to the Recycle Bin" + (failed > 0 ? $", {failed} could not be removed." : ".");
    }
}
