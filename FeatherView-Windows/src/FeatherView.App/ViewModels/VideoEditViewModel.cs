using System.Collections.ObjectModel;
using System.IO;
using System.Windows.Media.Imaging;
using FeatherView.Core.Imaging;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Media;
using FeatherView.Core.Mvvm;
using FeatherView.Core.Video;
using FeatherView.Services;

namespace FeatherView.ViewModels;

public sealed class PartItem : ObservableObject
{
    public PartItem(Segment s) { Segment = s; }
    public Segment Segment { get; }
    public int Number { get; set; }
    public void NotifyLabel() => OnPropertyChanged(nameof(Label));
    public string Label => $"{Number}.  {VideoEditViewModel.Stamp(Segment.Start)}  to  {VideoEditViewModel.Stamp(Segment.End)}   ({Segment.Length:0.#} s)";
}

/// <summary>
/// Logic of the video editor: mark one or SEVERAL parts of a video on a timeline (with a picture of the scene at the marker), optionally choose a crop area,
/// then save the parts as separate files, joined into one file, or keep everything except the marked parts. New files only; the video is never changed.
/// </summary>
public sealed class VideoEditViewModel : ObservableObject
{
    private readonly string _ffmpeg;
    private readonly MediaFile _video;
    private readonly IDialogService _dialogs;
    private readonly ILog _log;
    private CancellationTokenSource? _cts, _frameCts;
    private double _position, _duration;
    private double? _markIn;
    private int _srcW, _srcH; private bool _hasAudio = true;
    private CropBox? _crop;
    private BitmapSource? _frame;
    private string _status = ""; private double _progress; private bool _running, _done;

    public VideoEditViewModel(string ffmpegPath, MediaFile video, double position, double duration, IDialogService dialogs, ILog log)
    {
        _ffmpeg = ffmpegPath; _video = video; _dialogs = dialogs; _log = log;
        _duration = duration > 0 ? duration : 0; _position = Math.Clamp(position, 0, _duration > 0 ? _duration : position);
        MarkInCommand = new RelayCommand(MarkIn);
        MarkOutCommand = new RelayCommand(MarkOut);
        RemovePartCommand = new RelayCommand(p => { if (p is PartItem it) { Parts.Remove(it); Renumber(); } });
        ClearPartsCommand = new RelayCommand(() => { Parts.Clear(); _markIn = null; OnPropertyChanged(nameof(MarkInText)); Status = ""; }, () => Parts.Count > 0 || _markIn != null);
        StepCommand = new RelayCommand(p => { if (p is string s && double.TryParse(s, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var d)) Position += d; });
        ChooseCropCommand = new AsyncRelayCommand(ChooseCropAsync, ex => { _log.Error("Crop area failed", ex); Status = "The picture could not be loaded."; });
        ResetCropCommand = new RelayCommand(() => { Crop = null; }, () => Crop != null);
        StartCommand = new AsyncRelayCommand(RunAsync, ex => { _log.Error("Video edit failed", ex); Status = "Something went wrong: " + ex.Message; Running = false; });
        CancelCommand = new RelayCommand(() => _cts?.Cancel(), () => Running);
        Parts.CollectionChanged += (_, _) => { OnPropertyChanged(nameof(PartsSummary)); ClearPartsCommand.RaiseCanExecuteChanged(); };
        _ = LoadAsync();
    }

    public static string Stamp(double s)
    {
        if (double.IsNaN(s) || s < 0) s = 0;
        var t = TimeSpan.FromSeconds(s);
        return t.TotalHours >= 1 ? $"{(int)t.TotalHours}:{t.Minutes:00}:{t.Seconds:00}.{t.Milliseconds / 100}" : $"{t.Minutes}:{t.Seconds:00}.{t.Milliseconds / 100}";
    }

    public string VideoName => _video.Name;
    public ObservableCollection<PartItem> Parts { get; } = new();
    public double Duration { get => _duration; private set { if (Set(ref _duration, value)) { OnPropertyChanged(nameof(DurationText)); OnPropertyChanged(nameof(PartsSummary)); } } }
    public string DurationText => Stamp(_duration);
    public double Position
    {
        get => _position;
        set { var v = Math.Clamp(value, 0, _duration > 0 ? _duration : value); if (Set(ref _position, v)) { OnPropertyChanged(nameof(PositionText)); _ = ShowFrameSoonAsync(); } }
    }
    public string PositionText => Stamp(_position);
    public string MarkInText => _markIn is double m ? "Start marked at " + Stamp(m) + " - now move to the end and press End" : "";
    public double? PendingStart => _markIn;
    public BitmapSource? Frame { get => _frame; private set => Set(ref _frame, value); }
    public int ModeIndex { get; set; }                 // 0 separate files, 1 joined, 2 remove the marked parts
    public bool FastCut { get; set; } = true;
    public CropBox? Crop { get => _crop; private set { if (Set(ref _crop, value)) { OnPropertyChanged(nameof(CropText)); ResetCropCommand.RaiseCanExecuteChanged(); } } }
    public string CropText => _crop is CropBox b && _srcW > 0
        ? $"Crop area: {CropMath.ToPixels(b, _srcW, _srcH).W} x {CropMath.ToPixels(b, _srcW, _srcH).H} pixels (the whole picture is re-encoded)"
        : _crop != null ? "Crop area chosen" : "No crop: the whole picture is kept";
    public string PartsSummary => Parts.Count == 0 ? "No parts marked yet" : $"{Parts.Count} part{(Parts.Count == 1 ? "" : "s")}, {Stamp(Segments.Total(Parts.Select(p => p.Segment)))} in total";
    public string Status { get => _status; private set => Set(ref _status, value); }
    public double Progress { get => _progress; private set => Set(ref _progress, value); }
    public bool Running { get => _running; private set { if (Set(ref _running, value)) { OnPropertyChanged(nameof(CanEdit)); CancelCommand.RaiseCanExecuteChanged(); } } }
    public bool Done { get => _done; private set => Set(ref _done, value); }
    public bool CanEdit => !Running;
    public string? OutputPath { get; private set; }

    public RelayCommand MarkInCommand { get; }
    public RelayCommand MarkOutCommand { get; }
    public RelayCommand RemovePartCommand { get; }
    public RelayCommand ClearPartsCommand { get; }
    public RelayCommand StepCommand { get; }
    public AsyncRelayCommand ChooseCropCommand { get; }
    public RelayCommand ResetCropCommand { get; }
    public AsyncRelayCommand StartCommand { get; }
    public RelayCommand CancelCommand { get; }

    private async Task LoadAsync()
    {
        try
        {
            var probe = await new VideoMerger(_ffmpeg).ProbeAsync(_video.Path);
            _srcW = probe.Width; _srcH = probe.Height; _hasAudio = probe.HasAudio;
            if (_duration <= 0 && probe.Duration > 0) Duration = probe.Duration;
            OnPropertyChanged(nameof(CropText));
        }
        catch (Exception ex) when (ex is MergeException or IOException or System.ComponentModel.Win32Exception) { _log.Warn("Video edit: probe failed (" + ex.GetType().Name + ")."); }
        await ShowFrameSoonAsync(0);
    }

    private async Task ShowFrameSoonAsync(int delayMs = 140)
    {
        _frameCts?.Cancel(); var cts = _frameCts = new CancellationTokenSource();
        try
        {
            if (delayMs > 0) await Task.Delay(delayMs, cts.Token);
            var bytes = await FramePreview.ExtractAsync(_ffmpeg, _video.Path, _position, 640, cts.Token);
            if (bytes == null || cts.IsCancellationRequested) return;
            Frame = Decode(bytes);
        }
        catch (OperationCanceledException) { }
    }

    private static BitmapSource? Decode(byte[] bytes)
    {
        try
        {
            var bi = new BitmapImage();
            bi.BeginInit(); bi.StreamSource = new MemoryStream(bytes); bi.CacheOption = BitmapCacheOption.OnLoad; bi.EndInit(); bi.Freeze();
            return bi;
        }
        catch (Exception ex) when (ex is NotSupportedException or InvalidOperationException or IOException) { return null; }
    }

    private void Renumber() { for (int i = 0; i < Parts.Count; i++) { Parts[i].Number = i + 1; Parts[i].NotifyLabel(); } OnPropertyChanged(nameof(PartsSummary)); }

    public void MarkIn()
    {
        _markIn = _position; Done = false; Status = "";
        OnPropertyChanged(nameof(MarkInText)); OnPropertyChanged(nameof(PendingStart)); ClearPartsCommand.RaiseCanExecuteChanged();
    }

    /// <summary>The end marker: with a start marked it completes a part; otherwise it makes a part from the start of the video to here.</summary>
    public void MarkOut()
    {
        double start = _markIn ?? 0, end = _position;
        if (end - start < Segments.MinLength) { Status = "The end must be after the start."; return; }
        AddPart(new Segment(start, end));
        _markIn = null; OnPropertyChanged(nameof(MarkInText)); OnPropertyChanged(nameof(PendingStart));
        Status = "";
    }

    public void AddPart(Segment s)
    {
        // keep the list tidy: overlapping parts are merged into one
        var all = Segments.Normalize(Parts.Select(p => p.Segment).Append(s), _duration);
        Parts.Clear();
        foreach (var seg in all) Parts.Add(new PartItem(seg));
        Renumber();
    }

    private async Task ChooseCropAsync()
    {
        var bytes = await FramePreview.ExtractAsync(_ffmpeg, _video.Path, _position, 1280);
        var pic = bytes == null ? null : Decode(bytes);
        if (pic == null) { Status = "The picture could not be loaded."; return; }
        if (_srcW <= 0) { _srcW = 0; }
        var box = _dialogs.PickCrop(pic, _video.Name);
        if (box is CropBox b) Crop = b;
    }

    private async Task RunAsync()
    {
        if (Running) return;
        var raw = Parts.Select(p => p.Segment).ToList();
        if (raw.Count == 0 && Crop == null) { Status = "Mark at least one part (Start / End), or choose a crop area."; return; }
        if (_srcW <= 0 && Crop != null) { Status = "The video size is not known yet; try again in a moment."; return; }
        var parts = raw.Count == 0 ? new List<Segment> { new Segment(0, _duration > 0 ? _duration : 1e6) }
                  : ModeIndex == 2 ? Segments.Invert(raw, _duration) : Segments.Normalize(raw, _duration);
        if (parts.Count == 0) { Status = "Nothing would be left: the marked parts cover the whole video."; return; }
        bool joined = ModeIndex != 0;
        string? crop = Crop is CropBox cb ? VideoEdit.CropFilter(cb, _srcW, _srcH) : null;
        _cts = new CancellationTokenSource();
        Running = true; Done = false; Progress = 0; Status = "Working...";
        var progress = new Progress<double>(v => Progress = v);
        var folder = Path.GetDirectoryName(_video.Path)!; var baseName = Path.GetFileNameWithoutExtension(_video.Name);
        var r = await new VideoEdit(_ffmpeg).RunAsync(_video.Path, folder, baseName, parts, joined, FastCut, crop, _hasAudio, progress, _cts.Token);
        Running = false;
        if (r.Cancelled) { Status = "Cancelled."; return; }
        if (!r.Success) { Status = "That did not work: " + (r.Error ?? "unknown error") + (r.Outputs.Count > 0 ? $" ({r.Outputs.Count} file(s) were saved before it stopped.)" : ""); return; }
        OutputPath = r.Outputs[0]; Done = true;
        Status = (r.Outputs.Count == 1 ? "Saved as " + Path.GetFileName(r.Outputs[0]) : $"Saved {r.Outputs.Count} new files next to the video") + ". The original video was not changed.";
    }
}
