using System.Windows.Media;
using FeatherView.Core.Media;
using FeatherView.Core.Mvvm;
using FeatherView.Services;

namespace FeatherView.ViewModels;

/// <summary>
/// One tile in the gallery. The thumbnail loads lazily: the binding only reads <see cref="Thumbnail"/> for tiles that the
/// virtualized list actually realizes, so off-screen files cost nothing. Pixels live in the bounded LRU cache, not here.
/// </summary>
public sealed class MediaItemViewModel : ObservableObject
{
    private readonly ThumbnailService _thumbs;
    private bool _requested, _failed, _selected, _gaveUp, _hasThumb;

    public MediaItemViewModel(MediaFile file, ThumbnailService thumbs) { File = file; _thumbs = thumbs; }

    public MediaFile File { get; }
    public string Name => File.Name;
    /// <summary>"VIDEO" text only while there is no preview picture; with one, a small play badge is shown instead.</summary>
    public bool ShowVideoLabel => IsVideo && !_hasThumb;
    public bool ShowPlayBadge => IsVideo && _hasThumb;
    public bool IsVideo => File.Kind == MediaKind.Video;
    public bool Failed { get => _failed; private set => Set(ref _failed, value); }
    /// <summary>Ticked with the check box in the thumbnail (multi-selection for batch actions).</summary>
    public bool IsChecked { get => _checked; set { if (Set(ref _checked, value)) { CheckedTotal += value ? 1 : -1; CheckedChanged?.Invoke(); } } }
    /// <summary>How many tiles are ticked right now (kept as a counter: counting thousands of items on every change made big folders slow).</summary>
    public static int CheckedTotal { get; private set; }
    public static void ResetChecked() => CheckedTotal = 0;
    private bool _checked;
    public static event Action? CheckedChanged;
    // rating / colour label badge on the thumbnail
    public static FeatherView.Core.Media.MediaLibrary? Library { get; set; }
    private FeatherView.Core.Media.MediaTag Tag => Library?.Get(File.Path) ?? new FeatherView.Core.Media.MediaTag();
    public string StarsText => Tag.Rating > 0 ? new string('★', Tag.Rating) : "";
    public bool HasStars => Tag.Rating > 0;
    public bool HasLabel => Tag.Label != FeatherView.Core.Media.ColorLabel.None;
    public System.Windows.Media.Brush LabelBrush => Tag.Label switch
    {
        FeatherView.Core.Media.ColorLabel.Red => System.Windows.Media.Brushes.IndianRed, FeatherView.Core.Media.ColorLabel.Yellow => System.Windows.Media.Brushes.Gold,
        FeatherView.Core.Media.ColorLabel.Green => System.Windows.Media.Brushes.MediumSeaGreen, FeatherView.Core.Media.ColorLabel.Blue => System.Windows.Media.Brushes.CornflowerBlue,
        FeatherView.Core.Media.ColorLabel.Purple => System.Windows.Media.Brushes.MediumPurple, _ => System.Windows.Media.Brushes.Transparent,
    };
    public void RefreshTag() { OnPropertyChanged(nameof(StarsText)); OnPropertyChanged(nameof(HasStars)); OnPropertyChanged(nameof(HasLabel)); OnPropertyChanged(nameof(LabelBrush)); }
    public bool IsSelected { get => _selected; set => Set(ref _selected, value); }

    public ImageSource? Thumbnail
    {
        get
        {
            if (_thumbs.TryGet(File, out var t)) { _hasThumb = true; return t; }
            if (!_requested && !_gaveUp && File.Kind != MediaKind.Unknown) { _requested = true; _ = LoadAsync(); }
            return null;
        }
    }

    private async Task LoadAsync()
    {
        try
        {
            var t = await _thumbs.LoadAsync(File);
            if (t == null) { _gaveUp = true; if (File.Kind == MediaKind.Image) Failed = true; }
            else _hasThumb = true;
        }
        catch (OperationCanceledException) { }
        finally { _requested = false; OnPropertyChanged(nameof(Thumbnail)); OnPropertyChanged(nameof(ShowVideoLabel)); OnPropertyChanged(nameof(ShowPlayBadge)); }
    }

    /// <summary>Lets a recycled tile request its thumbnail again if the cache evicted it.</summary>
    public void Refresh() { _requested = false; OnPropertyChanged(nameof(Thumbnail)); }
}
