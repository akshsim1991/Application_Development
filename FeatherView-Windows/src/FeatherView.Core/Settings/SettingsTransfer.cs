namespace FeatherView.Core.Settings;

/// <summary>Export and import of the settings file (for a new PC or a backup) and the portable-mode switch.</summary>
public static class SettingsTransfer
{
    /// <summary>Copies the settings to a file the user chose. Saved credentials (the protected password) are left out.</summary>
    public static void Export(AppSettings settings, string destination)
    {
        var copy = SettingsJson.Deserialize(SettingsJson.Serialize(settings)) ?? new AppSettings();
        copy.OpenSubtitlesPasswordProtected = "";                 // protected for this Windows user only, useless (and not wanted) elsewhere
        copy.OpenWithRegisteredFor = ""; copy.PendingUpdatePath = null; copy.PendingUpdateSha256 = null; copy.PendingUpdateVersion = null;
        File.WriteAllText(destination, SettingsJson.Serialize(copy));
    }

    /// <summary>Reads an exported file. Returns null when it is not a Feather View settings file.</summary>
    public static AppSettings? Import(string source)
    {
        try
        {
            var s = SettingsJson.Deserialize(File.ReadAllText(source));
            if (s == null) return null;
            s.Normalize(); return s;
        }
        catch (Exception ex) when (ex is IOException or System.Text.Json.JsonException or UnauthorizedAccessException) { return null; }
    }

    /// <summary>Portable mode: a file named "portable.txt" next to the program keeps settings, history and logs in a "data" folder beside it (for a USB stick).</summary>
    public static string? PortableDataFolder(string appDirectory)
    {
        try { return File.Exists(Path.Combine(appDirectory, "portable.txt")) ? Path.Combine(appDirectory, "data") : null; }
        catch (IOException) { return null; }
    }
}
