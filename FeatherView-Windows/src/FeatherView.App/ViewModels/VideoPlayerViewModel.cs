using System.IO;
using System.Net.Http;
using System.Windows;
using System.Windows.Threading;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Media;
using FeatherView.Core.Mvvm;
using FeatherView.Core.Settings;
using FeatherView.Core.Updates;
using FeatherView.Core.Video;
using FeatherView.Services;
using FeatherView.Video;

namespace FeatherView.ViewModels;

/// <summary>Everything about playing one video: engine choice, transport state, tracks, resume, screenshots, A-B loop.</summary>
public sealed class VideoPlayerViewModel : ObservableObject, IDisposable
{
    private static readonly double[] SpeedSteps = { 0.1, 0.25, 0.5, 0.75, 1, 1.25, 1.5, 2, 3, 4, 6, 8, 12 };
    private static readonly int NormalSpeed = Array.IndexOf(SpeedSteps, 1.0);
    public bool IsExtendedEngine => Has(VideoCaps.Equalizer);        // only the libmpv engine plays slower than 0.25x or faster than 4x
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromMinutes(10) };

    private readonly Func<AppSettings> _settings;
    private readonly IDialogService _dialogs;
    private readonly PlaybackHistory _history;
    private readonly ILog _log;
    private readonly string _localAppData;
    private readonly DispatcherTimer _timer = new() { Interval = TimeSpan.FromMilliseconds(250) };
    private readonly DispatcherTimer _toast = new() { Interval = TimeSpan.FromSeconds(3) };

    private IVideoEngine? _engine;
    private MediaFoundationEngine? _mf;
    private MpvEngine? _mpv;
    private bool _mpvBroken, _triedFallback;
    private MediaFile? _file;
    private string? _key;
    private int _ticks, _rotation, _speedIndex = NormalSpeed;
    private double? _abA, _abB;
    private double _position, _duration, _volume = 80;
    private bool _isPlaying, _muted, _loop, _seeking;
    private string? _notice, _status;
    private bool _noticeCanInstall;
    private System.Windows.FrameworkElement? _surface;
    private double? _seekTarget, _scrubTarget;     // where the user just asked to go, until the player has really arrived
    private long _seekStamp;
    private readonly DispatcherTimer _scrubTimer = new() { Interval = TimeSpan.FromMilliseconds(220) };
    private bool _fullscreen, _controlsVisible = true;
    private int _idleTicks;

    public event Action<IReadOnlyList<(string Label, string Value)>>? InfoReady;
    public event Action? ToggleFullscreenRequested;

    public VideoPlayerViewModel(Func<AppSettings> settings, IDialogService dialogs, PlaybackHistory history, string localAppData, ILog log)
    {
        _settings = settings; _dialogs = dialogs; _history = history; _localAppData = localAppData; _log = log;
        FfmpegPath = FfmpegLocator.Find(AppContext.BaseDirectory, localAppData);
        _timer.Tick += (_, _) => Tick();
        _toast.Tick += (_, _) => { _toast.Stop(); StatusMessage = null; };
        _scrubTimer.Tick += (_, _) =>
        {
            // live preview while dragging (only on engines that can seek fast): at most ~4 seeks a second, never a flood
            if (_scrubTarget is double t) { _engine?.Seek(t, exact: false); _scrubTarget = null; } else _scrubTimer.Stop();
        };

        PlayPauseCommand = new RelayCommand(TogglePlay, () => Active);
        FrameBackCommand = new RelayCommand(() => _engine?.StepFrame(false), () => Active && CanFrameStep);
        FrameForwardCommand = new RelayCommand(() => _engine?.StepFrame(true), () => Active && CanFrameStep);
        SeekRelativeCommand = new RelayCommand(p => { if (!Active) return; if (p is string s && double.TryParse(s, System.Globalization.NumberStyles.Float, System.Globalization.CultureInfo.InvariantCulture, out var d)) SeekRelative(d); });
        SpeedUpCommand = new RelayCommand(() => ChangeSpeed(1), () => Active);
        SpeedDownCommand = new RelayCommand(() => ChangeSpeed(-1), () => Active);
        ResetSpeedCommand = new RelayCommand(() => SetSpeedIndex(NormalSpeed), () => Active);
        MuteCommand = new RelayCommand(() => IsMuted = !IsMuted, () => Active);
        VolumeUpCommand = new RelayCommand(() => Volume += 5, () => Active);
        VolumeDownCommand = new RelayCommand(() => Volume -= 5, () => Active);
        LoopCommand = new RelayCommand(() => LoopEnabled = !LoopEnabled, () => Active);
        NextTrackCommand = new RelayCommand(NextTrack, () => Active);
        PreviousTrackCommand = new RelayCommand(PreviousTrack, () => Active);
        ToggleShuffleCommand = new RelayCommand(() => ShuffleOn = !ShuffleOn);
        CycleRepeatCommand = new RelayCommand(() => RepeatMode = RepeatMode switch { RepeatMode.Off => RepeatMode.All, RepeatMode.All => RepeatMode.One, _ => RepeatMode.Off });
        ClearPlaylistCommand = new RelayCommand(ClearPlaylist, () => Playlist.Count > 0);
        AbLoopCommand = new RelayCommand(CycleAbLoop, () => Active && CanAbLoop);
        ScreenshotCommand = new RelayCommand(Screenshot, () => Active && CanScreenshot);
        LoadSubtitleCommand = new RelayCommand(LoadSubtitle, () => Active && CanExternalSubtitles);
        LoadAudioCommand = new RelayCommand(LoadAudio, () => Active && CanExternalAudio);
        GoToTimeCommand = new RelayCommand(GoToTime, () => Active);
        ChapterNextCommand = new RelayCommand(() => _engine?.ChapterStep(1), () => Active && CanChapters);
        ChapterPreviousCommand = new RelayCommand(() => _engine?.ChapterStep(-1), () => Active && CanChapters);
        RotateCommand = new RelayCommand(RotateVideo, () => Active && Has(VideoCaps.Rotation));
        InstallEngineCommand = new AsyncRelayCommand(InstallEngineAsync, ex => _log.Error("Engine install failed", ex));
    }

    // ---- commands ----
    public RelayCommand PlayPauseCommand { get; }
    public RelayCommand FrameBackCommand { get; }
    public RelayCommand FrameForwardCommand { get; }
    public RelayCommand SeekRelativeCommand { get; }
    public RelayCommand SpeedUpCommand { get; }
    public RelayCommand SpeedDownCommand { get; }
    public RelayCommand ResetSpeedCommand { get; }
    public RelayCommand MuteCommand { get; }
    public RelayCommand VolumeUpCommand { get; }
    public RelayCommand VolumeDownCommand { get; }
    public RelayCommand LoopCommand { get; }
    public RelayCommand NextTrackCommand { get; }
    public RelayCommand PreviousTrackCommand { get; }
    public RelayCommand ToggleShuffleCommand { get; }
    public RelayCommand CycleRepeatCommand { get; }
    public RelayCommand ClearPlaylistCommand { get; }
    public RelayCommand AbLoopCommand { get; }
    public RelayCommand ScreenshotCommand { get; }
    public RelayCommand LoadSubtitleCommand { get; }
    public RelayCommand LoadAudioCommand { get; }
    public RelayCommand GoToTimeCommand { get; }
    public RelayCommand ChapterNextCommand { get; }
    public RelayCommand ChapterPreviousCommand { get; }
    public RelayCommand RotateCommand { get; }
    public AsyncRelayCommand InstallEngineCommand { get; }

    // ---- state for the view ----
    public System.Windows.FrameworkElement? Surface { get => _surface; private set => Set(ref _surface, value); }
    private bool Active => _file != null;
    /// <summary>The control bar. In full screen it hides after a few seconds of no activity while a video plays.</summary>
    private long _toggleStamp;
    public bool ControlsVisible { get => _controlsVisible; private set { if (Set(ref _controlsVisible, value)) { _toggleStamp = Environment.TickCount64; _engine?.SetCursorHidden(!value); } } }
    /// <summary>Full screen starts with the controls (and the mouse pointer) hidden; moving the mouse brings them back.</summary>
    public void SetFullscreen(bool on) { _fullscreen = on; _idleTicks = 0; ControlsVisible = !on; }
    public void RegisterActivity()
    {
        // hiding the bar changes the layout, and Windows can answer with a phantom mouse move: ignore moves in the first moments after hiding
        if (!_controlsVisible && _fullscreen && Environment.TickCount64 - _toggleStamp < 700) return;
        _idleTicks = 0;
        if (!_controlsVisible) ControlsVisible = true;
    }
    public bool HasMedia => _file != null;
    public bool IsCurrent(MediaFile f) => _file != null && string.Equals(_file.Path, f.Path, StringComparison.OrdinalIgnoreCase);
    public void SetBackground(bool background) => _engine?.SetVideoVisible(!background);
    public void RefreshInfo() { if (_engine != null && _file != null) InfoReady?.Invoke(_engine.GetInfo()); }

    private void RaiseCommands()
    {
        foreach (var c in new[] { PlayPauseCommand, FrameBackCommand, FrameForwardCommand, SeekRelativeCommand, SpeedUpCommand, SpeedDownCommand, ResetSpeedCommand, MuteCommand, VolumeUpCommand, VolumeDownCommand,
                                  LoopCommand, NextTrackCommand, PreviousTrackCommand, AbLoopCommand, ScreenshotCommand, LoadSubtitleCommand, LoadAudioCommand, GoToTimeCommand, ChapterNextCommand, ChapterPreviousCommand, RotateCommand })
            c.RaiseCanExecuteChanged();
    }
    public double Position { get => _position; private set { if (Set(ref _position, value)) OnPropertyChanged(nameof(PositionText)); } }
    public double Duration { get => _duration; private set { if (Set(ref _duration, value)) OnPropertyChanged(nameof(DurationText)); } }
    public string PositionText => TimeCode.Format(_position);
    public string DurationText => TimeCode.Format(_duration);
    public bool IsPlaying { get => _isPlaying; private set { if (Set(ref _isPlaying, value)) OnPropertyChanged(nameof(PlayIconIsPause)); } }
    public bool PlayIconIsPause => _isPlaying;
    public string? Notice { get => _notice; private set { Set(ref _notice, value); OnPropertyChanged(nameof(HasNotice)); } }
    public bool HasNotice => !string.IsNullOrEmpty(_notice);
    public bool NoticeCanInstall { get => _noticeCanInstall; private set => Set(ref _noticeCanInstall, value); }
    public string? StatusMessage { get => _status; private set { Set(ref _status, value); OnPropertyChanged(nameof(HasStatusMessage)); } }
    public bool HasStatusMessage => !string.IsNullOrEmpty(_status);
    public string EngineName => _engine?.Name ?? "";
    public string SpeedText => SpeedSteps[_speedIndex].ToString("0.##", System.Globalization.CultureInfo.InvariantCulture) + "×";
    public string AbText => _abA == null ? "" : _abB == null ? "A" : "A-B";
    public bool IsSeeking => _seeking;

    public double Volume
    {
        get => _volume;
        set
        {
            var max = Has(VideoCaps.Amplify) ? 300 : 100;
            var v = Math.Clamp(value, 0, max);
            if (!Set(ref _volume, v)) return;
            if (_engine != null) _engine.Volume = v;
            _settings().VideoVolume = (int)v;
            OnPropertyChanged(nameof(VolumeMax));
        }
    }
    public double VolumeMax => Has(VideoCaps.Amplify) ? 200 : 100;
    private bool _boost;
    public bool LoudnessEnabled => _boost;
    public string LoudnessText => _boost ? "Boost: on" : "Boost";
    public RelayCommand LoudnessCommand => _loudCmd ??= new RelayCommand(ToggleLoudness, () => Active);
    private RelayCommand? _loudCmd;
    private void ToggleLoudness()
    {
        if (!Has(VideoCaps.Loudness))
        {
            Toast("Quiet-audio boost and volume above 100% need the extended video engine (Settings > Video).");
            return;
        }
        _boost = !_boost;
        if (_engine != null) _engine.LoudnessBoost = _boost;
        _settings().VideoLoudnessBoost = _boost;
        OnPropertyChanged(nameof(LoudnessEnabled)); OnPropertyChanged(nameof(LoudnessText));
        Toast(_boost ? "Quiet-audio boost on" : "Quiet-audio boost off");
    }
    public bool IsMuted { get => _muted; set { if (Set(ref _muted, value)) { if (_engine != null) _engine.Muted = value; _settings().VideoMuted = value; } } }
    public bool LoopEnabled { get => _loop; set => RepeatMode = value ? RepeatMode.One : RepeatMode.Off; }

    // ---- playlist: play several videos in series, shuffle, repeat ----
    public Playlist Playlist { get; } = new();
    private readonly Dictionary<string, MediaFile> _plFiles = new(StringComparer.OrdinalIgnoreCase);
    public event Action<MediaFile>? PlaylistItemStarted;
    /// <summary>Supplied by the main view-model: the videos in the folder being browsed.</summary>
    public Func<IReadOnlyList<MediaFile>>? FolderVideosProvider { get; set; }

    public RepeatMode RepeatMode
    {
        get => Playlist.Repeat;
        set
        {
            if (Playlist.Repeat == value) return;
            Playlist.Repeat = value; _loop = value == RepeatMode.One;
            if (_engine != null) _engine.Loop = _loop;
            var s = _settings(); s.VideoRepeat = value; s.VideoLoop = _loop;
            OnPropertyChanged(nameof(RepeatMode)); OnPropertyChanged(nameof(LoopEnabled)); OnPropertyChanged(nameof(RepeatTip)); OnPropertyChanged(nameof(RepeatIsOne)); OnPropertyChanged(nameof(RepeatIsOn));
        }
    }
    public bool RepeatIsOn => Playlist.Repeat != RepeatMode.Off;
    public bool RepeatIsOne => Playlist.Repeat == RepeatMode.One;
    public string RepeatTip => Playlist.Repeat switch { RepeatMode.All => "Repeat: all videos (click: repeat one)", RepeatMode.One => "Repeat: this video (click: play once)", _ => "Play once (click: repeat all)" };
    public bool ShuffleOn
    {
        get => Playlist.Shuffle;
        set { if (Playlist.Shuffle == value) return; Playlist.Shuffle = value; _settings().VideoShuffle = value; OnPropertyChanged(nameof(ShuffleOn)); Toast(value ? "Shuffle on" : "Shuffle off"); }
    }
    public bool HasPlaylist => Playlist.Count > 1;
    public string PlaylistText => Playlist.Count > 1 ? $"{Playlist.Index + 1} / {Playlist.Count}" : "";
    private void PlaylistChanged() { OnPropertyChanged(nameof(HasPlaylist)); OnPropertyChanged(nameof(PlaylistText)); }

    public void StartPlaylist(IReadOnlyList<MediaFile> files, int start = 0)
    {
        if (files.Count == 0) return;
        _plFiles.Clear(); foreach (var f in files) _plFiles[f.Path] = f;
        Playlist.SetItems(files.Select(f => f.Path), start);
        PlaylistChanged();
        PlayPath(Playlist.Current);
    }

    /// <summary>Adds videos to the queue (starting a queue from the playing video when there is none). Returns how many were added.</summary>
    public int AddToPlaylist(IEnumerable<MediaFile> files)
    {
        var list = files.Where(f => f.Kind == MediaKind.Video).ToList();
        if (list.Count == 0) return 0;
        if (Playlist.Count == 0 && _file != null) { _plFiles[_file.Path] = _file; Playlist.SetItems(new[] { _file.Path }); }
        foreach (var f in list) _plFiles[f.Path] = f;
        int added = Playlist.Add(list.Select(f => f.Path));
        PlaylistChanged();
        Toast(added == 0 ? "Already in the playlist" : $"Added {added} video{(added == 1 ? "" : "s")} to the playlist ({Playlist.Count} in total)");
        return added;
    }

    public void ClearPlaylist() { Playlist.Clear(); _plFiles.Clear(); PlaylistChanged(); Toast("Playlist cleared"); }

    public void PlayPlaylistIndex(int index)
    {
        if (Playlist.JumpTo(index)) PlayPath(Playlist.Current);
    }

    public void NextTrack() => Advance(next: true);
    public void PreviousTrack() => Advance(next: false);

    private void Advance(bool next)
    {
        if (Playlist.Count == 0 && FolderVideosProvider?.Invoke() is { Count: > 1 } folder && _file != null)
        {
            // no queue yet: Next / Previous walk through the videos of this folder
            int at = Math.Max(0, folder.ToList().FindIndex(f => f.Path.Equals(_file.Path, StringComparison.OrdinalIgnoreCase)));
            _plFiles.Clear(); foreach (var f in folder) _plFiles[f.Path] = f;
            Playlist.SetItems(folder.Select(f => f.Path), at);
        }
        var path = next ? Playlist.Next(auto: false) : Playlist.Previous();
        if (path == null) { Toast(next ? "That was the last video" : "This is the first video"); return; }
        PlayPath(path);
    }

    private void PlayPath(string? path, int depth = 0)
    {
        if (path == null) return;
        if (!_plFiles.TryGetValue(path, out var f) || !File.Exists(path))
        {
            // a listed file that vanished is skipped
            if (depth < Playlist.Count && Playlist.Next(auto: false) is { } n) PlayPath(n, depth + 1);
            return;
        }
        Open(f);
        PlaylistItemStarted?.Invoke(f);
        PlaylistChanged();
    }

    public void PlaylistMenuInfo(out IReadOnlyList<string> items, out int current) { items = Playlist.Items; current = Playlist.Index; }

    private bool Has(VideoCaps c) => _engine != null && (_engine.Capabilities & c) == c;
    public bool CanFrameStep => Has(VideoCaps.FrameStep);
    public bool CanAbLoop => Has(VideoCaps.AbLoop);
    public bool CanScreenshot => Has(VideoCaps.Screenshot);
    public bool CanExternalSubtitles => Has(VideoCaps.ExternalSubtitles);
    public bool CanExternalAudio => Has(VideoCaps.ExternalAudio);
    public bool CanChapters => Has(VideoCaps.Chapters);
    public bool CanSubtitleTracks => Has(VideoCaps.SubtitleTracks);
    public bool CanAudioTracks => Has(VideoCaps.AudioTracks);
    public bool CanDelays => Has(VideoCaps.Delays);
    public bool CanAspect => Has(VideoCaps.Aspect);
    public bool CanRotate => Has(VideoCaps.Rotation);

    public IReadOnlyList<TrackInfo> AudioTracks => _engine?.AudioTracks ?? Array.Empty<TrackInfo>();
    public IReadOnlyList<TrackInfo> SubtitleTracks => _engine?.SubtitleTracks ?? Array.Empty<TrackInfo>();
    public IReadOnlyList<(string Title, double Time)> Chapters => _engine?.Chapters ?? Array.Empty<(string, double)>();
    public double AudioDelay { get => _engine?.AudioDelay ?? 0; set { if (_engine != null) { _engine.AudioDelay = value; Toast($"Audio delay {value:+0.0;-0.0;0} s"); } } }
    public double SubtitleDelay { get => _engine?.SubtitleDelay ?? 0; set { if (_engine != null) { _engine.SubtitleDelay = value; Toast($"Subtitle delay {value:+0.0;-0.0;0} s"); } } }

    public void SelectAudio(int id) { _engine?.SelectAudio(id); }
    public void SelectSubtitle(int? id) { _engine?.SelectSubtitle(id); }
    // ---- picture zoom, adjustments, deinterlace, audio equalizer ----
    private double _zoom = 1;
    public double Zoom => _zoom;
    public void SetZoom(double factor) { _zoom = Math.Clamp(factor, 1, 4); _engine?.SetZoom(_zoom); OnPropertyChanged(nameof(Zoom)); Toast(_zoom <= 1 ? "Zoom: 100%" : $"Zoom: {_zoom * 100:0}%"); }

    private readonly int[] _adj = new int[5];     // brightness, contrast, saturation, gamma, hue
    private static readonly string[] AdjNames = { "brightness", "contrast", "saturation", "gamma", "hue" };
    private void SetAdj(int i, int v) { v = Math.Clamp(v, -100, 100); if (_adj[i] == v) return; _adj[i] = v; _engine?.SetAdjust(AdjNames[i], v); OnPropertyChanged("Adj" + char.ToUpper(AdjNames[i][0]) + AdjNames[i][1..]); }
    public int AdjBrightness { get => _adj[0]; set => SetAdj(0, value); }
    public int AdjContrast { get => _adj[1]; set => SetAdj(1, value); }
    public int AdjSaturation { get => _adj[2]; set => SetAdj(2, value); }
    public int AdjGamma { get => _adj[3]; set => SetAdj(3, value); }
    public int AdjHue { get => _adj[4]; set => SetAdj(4, value); }
    public void ResetAdjustments() { for (int i = 0; i < 5; i++) SetAdj(i, 0); Deinterlace = false; }
    // ---- preview pictures on the seek bar ----
    public string? FfmpegPath { get; set; }
    public bool SeekPreviewsEnabled => _settings().SeekPreviews;
    public bool CanPreview => !IsStream && _file != null && _settings().SeekPreviews;
    private readonly Dictionary<int, System.Windows.Media.Imaging.BitmapSource> _previewCache = new();
    private CancellationTokenSource? _previewCts;
    public event Action? PreviewToolRequested;
    public void SetSeekPreviews(bool on)
    {
        _settings().SeekPreviews = on; OnPropertyChanged(nameof(SeekPreviewsEnabled));
        if (on && FfmpegPath == null) PreviewToolRequested?.Invoke();        // the main window offers the one-time ffmpeg download
        Toast(on ? "Seek-bar preview pictures on" : "Seek-bar preview pictures off");
    }

    /// <summary>The picture of the scene at <paramref name="seconds"/> (a nearby one is reused), or null. Older requests are cancelled when a new one comes.</summary>
    public async Task<System.Windows.Media.Imaging.BitmapSource?> GetPreviewAsync(double seconds)
    {
        if (!CanPreview || _file == null) return null;
        double step = Math.Max(2, _duration / 150);
        int bucket = (int)Math.Round(seconds / step);
        if (_previewCache.TryGetValue(bucket, out var hit)) return hit;
        _previewCts?.Cancel(); var cts = _previewCts = new CancellationTokenSource();
        if (FfmpegPath == null)
        {
            // No ffmpeg yet: use Windows' own decoder so the pictures work straight away.
            var pic = await ScrubPreviewAsync(bucket * step, cts.Token);
            if (pic != null) { if (_previewCache.Count > 120) _previewCache.Clear(); _previewCache[bucket] = pic; return pic; }
            if (!cts.IsCancellationRequested && !_askedPreviewTool) { _askedPreviewTool = true; PreviewToolRequested?.Invoke(); }   // a format Windows can't decode: offer the one-time ffmpeg download
            return null;
        }
        var path = _file.Path; var ff = FfmpegPath!;
        var bytes = await FramePreview.ExtractAsync(ff, path, bucket * step, 256, cts.Token);
        if (bytes == null || cts.IsCancellationRequested || _file?.Path != path) return null;
        try
        {
            var bi = new System.Windows.Media.Imaging.BitmapImage();
            bi.BeginInit(); bi.StreamSource = new MemoryStream(bytes); bi.CacheOption = System.Windows.Media.Imaging.BitmapCacheOption.OnLoad; bi.EndInit(); bi.Freeze();
            if (_previewCache.Count > 120) _previewCache.Clear();
            _previewCache[bucket] = bi; return bi;
        }
        catch (Exception ex) when (ex is NotSupportedException or InvalidOperationException or IOException) { return null; }
    }
    public void CancelPreview() => _previewCts?.Cancel();

    private bool _askedPreviewTool;
    private System.Windows.Media.MediaPlayer? _scrub; private string? _scrubPath; private bool _scrubOpen, _scrubBusy;
    private TaskCompletionSource<bool>? _scrubOpened;

    /// <summary>One frame through a separate, silent Windows MediaPlayer (works for the formats Windows decodes; null otherwise).</summary>
    private async Task<System.Windows.Media.Imaging.BitmapSource?> ScrubPreviewAsync(double seconds, CancellationToken ct)
    {
        if (_file == null || _scrubBusy) return null;
        _scrubBusy = true;
        try
        {
            var path = _file.Path;
            if (_scrub == null || _scrubPath != path)
            {
                _scrub?.Close();
                _scrub = new System.Windows.Media.MediaPlayer { ScrubbingEnabled = true, Volume = 0 };
                _scrubPath = path; _scrubOpen = false;
                var opened = _scrubOpened = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
                _scrub.MediaOpened += (_, _) => opened.TrySetResult(true);
                _scrub.MediaFailed += (_, _) => opened.TrySetResult(false);
                _scrub.Open(new Uri(path));
                _scrub.Pause();
            }
            if (!_scrubOpen)
            {
                var done = await Task.WhenAny(_scrubOpened!.Task, Task.Delay(2500, ct));
                if (done != _scrubOpened.Task || !_scrubOpened.Task.Result) return null;
                _scrubOpen = true;
            }
            var p = _scrub; int w = p.NaturalVideoWidth, h = p.NaturalVideoHeight;
            if (w <= 0 || h <= 0) return null;
            p.Position = TimeSpan.FromSeconds(Math.Max(0, seconds));
            await Task.Delay(220, ct);                      // the decoder needs a moment to deliver the frame at the new position
            if (ct.IsCancellationRequested || _file?.Path != path) return null;
            int tw = 256, th = Math.Max(1, (int)Math.Round(256.0 * h / w));
            var dv = new System.Windows.Media.DrawingVisual();
            using (var dc = dv.RenderOpen()) dc.DrawVideo(p, new System.Windows.Rect(0, 0, tw, th));
            var rtb = new System.Windows.Media.Imaging.RenderTargetBitmap(tw, th, 96, 96, System.Windows.Media.PixelFormats.Pbgra32);
            rtb.Render(dv); rtb.Freeze();
            return rtb;
        }
        catch (Exception ex) when (ex is OperationCanceledException or InvalidOperationException or UriFormatException or System.ComponentModel.Win32Exception) { return null; }
        finally { _scrubBusy = false; }
    }

    public int Quality => _settings().VideoQuality;
    public void SetQuality(int level) { _settings().VideoQuality = level; _engine?.SetQuality(level); OnPropertyChanged(nameof(Quality)); Toast(level == 0 ? "Picture quality: fast" : level == 2 ? "Picture quality: high" : "Picture quality: balanced"); }
    public IReadOnlyList<(string Id, string Label)> AudioDevices => _engine?.AudioDevices ?? Array.Empty<(string, string)>();
    public string AudioDeviceId { get; private set; } = "auto";
    public void SetAudioDevice(string id) { AudioDeviceId = id; _engine?.SetAudioDevice(id); OnPropertyChanged(nameof(AudioDeviceId)); Toast("Sound output changed"); }
    public event Action? VideoEditRequested;
    public void RequestVideoEdit() { if (_file != null) VideoEditRequested?.Invoke(); }
    public event Action? VideoToolsRequested;
    public void RequestVideoTools() { if (_file != null) VideoToolsRequested?.Invoke(); }
    public double CurrentPosition => _engine?.Position ?? 0;
    public double CurrentDuration => _engine?.Duration ?? 0;
    private bool _deint;
    public bool Deinterlace { get => _deint; set { if (Set(ref _deint, value)) _engine?.SetDeinterlace(value); } }
    public bool CanAdjust => Has(VideoCaps.VideoAdjust);
    public bool CanEqualize => Has(VideoCaps.Equalizer);
    public string EqPreset { get => _settings().AudioEqPreset; set { _settings().AudioEqPreset = value; _engine?.SetEqualizer(value == "flat" ? null : value); OnPropertyChanged(nameof(EqPreset)); Toast("Equalizer: " + (AudioEqualizer.Presets.FirstOrDefault(p => p.Name == value).Label ?? value)); } }
    private void ApplyLookToEngine(IVideoEngine e)
    {
        e.SetNetworkOptions(_stream?.Headers.GetValueOrDefault("User-Agent"), _stream?.Headers.GetValueOrDefault("Referer"));
        e.SetCrop(null); e.SetZoom(_zoom); e.SetDeinterlace(_deint); e.SetQuality(_settings().VideoQuality); if (AudioDeviceId != "auto") e.SetAudioDevice(AudioDeviceId);
        for (int i = 0; i < 5; i++) e.SetAdjust(AdjNames[i], _adj[i]);
        e.SetEqualizer(_settings().AudioEqPreset == "flat" ? null : _settings().AudioEqPreset);
    }

    // ---- sleep timer and "after playback" actions (like MPC-HC / VLC) ----
    private readonly DispatcherTimer _sleepTimer = new();
    private DateTime _sleepAt;
    public int SleepMinutes { get; private set; }
    public AfterPlayback AfterAction { get; private set; } = AfterPlayback.Nothing;
    public void SetSleepTimer(int minutes)
    {
        _sleepTimer.Stop(); SleepMinutes = minutes; OnPropertyChanged(nameof(SleepMinutes));
        if (minutes <= 0) { Toast("Sleep timer off"); return; }
        _sleepAt = DateTime.UtcNow.AddMinutes(minutes);
        _sleepTimer.Interval = TimeSpan.FromSeconds(5);
        _sleepTimer.Tick -= SleepTick; _sleepTimer.Tick += SleepTick; _sleepTimer.Start();
        Toast($"Sleep timer: playback stops in {minutes} minutes");
    }
    private void SleepTick(object? s, EventArgs e)
    {
        if (DateTime.UtcNow < _sleepAt) return;
        _sleepTimer.Stop(); SleepMinutes = 0; OnPropertyChanged(nameof(SleepMinutes));
        Pause(); RunAfterAction();
    }
    public void SetAfterAction(AfterPlayback a) { AfterAction = a; OnPropertyChanged(nameof(AfterAction)); Toast(a switch { AfterPlayback.CloseApp => "When playback finishes: close Feather View", AfterPlayback.Sleep => "When playback finishes: put the PC to sleep", AfterPlayback.Shutdown => "When playback finishes: shut down the PC", _ => "When playback finishes: do nothing" }); }

    private void RunAfterAction()
    {
        var a = AfterAction; AfterAction = AfterPlayback.Nothing; OnPropertyChanged(nameof(AfterAction));
        try
        {
            switch (a)
            {
                case AfterPlayback.CloseApp: System.Windows.Application.Current.Shutdown(); break;
                case AfterPlayback.Sleep: System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("rundll32.exe", "powrprof.dll,SetSuspendState 0,1,0") { UseShellExecute = false, CreateNoWindow = true }); break;
                case AfterPlayback.Shutdown:
                    System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("shutdown.exe", "/s /t 60 /c \"Feather View: playback finished\"") { UseShellExecute = false, CreateNoWindow = true });
                    if (_dialogs.Confirm("Playback finished", "This PC will shut down in 60 seconds. Press the button to cancel the shutdown.", "Cancel shutdown"))
                        System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("shutdown.exe", "/a") { UseShellExecute = false, CreateNoWindow = true });
                    break;
            }
        }
        catch (Exception ex) { _log.Warn($"After-playback action failed ({ex.GetType().Name})."); }
    }

    // ---- bookmarks ----
    private BookmarkStore? _bookmarks;
    private BookmarkStore Bookmarks => _bookmarks ??= new BookmarkStore(System.IO.Path.Combine(_localAppData, "FeatherView", "bookmarks.json"), _log);
    public IReadOnlyList<Bookmark> CurrentBookmarks => _key == null ? Array.Empty<Bookmark>() : Bookmarks.For(_key);
    public void AddBookmark() { if (_key == null || _engine == null) return; var t = _engine.Position; Bookmarks.Add(_key, t); Toast("Bookmark added at " + TimeCode.Format(t)); }
    public void RemoveBookmark(Bookmark b) { if (_key != null) Bookmarks.Remove(_key, b); }
    public void ClearBookmarks() { if (_key != null) { Bookmarks.Clear(_key); Toast("Bookmarks cleared"); } }
    public void GoToBookmark(Bookmark b)
    {
        if (_engine == null) return;
        var t = Math.Clamp(b.Time, 0, Math.Max(0, _engine.Duration));
        _engine.Seek(t, exact: Has(VideoCaps.ExactSeek)); Position = t; HoldPosition(t);
    }

    // ---- subtitle download window / video adjustments window (opened by the view) ----
    public event Action? SubtitleDownloadRequested, AdjustRequested;
    public void RequestSubtitleDownload() { if (_file != null) SubtitleDownloadRequested?.Invoke(); }
    public void RequestAdjust() => AdjustRequested?.Invoke();
    public MediaFile? CurrentFile => _file;
    public ILog Log => _log;
    public AppSettings CurrentSettings => _settings();
    public void SaveSettingsNow() => SettingsChanged?.Invoke();
    public event Action? SettingsChanged;
    public void LoadSubtitleFromPath(string path) { if (_engine == null) return; _engine.AddExternalSubtitle(path); Toast("Subtitles loaded: " + System.IO.Path.GetFileName(path)); InfoReady?.Invoke(_engine.GetInfo()); }

    private string? _aspect;
    public string? AspectRatio => _aspect;
    public void SetAspect(string? ratio) { _aspect = ratio; _engine?.SetAspect(ratio); OnPropertyChanged(nameof(AspectRatio)); Toast(ratio == null ? "Aspect ratio: original" : "Aspect ratio " + ratio); }

    public bool CropActive { get; private set; }
    private VideoFit _fitBeforeCrop = VideoFit.Fit;

    /// <summary>Removes black bars that are part of the video itself (a wide film stored in a 16:9 frame): measures the current frame, crops them away and fills the window. Run again to undo.</summary>
    public void RemoveBlackBars()
    {
        if (_engine == null || _file == null) return;
        if (CropActive)
        {
            _engine.SetCrop(null); CropActive = false; OnPropertyChanged(nameof(CropActive));
            FitMode = _fitBeforeCrop; Toast("Black bars restored");
            return;
        }
        var tmp = Path.Combine(Path.GetTempPath(), "fv-bars-" + Guid.NewGuid().ToString("N") + ".png");
        CropRect? crop = null;
        try { if (_engine.SaveScreenshot(tmp) != null) crop = BarScanner.FromFile(tmp); }
        finally { try { if (File.Exists(tmp)) File.Delete(tmp); } catch { } }
        if (crop == null) { Toast("No black bars found in this frame (or the scene is too dark). Seek to a bright scene and try again."); return; }
        _engine.SetCrop(crop); CropActive = true; OnPropertyChanged(nameof(CropActive));
        _fitBeforeCrop = FitMode;
        if (IsExtendedEngine) FitMode = VideoFit.Fill;        // the cropped picture then also fills the window
        Toast($"Black bars removed ({crop.Width}x{crop.Height}, {crop.Aspect:0.00}:1). Run it again to undo.");
    }

    public VideoFit FitMode
    {
        get => _settings().VideoFit;
        set
        {
            _settings().VideoFit = value; _engine?.SetFit(value);
            OnPropertyChanged(nameof(FitMode));
            Toast(value switch { VideoFit.Fill => "Fill: edges cropped, no black bars", VideoFit.Stretch => "Stretch: picture fills the window", _ => "Fit: whole picture" });
        }
    }

    // ---- opening and engine choice ----
    private string? FindEngineLibrary() => EngineLocator.Find(AppContext.BaseDirectory, _localAppData);
    public bool EngineInstalled => FindEngineLibrary() != null;
    public string EngineStatusText
    {
        get
        {
            var p = FindEngineLibrary();
            return p == null ? "Not installed. Windows' built-in player is used. MKV, subtitles, audio tracks, frame stepping and many codecs need the extended engine."
                             : "Installed: " + p;
        }
    }

    private StreamInfo? _stream;
    public bool IsStream => _stream != null;

    /// <summary>Plays a web video: <paramref name="info"/> holds the direct stream address(es) found by the web video helper. Needs the extended engine.</summary>
    public void OpenStream(StreamInfo info)
    {
        var file = new MediaFile(info.VideoUrl, info.Title, 0, DateTime.UtcNow, MediaKind.Video);
        _stream = info;
        Open(file, forceExtended: true);
        PlaylistItemStarted?.Invoke(new MediaFile(info.PageUrl, info.Title, 0, DateTime.UtcNow, MediaKind.Video));   // lets the window show the title
    }

    public void Open(MediaFile file, bool forceExtended = false)
    {
        if (!forceExtended) _stream = null;
        Stop(); _previewCache.Clear(); _previewCts?.Cancel();
        // a video opened by hand: keep the queue when it belongs to it, otherwise a new queue starts
        if (Playlist.Count > 0) { if (_plFiles.ContainsKey(file.Path)) Playlist.SyncTo(file.Path); else { Playlist.Clear(); _plFiles.Clear(); } }
        PlaylistChanged();
        _file = file; _key = _stream != null ? null : PlaybackHistory.MakeKey(file.Path, file.Length, file.LastWriteUtc);      // web videos are not remembered
        _triedFallback = false; _aspect = null; _zoom = 1; CropActive = false; _abA = _abB = null; _rotation = 0; _speedIndex = NormalSpeed;
        OnPropertyChanged(nameof(HasMedia)); OnPropertyChanged(nameof(AbText)); OnPropertyChanged(nameof(SpeedText)); RaiseCommands();
        Position = 0; Duration = 0; IsPlaying = false; Notice = null; NoticeCanInstall = false;
        StartWith(ChooseEngine(preferMpv: forceExtended ? true : null));
    }

    private IVideoEngine ChooseEngine(bool? preferMpv)
    {
        var s = _settings();
        bool wantMpv = preferMpv ?? s.VideoEngine switch { VideoEnginePreference.Mpv => true, VideoEnginePreference.MediaFoundation => false, _ => FindEngineLibrary() != null };
        if (wantMpv)
        {
            var lib = FindEngineLibrary();
            if (lib != null && !_mpvBroken)
            {
                try
                {
                    MpvPlayer.Configure(lib);
                    if (MpvPlayer.IsAvailable(out var err)) return _mpv ??= new MpvEngine(lib, s);
                    _log.Warn("libmpv could not be loaded: " + err);
                }
                catch (Exception ex) { _log.Warn($"libmpv start failed ({ex.GetType().Name})."); }
                _mpvBroken = true;
                Notice = "The extended video engine could not be loaded, so Windows' built-in player is used.";
            }
            else if (lib == null) { Notice = "The extended video engine is not installed, so Windows' built-in player is used."; NoticeCanInstall = true; }
        }
        return _mf ??= new MediaFoundationEngine();
    }

    private void StartWith(IVideoEngine engine)
    {
        if (!ReferenceEquals(_engine, engine))
        {
            if (_engine != null) { Unhook(_engine); _engine.Stop(); }
            _engine = engine; Hook(engine);
            Surface = engine.Surface;
        }
        var s = _settings();
        _volume = Math.Clamp(s.VideoVolume, 0, engine.Capabilities.HasFlag(VideoCaps.Amplify) ? 300 : 100);
        _muted = s.VideoMuted;
        Playlist.Repeat = s.VideoRepeat != RepeatMode.Off ? s.VideoRepeat : (s.VideoLoop ? RepeatMode.One : RepeatMode.Off); Playlist.Shuffle = s.VideoShuffle; _loop = Playlist.Repeat == RepeatMode.One;
        OnPropertyChanged(nameof(RepeatMode)); OnPropertyChanged(nameof(RepeatTip)); OnPropertyChanged(nameof(RepeatIsOn)); OnPropertyChanged(nameof(RepeatIsOne)); OnPropertyChanged(nameof(ShuffleOn));
        engine.Volume = _volume; engine.Muted = _muted;
        _boost = s.VideoLoudnessBoost && engine.Capabilities.HasFlag(VideoCaps.Loudness); engine.LoudnessBoost = _boost;
        OnPropertyChanged(nameof(LoudnessEnabled)); OnPropertyChanged(nameof(LoudnessText)); engine.Loop = _loop; engine.Speed = 1;
        engine.ApplySettings(s);
        engine.SetFit(s.VideoFit); engine.SetAspect(_aspect); ApplyLookToEngine(engine);
        OnPropertyChanged(nameof(Volume)); OnPropertyChanged(nameof(VolumeMax)); OnPropertyChanged(nameof(IsMuted)); OnPropertyChanged(nameof(LoopEnabled)); OnPropertyChanged(nameof(EngineName));
        RaiseCaps();
        double start = s.VideoResume && _key != null ? _history.ResumePosition(_key) ?? 0 : 0;
        _resumed = start > 0;
        engine.Open(_file!.Path, start, s.VideoAutoplay);
        _timer.Start();
    }

    private bool _resumed;

    private void Hook(IVideoEngine e)
    {
        e.Opened += OnOpened; e.Ended += OnEnded; e.Failed += OnFailed;
        e.SurfaceContextRequested += OnSurfaceContext; e.SurfaceClicked += OnSurfaceClicked; e.SurfaceDoubleClicked += OnSurfaceDoubleClicked; e.SurfaceWheel += OnSurfaceWheel; e.SurfaceMoved += RegisterActivity;
    }
    private void Unhook(IVideoEngine e)
    {
        e.Opened -= OnOpened; e.Ended -= OnEnded; e.Failed -= OnFailed;
        e.SurfaceContextRequested -= OnSurfaceContext; e.SurfaceClicked -= OnSurfaceClicked; e.SurfaceDoubleClicked -= OnSurfaceDoubleClicked; e.SurfaceWheel -= OnSurfaceWheel; e.SurfaceMoved -= RegisterActivity;
    }

    public event Action? ContextMenuRequested;
    private void OnSurfaceContext() => ContextMenuRequested?.Invoke();
    private long _lastClickTick;
    private void OnSurfaceClicked() { _lastClickTick = Environment.TickCount64; TogglePlay(); }
    private void OnSurfaceDoubleClicked()
    {
        // the first click of a double click already paused/resumed: undo that so a double click only switches full screen
        if (Environment.TickCount64 - _lastClickTick < 700) { TogglePlay(); _lastClickTick = 0; }
        ToggleFullscreenRequested?.Invoke();
    }
    private void OnSurfaceWheel(int delta) => Volume += delta > 0 ? 5 : -5;

    private void OnOpened()
    {
        if (_engine == null) return;
        Duration = _engine.Duration;
        if (_resumed) Toast("Resumed at " + TimeCode.Format(_engine.Position));
        RaiseCaps();
        if (_stream?.AudioUrl is { } audioUrl) _engine.AddExternalAudio(audioUrl);       // streams with separate sound (YouTube and others)
        InfoReady?.Invoke(_engine.GetInfo());
        IsPlaying = _engine.IsPlaying;
    }

    private void OnEnded()
    {
        IsPlaying = false;
        if (_file != null && _key != null) { _history.Record(_key, _file.Name, _file.Path, 0, _duration); _history.Save(); }
        if (Playlist.Count > 1)
        {
            // series: the next video starts by itself (Repeat One is handled by the engine itself; the end of the list stops or wraps)
            var next = Playlist.Next(auto: true);
            if (next != null) PlayPath(next);
            else { Toast("Playlist finished"); RunAfterAction(); }
        }
        else if (Playlist.Repeat == RepeatMode.All && _engine != null) { _engine.Seek(0, exact: false); _engine.Play(); IsPlaying = _engine.IsPlaying; }   // a single video with "repeat all" simply repeats
        else RunAfterAction();
    }

    private void OnFailed(string message)
    {
        IsPlaying = false;
        // The built-in player cannot do MKV and many codecs: try the extended engine automatically when it is installed.
        if (_engine is MediaFoundationEngine && !_triedFallback && _file != null && FindEngineLibrary() != null && !_mpvBroken)
        {
            _triedFallback = true;
            var lib = FindEngineLibrary()!;
            try
            {
                MpvPlayer.Configure(lib);
                if (MpvPlayer.IsAvailable(out _)) { StartWith(_mpv ??= new MpvEngine(lib, _settings())); return; }
            }
            catch (Exception ex) { _log.Warn($"libmpv fallback failed ({ex.GetType().Name})."); _mpvBroken = true; }
        }
        bool canInstall = _engine is MediaFoundationEngine && FindEngineLibrary() == null;
        Notice = canInstall
            ? "Windows' built-in player cannot play this video. The extended video engine supports many more formats (MKV, HEVC, AV1 and others)."
            : "This video could not be played. It may be damaged or use an unsupported format.";
        NoticeCanInstall = canInstall;
        _log.Warn("Video failed: " + (message.Length > 200 ? message[..200] : message));
    }

    private void RaiseCaps()
    {
        foreach (var n in new[] { nameof(CanFrameStep), nameof(CanAbLoop), nameof(CanScreenshot), nameof(CanExternalSubtitles), nameof(CanExternalAudio), nameof(CanChapters),
                                  nameof(CanSubtitleTracks), nameof(CanAudioTracks), nameof(CanDelays), nameof(CanAspect), nameof(CanRotate), nameof(CanAdjust), nameof(CanEqualize), nameof(EngineName) })
            OnPropertyChanged(n);
        RaiseCommands();
    }

    // ---- transport ----
    private void Tick()
    {
        if (_engine == null) return;
        _engine.Poll();
        if (!_seeking)
        {
            var p = _engine.Position;
            // right after a seek the player still reports the OLD position for a moment: keep showing the target until it arrives
            if (_seekTarget is double target)
            {
                if (Math.Abs(p - target) < 2.0 || Environment.TickCount64 - _seekStamp > 15000) _seekTarget = null; else p = target;
            }
            Position = p;
        }
        if (_engine.Duration > 0) Duration = _engine.Duration;
        IsPlaying = _engine.IsPlaying;
        if (IsPlaying && ++_ticks % 60 == 0) SaveProgress(flush: false);
        if (_fullscreen) { if (++_idleTicks >= Math.Max(8, _settings().FullscreenControlsHideSeconds * 4) && _controlsVisible) ControlsVisible = false; }   // 4 ticks per second
        else { _idleTicks = 0; if (!_controlsVisible) ControlsVisible = true; }
    }

    public void TogglePlay() { if (_engine == null || _file == null) return; if (_engine.IsPlaying) { _engine.Pause(); SaveProgress(flush: true); } else _engine.Play(); IsPlaying = _engine.IsPlaying; }
    public void Resume() { if (_engine != null && _file != null && !_engine.IsPlaying) { _engine.Play(); IsPlaying = _engine.IsPlaying; } }
    public void Pause() { if (_engine != null && _engine.IsPlaying) { _engine.Pause(); IsPlaying = false; SaveProgress(flush: true); } }
    private void HoldPosition(double target) { _seekTarget = target; _seekStamp = Environment.TickCount64; }

    public void SeekRelative(double seconds)
    {
        if (_engine == null) return;
        var from = _seekTarget ?? _engine.Position;      // repeated key presses add up even before the player has caught up
        var t = Math.Clamp(from + seconds, 0, Math.Max(0, _engine.Duration));
        _engine.Seek(t, exact: Has(VideoCaps.ExactSeek)); Position = t; HoldPosition(t);
    }

    public void BeginSeek() { _seeking = true; _scrubTarget = null; }

    /// <summary>While the thumb is dragged: only the time label moves (and, on fast engines, a throttled preview). The real seek happens once, on release.</summary>
    public void SeekTo(double seconds)
    {
        Position = seconds;
        if (!Has(VideoCaps.ExactSeek)) return;           // the built-in player seeks slowly on big files: wait for the release
        _scrubTarget = seconds;
        if (!_scrubTimer.IsEnabled) _scrubTimer.Start();
    }

    public void EndSeek(double seconds)
    {
        _seeking = false; _scrubTimer.Stop(); _scrubTarget = null;
        _engine?.Seek(seconds, exact: Has(VideoCaps.ExactSeek));
        Position = seconds; HoldPosition(seconds);
    }

    private void SetSpeedIndex(int i)
    {
        i = Math.Clamp(i, 0, SpeedSteps.Length - 1);
        while (!IsExtendedEngine && (SpeedSteps[i] < 0.25 || SpeedSteps[i] > 4)) i += SpeedSteps[i] < 0.25 ? 1 : -1;   // the built-in player is limited to 0.25x - 4x
        _speedIndex = i; if (_engine != null) _engine.Speed = SpeedSteps[_speedIndex]; OnPropertyChanged(nameof(SpeedText)); }
    private void ChangeSpeed(int d) => SetSpeedIndex(_speedIndex + d);
    public void SetSpeed(double s) { var i = Array.IndexOf(SpeedSteps, s); if (i >= 0) SetSpeedIndex(i); }
    public IReadOnlyList<double> Speeds => SpeedSteps;

    private void CycleAbLoop()
    {
        if (_engine == null) return;
        if (_abA == null) { _abA = _engine.Position; Toast("Loop start set"); }
        else if (_abB == null) { if (_engine.Position > _abA) { _abB = _engine.Position; _engine.SetAbLoop(_abA, _abB); Toast("Looping A-B"); } else _abA = _engine.Position; }
        else { _abA = _abB = null; _engine.SetAbLoop(null, null); Toast("Loop cleared"); }
        OnPropertyChanged(nameof(AbText));
    }

    private void RotateVideo() { _rotation = (_rotation + 90) % 360; _engine?.SetRotation(_rotation); }

    private void GoToTime()
    {
        if (_engine == null) return;
        var text = _dialogs.Prompt("Go to time", "Enter a time such as 90, 1:30 or 1:02:03.", TimeCode.Format(_engine.Position));
        if (text == null) return;
        if (TimeCode.Parse(text) is double t) { var tt = Math.Min(t, Math.Max(0, _engine.Duration)); _engine.Seek(tt, exact: Has(VideoCaps.ExactSeek)); Position = tt; HoldPosition(tt); }
        else _dialogs.Error("Go to time", "That is not a valid time.");
    }

    // ---- screenshots, external files ----
    private void Screenshot()
    {
        if (_engine == null || _file == null) return;
        try
        {
            var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.MyPictures), "Feather View");
            var stamp = TimeCode.Format(_engine.Position).Replace(':', '-');
            var baseName = Path.GetFileNameWithoutExtension(_file.Name) + "_" + stamp;
            var path = Path.Combine(dir, baseName + ".png");
            for (int i = 2; File.Exists(path); i++) path = Path.Combine(dir, $"{baseName} ({i}).png");
            var saved = _engine.SaveScreenshot(path);
            Toast(saved != null ? "Screenshot saved to Pictures\\Feather View" : "The screenshot could not be saved");
        }
        catch (Exception ex) { _log.Warn($"Screenshot failed ({ex.GetType().Name})."); Toast("The screenshot could not be saved"); }
    }

    private void LoadSubtitle()
    {
        var p = _dialogs.PickFile("Load subtitles", "Subtitles|*.srt;*.ass;*.ssa;*.vtt;*.sub;*.idx;*.sup|All files|*.*");
        if (p == null || _engine == null) return;
        _engine.AddExternalSubtitle(p); Toast("Subtitles loaded");
        InfoReady?.Invoke(_engine.GetInfo());
    }

    private void LoadAudio()
    {
        var p = _dialogs.PickFile("Load audio track", "Audio|*.mp3;*.aac;*.m4a;*.ac3;*.dts;*.flac;*.mka;*.ogg;*.wav|All files|*.*");
        if (p == null || _engine == null) return;
        _engine.AddExternalAudio(p); Toast("Audio track loaded");
    }

    // ---- extended engine download ----
    private async Task InstallEngineAsync()
    {
        var dl = new EngineDownloader(Http, log: _log);
        var dir = EngineLocator.EngineDir(_localAppData);
        EngineManifest m;
        try { m = await dl.GetManifestAsync(); }
        catch (UpdateException ex)
        {
            _dialogs.Error("Extended video support", ex.Message + $"\n\nYou can also copy libmpv-2.dll into this folder yourself:\n{dir}");
            return;
        }
        var ok = _dialogs.Confirm("Extended video support",
            $"Download the extended video engine {m.Version}?\n\nIt is the open-source mpv/FFmpeg player library ({m.License ?? "LGPL"}) and adds MKV and many more formats, subtitles, audio tracks and frame stepping. " +
            "Some video formats are covered by patents in some countries; you are responsible for using them lawfully. The download is checked before it is installed.", "Download");
        if (!ok) return;
        var cts = new CancellationTokenSource();
        var progress = _dialogs.ShowDownloadProgress("Downloading extended video support", () => cts.Cancel());
        try { await dl.InstallAsync(m, dir, progress, cts.Token); }
        catch (OperationCanceledException) { _dialogs.CloseDownloadProgress(); return; }
        catch (UpdateException ex) { _dialogs.CloseDownloadProgress(); _dialogs.Error("Extended video support", ex.Message); return; }
        catch (Exception ex) { _log.Warn($"Engine download failed ({ex.GetType().Name})."); _dialogs.CloseDownloadProgress(); _dialogs.Error("Extended video support", "The download failed."); return; }
        _dialogs.CloseDownloadProgress();
        _mpvBroken = false;
        OnPropertyChanged(nameof(EngineStatusText)); OnPropertyChanged(nameof(EngineInstalled));
        _dialogs.Info("Extended video support", "Installed. The current video will now reopen with the extended engine.");
        if (_file != null) { var f = _file; Stop(); _file = f; _key = PlaybackHistory.MakeKey(f.Path, f.Length, f.LastWriteUtc); Notice = null; NoticeCanInstall = false; _triedFallback = true; StartWith(ChooseEngine(preferMpv: true)); }
    }

    // ---- lifecycle ----
    public void ApplySettings() => _engine?.ApplySettings(_settings());

    public void Stop()
    {
        _timer.Stop(); _scrubTimer.Stop(); _seekTarget = null; _scrubTarget = null; _seeking = false;
        if (_engine != null && _file != null) SaveProgress(flush: true);
        _engine?.Stop();
        _file = null; _key = null; IsPlaying = false;
        OnPropertyChanged(nameof(HasMedia)); RaiseCommands();
    }

    private void SaveProgress(bool flush)
    {
        if (_engine == null || _file == null || _key == null) return;
        var pos = _engine.Position; var dur = _engine.Duration;
        if (dur <= 0) return;
        _history.Record(_key, _file.Name, _file.Path, pos, dur);
        if (flush) _history.Save();
    }

    private void Toast(string message) { StatusMessage = message; _toast.Stop(); _toast.Start(); }

    public void Dispose()
    {
        Stop();
        _toast.Stop();
        _history.Save();
        if (_engine != null) Unhook(_engine);
        _mf?.Dispose(); _mpv?.Dispose();
    }
}
