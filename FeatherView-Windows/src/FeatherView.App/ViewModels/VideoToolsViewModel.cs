using System.IO;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Media;
using FeatherView.Core.Mvvm;
using FeatherView.Core.Video;

namespace FeatherView.ViewModels;

/// <summary>Logic of "Video tools": cut a part of a video, take its sound, or make an animated GIF (ffmpeg, new files only).</summary>
public sealed class VideoToolsViewModel : ObservableObject
{
    private readonly VideoTools _tools;
    private readonly MediaFile _video;
    private readonly ILog _log;
    private CancellationTokenSource? _cts;
    private string _start, _end, _status = "";
    private double _progress;
    private bool _running, _done;

    public VideoToolsViewModel(string ffmpegPath, MediaFile video, double position, double duration, ILog log)
    {
        _tools = new VideoTools(ffmpegPath); _video = video; _log = log;
        _start = TimeCode.Format(Math.Max(0, position)); _end = TimeCode.Format(duration > 0 ? duration : Math.Max(position + 10, 10));
        StartCommand = new AsyncRelayCommand(RunAsync, ex => { _log.Error("Video tool failed", ex); Status = "Something went wrong: " + ex.Message; Running = false; });
        CancelCommand = new RelayCommand(() => _cts?.Cancel(), () => Running);
    }

    public string VideoName => _video.Name;
    public int ModeIndex { get; set; }                 // 0 cut, 1 sound, 2 GIF
    public bool FastCut { get; set; } = true;          // cut without re-encoding
    public bool Mp3 { get; set; }                      // sound as MP3 instead of the original sound track
    public int GifWidth { get; set; } = 480;
    public int GifFps { get; set; } = 12;
    public string StartText { get => _start; set => Set(ref _start, value); }
    public string EndText { get => _end; set => Set(ref _end, value); }
    public string Status { get => _status; private set => Set(ref _status, value); }
    public double Progress { get => _progress; private set => Set(ref _progress, value); }
    public bool Running { get => _running; private set { if (Set(ref _running, value)) { OnPropertyChanged(nameof(CanEdit)); CancelCommand.RaiseCanExecuteChanged(); } } }
    public bool Done { get => _done; private set { if (Set(ref _done, value)) OnPropertyChanged(nameof(CanEdit)); } }
    public bool CanEdit => !Running;
    public string? OutputPath { get; private set; }
    public AsyncRelayCommand StartCommand { get; }
    public RelayCommand CancelCommand { get; }

    private async Task RunAsync()
    {
        if (Running) return;
        var folder = Path.GetDirectoryName(_video.Path)!; var baseName = Path.GetFileNameWithoutExtension(_video.Name);
        var start = TimeCode.Parse(StartText); var end = TimeCode.Parse(EndText);
        if (ModeIndex != 1 && (start == null || end == null)) { Status = "Enter times like 90, 1:30 or 1:02:03."; return; }
        _cts = new CancellationTokenSource(); var ct = _cts.Token;
        Running = true; Done = false; Progress = 0; Status = "Working...";
        var progress = new Progress<double>(v => Progress = v);
        MergeResult r;
        switch (ModeIndex)
        {
            case 1:
                r = await _tools.ExtractAudioAsync(_video.Path, VideoMerger.UniqueOutput(folder, baseName + " (sound)", Mp3 ? ".mp3" : ".m4a"), Mp3, progress, ct);
                break;
            case 2:
                r = await _tools.MakeGifAsync(_video.Path, VideoMerger.UniqueOutput(folder, baseName + " (clip)", ".gif"), start!.Value, Math.Max(0.5, end!.Value - start.Value), GifWidth, GifFps, progress, ct);
                break;
            default:
                r = await _tools.TrimAsync(_video.Path, VideoMerger.UniqueOutput(folder, $"{baseName} (cut {TimeCode.Format(start!.Value).Replace(':', '-')} to {TimeCode.Format(end!.Value).Replace(':', '-')})", ".mp4"), start.Value, end.Value, FastCut, progress, ct);
                break;
        }
        Running = false;
        if (r.Cancelled) { Status = "Cancelled."; return; }
        if (!r.Success) { Status = "That did not work: " + (r.Error ?? "unknown error"); return; }
        OutputPath = r.Output; Done = true;
        Status = "Saved as " + Path.GetFileName(r.Output) + ". The original video was not changed.";
    }
}
