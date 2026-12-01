namespace FeatherView.Core.Infrastructure;

/// <summary>Versions are dates: 2026.12.01 (a second release on the same day is 2026.12.01.2). The assembly stores it as 2026.12.1(.2).</summary>
public static class AppVersion
{
    public static string Format(Version? v)
    {
        if (v == null) return "0";
        if (v.Major < 1000) return v.Revision > 0 ? v.ToString() : v.ToString(3);                 // old numbering such as 2.1.29
        var s = $"{v.Major}.{v.Minor:00}.{Math.Max(v.Build, 0):00}";
        return v.Revision > 0 ? s + "." + v.Revision : s;
    }

    /// <summary>The version of the running program, formatted as a date.</summary>
    public static string Of(System.Reflection.Assembly a) => Format(a.GetName().Version);
}
