using System.Collections.ObjectModel;
using System.IO;
using System.Net.Http;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Media;
using FeatherView.Core.Mvvm;
using FeatherView.Core.Settings;
using FeatherView.Core.Video;
using FeatherView.Services;

namespace FeatherView.ViewModels;

/// <summary>Logic of the "Download subtitles" window (OpenSubtitles search with the user's own API key and account).</summary>
public sealed class SubtitleSearchViewModel : ObservableObject
{
    private static readonly HttpClient Http = new() { Timeout = TimeSpan.FromSeconds(40) };
    private readonly MediaFile _video;
    private readonly AppSettings _settings;
    private readonly Action _saveSettings;
    private readonly Action<string> _loadSubtitle;
    private readonly string _appVersion, _fallbackDir;
    private readonly ILog _log;
    private OpenSubtitlesClient? _client;
    private string _apiKey, _user, _languages, _query, _status = "", _password = "";
    private bool _busy;
    private SubtitleResult? _selected;

    public SubtitleSearchViewModel(MediaFile video, AppSettings settings, Action saveSettings, Action<string> loadSubtitle, string appVersion, string localAppData, ILog log)
    {
        _video = video; _settings = settings; _saveSettings = saveSettings; _loadSubtitle = loadSubtitle; _appVersion = appVersion; _log = log;
        _fallbackDir = Path.Combine(localAppData, "FeatherView", "subtitles");
        _apiKey = settings.OpenSubtitlesApiKey; _user = settings.OpenSubtitlesUser; _languages = settings.SubtitleDownloadLanguages;   // a key typed by the user is optional: the app has its own
        _password = SecretStore.Unprotect(settings.OpenSubtitlesPasswordProtected);
        _query = OpenSubtitlesClient.QueryFromFileName(video.Name);
        SearchCommand = new AsyncRelayCommand(SearchAsync, ex => { Status = "Something went wrong: " + ex.Message; Busy = false; });
        DownloadCommand = new AsyncRelayCommand(DownloadAsync, ex => { Status = "Something went wrong: " + ex.Message; Busy = false; });
        Status = !HasAnyKey ? "Subtitle search is not set up in this build of Feather View. Ask the publisher, or add your own free OpenSubtitles API key under Advanced."
                           : "Press Search. Subtitles that match this exact file are listed first.";
    }

    public ObservableCollection<SubtitleResult> Results { get; } = new();
    public string VideoName => _video.Name;
    public string ApiKey { get => _apiKey; set => Set(ref _apiKey, value); }
    public string User { get => _user; set => Set(ref _user, value); }
    public string Password { get => _password; set => Set(ref _password, value); }
    public string Languages { get => _languages; set => Set(ref _languages, value); }
    public string Query { get => _query; set => Set(ref _query, value); }
    public string Status { get => _status; private set => Set(ref _status, value); }
    public bool Busy { get => _busy; private set { if (Set(ref _busy, value)) OnPropertyChanged(nameof(CanAct)); } }
    public bool CanAct => !Busy;
    public SubtitleResult? Selected { get => _selected; set => Set(ref _selected, value); }
    /// <summary>The key typed by the user, otherwise the key that ships with the app.</summary>
    private string EffectiveKey => !string.IsNullOrWhiteSpace(ApiKey) ? ApiKey.Trim() : EmbeddedKeys.OpenSubtitlesApiKey;
    public bool HasBuiltInKey => !string.IsNullOrWhiteSpace(EmbeddedKeys.OpenSubtitlesApiKey);
    public bool HasAnyKey => !string.IsNullOrWhiteSpace(EffectiveKey);
    public bool NeedsOwnKey => !HasBuiltInKey;          // only then the key box is shown
    public bool NeedsAccount => false;
    public bool HasAccount => !string.IsNullOrWhiteSpace(_apiKey) && !string.IsNullOrWhiteSpace(_user);
    public AsyncRelayCommand SearchCommand { get; }
    public AsyncRelayCommand DownloadCommand { get; }

    private void Remember()
    {
        _settings.OpenSubtitlesApiKey = ApiKey.Trim(); _settings.OpenSubtitlesUser = User.Trim();
        _settings.OpenSubtitlesPasswordProtected = SecretStore.Protect(Password); _settings.SubtitleDownloadLanguages = string.IsNullOrWhiteSpace(Languages) ? "en" : Languages.Trim();
        _saveSettings();
    }

    private OpenSubtitlesClient Client()
    {
        _client ??= new OpenSubtitlesClient(Http, EffectiveKey, _appVersion, _log);
        return _client;
    }

    private async Task SearchAsync()
    {
        if (Busy) return;
        Busy = true; Results.Clear(); Status = "Searching...";
        Remember(); _client = new OpenSubtitlesClient(Http, EffectiveKey, _appVersion, _log);
        try
        {
            var hash = await Task.Run(() => OpenSubtitlesClient.ComputeHash(_video.Path));
            var list = await Client().SearchAsync(Query, hash, Languages);
            foreach (var r in list.OrderByDescending(r => r.HashMatch).ThenByDescending(r => r.Downloads)) Results.Add(r);
            Status = list.Count == 0 ? "No subtitles found. Try a shorter search text or another language." : $"{list.Count} subtitles found. Select one and press Download.";
        }
        catch (SubtitleServiceException ex) { Status = ex.Message; }
        finally { Busy = false; }
    }

    private async Task DownloadAsync()
    {
        if (Busy || Selected is not { } r) { if (Selected == null) Status = "Select a subtitle in the list first."; return; }
        Busy = true; Status = "Downloading...";
        Remember();
        try
        {
            var c = Client();
            if (!string.IsNullOrWhiteSpace(User) && !string.IsNullOrWhiteSpace(Password)) await c.LoginAsync(User.Trim(), Password);   // optional: a free account gets more downloads per day
            var text = await c.DownloadAsync(r.FileId);
            var path = SavePath(r.Language);
            await File.WriteAllTextAsync(path, text, new System.Text.UTF8Encoding(false));
            _loadSubtitle(path);
            Status = "Downloaded and loaded: " + Path.GetFileName(path);
        }
        catch (SubtitleServiceException ex) { Status = ex.Message; }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException) { _log.Warn($"Subtitle save failed ({ex.GetType().Name})."); Status = "The subtitle could not be saved."; }
        finally { Busy = false; }
    }

    /// <summary>"Movie.en.srt" next to the video (never overwriting), or in the app's own folder when that folder is read-only.</summary>
    private string SavePath(string language)
    {
        var baseName = Path.GetFileNameWithoutExtension(_video.Name) + (string.IsNullOrWhiteSpace(language) ? "" : "." + language);
        foreach (var dir in new[] { Path.GetDirectoryName(_video.Path)!, _fallbackDir })
        {
            try
            {
                Directory.CreateDirectory(dir);
                var p = Path.Combine(dir, baseName + ".srt");
                for (int i = 2; File.Exists(p); i++) p = Path.Combine(dir, $"{baseName} ({i}).srt");
                using (File.Create(p)) { }          // proves the folder is writable
                return p;
            }
            catch (UnauthorizedAccessException) { }
            catch (IOException) { }
        }
        throw new IOException("No writable folder for the subtitle.");
    }
}
