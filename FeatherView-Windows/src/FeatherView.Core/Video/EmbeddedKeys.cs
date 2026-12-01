namespace FeatherView.Core.Video;

/// <summary>
/// The subtitle service key that ships with the public build, so users never have to enter anything.
/// The repository copy is empty: the release build (GitHub Actions) overwrites this file from the repository secret OPENSUBTITLES_API_KEY.
/// </summary>
public static class EmbeddedKeys
{
    public static string OpenSubtitlesApiKey => "";
}
