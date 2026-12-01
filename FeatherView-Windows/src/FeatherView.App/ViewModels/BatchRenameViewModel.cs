using System.Collections.ObjectModel;
using System.IO;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Media;
using FeatherView.Core.Mvvm;

namespace FeatherView.ViewModels;

public sealed class RenamePreviewRow
{
    public RenamePreviewRow(RenameItem item) { Old = Path.GetFileName(item.From); New = Path.GetFileName(item.To); Problem = item.Problem; }
    public string Old { get; }
    public string New { get; }
    public string? Problem { get; }
    public bool HasProblem => Problem != null;
}

/// <summary>Logic of batch rename: a pattern with counters and dates, find/replace and case, with a live preview. Nothing is renamed until you press Rename.</summary>
public sealed class BatchRenameViewModel : ObservableObject
{
    private readonly List<string> _files;
    private readonly Action<string, string> _renamed;
    private readonly ILog _log;
    private string _pattern = "{name}", _find = "", _replace = "", _status = "";
    private int _start = 1, _caseIndex;
    private bool _ignoreCase = true, _done;
    private List<RenameItem> _plan = new();

    public BatchRenameViewModel(IEnumerable<string> files, Action<string, string> renamed, ILog log)
    {
        _files = files.ToList(); _renamed = renamed; _log = log;
        ApplyCommand = new RelayCommand(Apply, () => !_done && _plan.Count > 0 && _plan.All(p => p.Problem == null));
        Refresh();
    }

    public ObservableCollection<RenamePreviewRow> Rows { get; } = new();
    public string Pattern { get => _pattern; set { if (Set(ref _pattern, value)) Refresh(); } }
    public int StartNumber { get => _start; set { if (Set(ref _start, Math.Max(0, value))) Refresh(); } }
    public string Find { get => _find; set { if (Set(ref _find, value)) Refresh(); } }
    public string Replace { get => _replace; set { if (Set(ref _replace, value)) Refresh(); } }
    public int CaseIndex { get => _caseIndex; set { if (Set(ref _caseIndex, value)) Refresh(); } }       // 0 keep, 1 UPPER, 2 lower
    public bool IgnoreCase { get => _ignoreCase; set { if (Set(ref _ignoreCase, value)) Refresh(); } }
    public string Status { get => _status; private set => Set(ref _status, value); }
    public string Summary => $"{_files.Count} file{(_files.Count == 1 ? "" : "s")}";
    public RelayCommand ApplyCommand { get; }
    public bool Done => _done;

    private void Refresh()
    {
        if (_done) return;
        _plan = BatchRename.Plan(_files, Pattern, StartNumber, Find, Replace, IgnoreCase, CaseIndex switch { 1 => "upper", 2 => "lower", _ => "none" });
        Rows.Clear(); foreach (var p in _plan) Rows.Add(new RenamePreviewRow(p));
        int bad = _plan.Count(p => p.Problem != null);
        Status = bad > 0 ? $"{bad} name{(bad == 1 ? "" : "s")} cannot be used (shown in red). Change the pattern." : "Looks good. Press Rename to apply.";
        ApplyCommand.RaiseCanExecuteChanged();
    }

    private void Apply()
    {
        try
        {
            var done = BatchRename.Apply(_plan);
            foreach (var d in done) _renamed(d.From, d.To);
            _done = true; Status = $"{done.Count} file{(done.Count == 1 ? "" : "s")} renamed."; ApplyCommand.RaiseCanExecuteChanged(); OnPropertyChanged(nameof(Done));
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        { _log.Warn($"Batch rename failed ({ex.GetType().Name})."); Status = "A file could not be renamed (in use or protected). Nothing was changed."; Refresh(); }
    }
}
