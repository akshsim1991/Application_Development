using System.Diagnostics;
using FeatherView.Core.Media;
using FeatherView.Core.Settings;
using FeatherView.Core.Video;
using Xunit;

namespace FeatherView.Tests;

public class FeatureCoreTests : IDisposable
{
    private readonly string _dir = Path.Combine(Path.GetTempPath(), "fv-feat-" + Guid.NewGuid().ToString("N"));
    public FeatureCoreTests() => Directory.CreateDirectory(_dir);
    public void Dispose() { try { Directory.Delete(_dir, true); } catch { } }

    private MediaFile Mk(string name, byte[] data)
    {
        var p = Path.Combine(_dir, name); File.WriteAllBytes(p, data);
        var fi = new FileInfo(p); return new MediaFile(p, name, fi.Length, fi.LastWriteTimeUtc, MediaTypes.Classify(p));
    }

    // ---- duplicates ----
    [Fact]
    public void FindsExactDuplicatesByContentNotName()
    {
        var big = Enumerable.Range(0, 200000).Select(i => (byte)(i * 31)).ToArray();
        var big2 = (byte[])big.Clone(); big2[150000] ^= 1;          // same size, same first 64 KB, different tail
        var files = new[] { Mk("a.jpg", big), Mk("copy of a.jpg", big), Mk("b.jpg", big2), Mk("c.jpg", new byte[] { 1, 2, 3 }), Mk("d.jpg", new byte[] { 1, 2, 3 }), Mk("e.jpg", new byte[] { 9 }) };
        var groups = DuplicateFinder.FindExact(files);
        Assert.Equal(2, groups.Count);
        Assert.Contains(groups, g => g.Files.Select(f => f.Name).OrderBy(x => x).SequenceEqual(new[] { "a.jpg", "copy of a.jpg" }));
        Assert.Contains(groups, g => g.Files.Select(f => f.Name).OrderBy(x => x).SequenceEqual(new[] { "c.jpg", "d.jpg" }));
        Assert.All(groups, g => Assert.True(g.Exact));
    }

    [Fact]
    public void DifferenceHashAndClustering()
    {
        var ramp = Enumerable.Range(0, 72).Select(i => (byte)((i % 9) * 20)).ToArray();                 // increasing to the right: no bit set
        var rampDown = Enumerable.Range(0, 72).Select(i => (byte)(200 - (i % 9) * 20)).ToArray();       // decreasing: all 64 bits set
        Assert.Equal(0UL, DuplicateFinder.DifferenceHash(ramp));
        Assert.Equal(ulong.MaxValue, DuplicateFinder.DifferenceHash(rampDown));
        Assert.Equal(64, DuplicateFinder.Distance(0, ulong.MaxValue));
        var f = Mk("x.jpg", new byte[] { 1 });
        var items = new[] { (f, 0UL), (f with { Name = "y" }, 0b111UL), (f with { Name = "z" }, ulong.MaxValue) };
        var g = DuplicateFinder.ClusterSimilar(items, 5);
        Assert.Single(g); Assert.Equal(2, g[0].Files.Count); Assert.False(g[0].Exact);
    }

    // ---- ratings, labels, keywords ----
    [Fact]
    public void LibraryKeepsRatingLabelAndKeywordsAcrossRestarts()
    {
        var path = Path.Combine(_dir, "lib.json");
        var lib = new MediaLibrary(path);
        lib.SetRating("/p/A.jpg", 4); lib.SetLabel("/p/A.jpg", ColorLabel.Green); lib.SetKeywords("/p/A.jpg", MediaLibrary.ParseKeywords("holiday, Family; holiday"));
        lib.SetRating("/p/B.jpg", 9);          // clamped
        lib.Save();
        var again = new MediaLibrary(path);
        var t = again.Get("/P/a.JPG");           // paths are case-insensitive like Windows
        Assert.Equal(4, t.Rating); Assert.Equal(ColorLabel.Green, t.Label); Assert.Equal(new[] { "holiday", "Family" }, t.Keywords);
        Assert.Equal(5, again.Get("/p/b.jpg").Rating);
        Assert.True(again.MatchesKeyword("/p/a.jpg", "fam"));
        again.Move("/p/a.jpg", "/p/new.jpg"); Assert.Equal(4, again.Get("/p/new.jpg").Rating); Assert.Equal(0, again.Get("/p/a.jpg").Rating);
        again.SetRating("/p/new.jpg", 0); again.SetLabel("/p/new.jpg", ColorLabel.None); again.SetKeywords("/p/new.jpg", Array.Empty<string>());
        again.Save(); Assert.True(new MediaLibrary(path).Get("/p/new.jpg").IsEmpty);
    }

    // ---- batch rename ----
    [Fact]
    public void BatchRenamePlansAndAppliesWithoutCollisions()
    {
        var a = Mk("IMG_1.jpg", new byte[] { 1 }).Path; var b = Mk("IMG_2.jpg", new byte[] { 2 }).Path; var c = Mk("IMG_3.JPG", new byte[] { 3 }).Path;
        var plan = BatchRename.Plan(new[] { a, b, c }, "Trip {n:3}", start: 1);
        Assert.Equal(new[] { "Trip 001.jpg", "Trip 002.jpg", "Trip 003.JPG" }, plan.Select(p => Path.GetFileName(p.To)));
        Assert.All(plan, p => Assert.Null(p.Problem));
        var done = BatchRename.Apply(plan);
        Assert.Equal(3, done.Count); Assert.True(File.Exists(Path.Combine(_dir, "Trip 002.jpg"))); Assert.False(File.Exists(a));
    }

    [Fact]
    public void BatchRenameShiftedNumbersDoNotCollideAndDuplicatesAreReported()
    {
        var a = Mk("1.png", new byte[] { 1 }).Path; var b = Mk("2.png", new byte[] { 2 }).Path;
        var plan = BatchRename.Plan(new[] { a, b }, "{n}", start: 2);           // 1.png -> 2.png (taken by the other file in the batch), 2.png -> 3.png
        Assert.All(plan, p => Assert.Null(p.Problem));
        BatchRename.Apply(plan);
        Assert.Equal(new byte[] { 1 }, File.ReadAllBytes(Path.Combine(_dir, "2.png"))); Assert.Equal(new byte[] { 2 }, File.ReadAllBytes(Path.Combine(_dir, "3.png")));
        var same = BatchRename.Plan(new[] { Path.Combine(_dir, "2.png"), Path.Combine(_dir, "3.png") }, "same");
        Assert.All(same, p => Assert.NotNull(p.Problem));
        var exists = BatchRename.Plan(new[] { Path.Combine(_dir, "2.png") }, "3");   // 3.png exists and is not part of this batch
        Assert.NotNull(exists[0].Problem);
        var find = BatchRename.Plan(new[] { Mk("Holiday Photo.jpg", new byte[] { 5 }).Path }, "{name}", find: "photo", replace: "pic", caseMode: "upper");
        Assert.Equal("HOLIDAY PIC.jpg", Path.GetFileName(find[0].To), ignoreCase: false);   // the extension is kept as it was
    }

    // ---- codec hints, formats ----
    [Fact]
    public void RawAndHeicFilesAreRecognisedAndHaveInstallHints()
    {
        Assert.Equal(MediaKind.Image, MediaTypes.Classify("a.CR2")); Assert.Equal(MediaKind.Image, MediaTypes.Classify("b.heic")); Assert.Equal(MediaKind.Image, MediaTypes.Classify("c.jxl"));
        Assert.Equal("Raw Image Extension", CodecHints.For("x.nef")!.Name); Assert.Equal("HEIF Image Extensions", CodecHints.For(".HEIC")!.Name);
        Assert.Null(CodecHints.For("p.png"));
    }

    // ---- settings export / import / portable ----
    [Fact]
    public void SettingsExportDropsSecretsAndImportRoundTrips()
    {
        var s = new AppSettings { Theme = AppTheme.Amoled, OpenSubtitlesApiKey = "key", OpenSubtitlesPasswordProtected = "SECRET" }; s.Normalize();
        var f = Path.Combine(_dir, "export.json");
        SettingsTransfer.Export(s, f);
        Assert.DoesNotContain("SECRET", File.ReadAllText(f));
        var back = SettingsTransfer.Import(f)!;
        Assert.Equal(AppTheme.Amoled, back.Theme); Assert.Equal("key", back.OpenSubtitlesApiKey); Assert.Equal("", back.OpenSubtitlesPasswordProtected);
        File.WriteAllText(Path.Combine(_dir, "bad.json"), "not json"); Assert.Null(SettingsTransfer.Import(Path.Combine(_dir, "bad.json")));
        Assert.Null(SettingsTransfer.PortableDataFolder(_dir));
        File.WriteAllText(Path.Combine(_dir, "portable.txt"), ""); Assert.Equal(Path.Combine(_dir, "data"), SettingsTransfer.PortableDataFolder(_dir));
    }

    // ---- video tools: argument building ----
    [Fact]
    public void TrimGifAndAudioArguments()
    {
        var copy = VideoTools.TrimArgs("in.mp4", "out.mp4", 5, 12.5, copy: true);
        Assert.Contains("copy", copy); Assert.Equal("7.5", copy[Array.IndexOf(copy, "-t") + 1]); Assert.Equal("5", copy[Array.IndexOf(copy, "-ss") + 1]);
        Assert.Contains("libx264", VideoTools.TrimArgs("in.mp4", "out.mp4", 5, 12.5, copy: false));
        Assert.Contains("libmp3lame", VideoTools.ExtractAudioArgs("in.mp4", "a.mp3", mp3: true)); Assert.Contains("copy", VideoTools.ExtractAudioArgs("in.mp4", "a.m4a", mp3: false));
        var gif = VideoTools.GifArgs("in.mp4", "o.gif", 1, 3, 480, 12);
        Assert.Contains("fps=12,scale=480:-1", gif[Array.IndexOf(gif, "-vf") + 1]);
    }
}

public class VideoToolsIntegrationTests
{
    [SkippableFact]
    public async Task TrimExtractAndGifWithRealFfmpeg()
    {
        var ff = Environment.GetEnvironmentVariable("FV_FFMPEG") is { Length: > 0 } e && File.Exists(e) ? e : FfmpegLocator.Find(AppContext.BaseDirectory, Path.GetTempPath());
        Skip.If(ff == null, "ffmpeg not installed");
        var dir = Path.Combine(Path.GetTempPath(), "fv-vt-" + Guid.NewGuid().ToString("N")); Directory.CreateDirectory(dir);
        try
        {
            var src = Path.Combine(dir, "src.mp4");
            var psi = new ProcessStartInfo(ff!) { UseShellExecute = false, RedirectStandardError = true };
            foreach (var a in new[] { "-y", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc=size=320x240:rate=25", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000", "-t", "6", "-c:v", "libx264", "-g", "25", "-pix_fmt", "yuv420p", "-c:a", "aac", src }) psi.ArgumentList.Add(a);
            using (var p = Process.Start(psi)!) { var err = p.StandardError.ReadToEnd(); p.WaitForExit(); Assert.True(p.ExitCode == 0, err); }
            var tools = new VideoTools(ff!); var m = new VideoMerger(ff!);

            var cut = await tools.TrimAsync(src, Path.Combine(dir, "cut.mp4"), 2, 4, copy: false);
            Assert.True(cut.Success, cut.Error); Assert.InRange((await m.ProbeAsync(cut.Output)).Duration, 1.7, 2.4);
            var fast = await tools.TrimAsync(src, Path.Combine(dir, "fast.mp4"), 1, 5, copy: true);
            Assert.True(fast.Success, fast.Error); Assert.False(fast.Reencoded); Assert.InRange((await m.ProbeAsync(fast.Output)).Duration, 3.0, 5.2);
            Assert.False((await tools.TrimAsync(src, Path.Combine(dir, "bad.mp4"), 4, 2, copy: true)).Success);

            var audio = await tools.ExtractAudioAsync(src, Path.Combine(dir, "sound.m4a"), mp3: false);
            Assert.True(audio.Success, audio.Error); Assert.True(new FileInfo(audio.Output).Length > 1000);
            var gif = await tools.MakeGifAsync(src, Path.Combine(dir, "clip.gif"), 1, 2, 160, 10);
            Assert.True(gif.Success, gif.Error); Assert.Equal(0x47, File.ReadAllBytes(gif.Output)[0]);   // "G" of GIF89a
            Assert.False((await tools.TrimAsync(src, Path.Combine(dir, "cut.mp4"), 0, 1, copy: true)).Success);      // never overwrites
        }
        finally { Directory.Delete(dir, true); }
    }
}

public class BlackBarTests
{
    private static byte[] Frame(int w, int h, int top, int bottom, int left = 0, int right = 0, byte content = 120, byte black = 6)
    {
        var f = new byte[w * h];
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) f[y * w + x] = (y < top || y >= h - bottom || x < left || x >= w - right) ? black : content;
        return f;
    }

    [Fact]
    public void DetectsLetterboxBarsTopAndBottom()
    {
        var c = BlackBars.Detect(Frame(1920, 1080, 138, 138), 1920, 1080)!;
        Assert.Equal(0, c.X); Assert.Equal(138, c.Y); Assert.Equal(1920, c.Width); Assert.InRange(c.Height, 802, 806);
        Assert.InRange(c.Aspect, 2.3, 2.45);
    }

    [Fact]
    public void DetectsPillarBoxAndFourSidedBars()
    {
        var p = BlackBars.Detect(Frame(1920, 1080, 0, 0, 240, 240), 1920, 1080)!; Assert.Equal(240, p.X); Assert.Equal(1440, p.Width);
        var all = BlackBars.Detect(Frame(1280, 720, 40, 40, 60, 60), 1280, 720)!; Assert.Equal(60, all.X); Assert.Equal(40, all.Y); Assert.Equal(1160, all.Width); Assert.Equal(640, all.Height);
    }

    [Fact]
    public void IgnoresFramesWithoutBarsAndTooDarkFrames()
    {
        Assert.Null(BlackBars.Detect(Frame(640, 360, 0, 0), 640, 360));                 // no bars
        Assert.Null(BlackBars.Detect(Frame(640, 360, 2, 2), 640, 360));                 // under 2 percent
        Assert.Null(BlackBars.Detect(new byte[640 * 360], 640, 360));                   // completely black
        Assert.Null(BlackBars.Detect(Frame(640, 360, 150, 150), 640, 360));             // a dark scene: content would shrink below half
        var noisy = Frame(1920, 1080, 100, 100); for (int i = 0; i < 5; i++) noisy[50 * 1920 + i * 7] = 200;    // a few bright specks inside a bar
        Assert.Equal(100, BlackBars.Detect(noisy, 1920, 1080)!.Y);
    }
}

public class CropMathTests
{
    private static void Near(double a, double b) => Assert.InRange(a, b - 1e-6, b + 1e-6);

    [Fact]
    public void MoveAndClampStayInsideThePicture()
    {
        var b = FeatherView.Core.Imaging.CropMath.Move(new(0.2, 0.2, 0.5, 0.5), 0.9, -0.9);
        Near(b.X, 0.5); Near(b.Y, 0); Near(b.W, 0.5);
        var c = FeatherView.Core.Imaging.CropMath.Clamp(new(-1, 2, 5, 0));
        Assert.True(c.X >= 0 && c.Right <= 1 && c.Bottom <= 1 && c.H >= FeatherView.Core.Imaging.CropMath.MinSize);
    }

    [Fact]
    public void FixedShapesAreRespectedInPixels()
    {
        // a 3000x2000 picture: the full frame cropped to 1:1 is 2000x2000 in the middle
        var sq = FeatherView.Core.Imaging.CropMath.WithAspect(FeatherView.Core.Imaging.CropMath.Full, 1, 3000, 2000);
        var (x, y, w, h) = FeatherView.Core.Imaging.CropMath.ToPixels(sq, 3000, 2000);
        Assert.Equal((500, 0, 2000, 2000), (x, y, w, h));
        var wide = FeatherView.Core.Imaging.CropMath.WithAspect(FeatherView.Core.Imaging.CropMath.Full, 16.0 / 9, 3000, 2000);
        var p = FeatherView.Core.Imaging.CropMath.ToPixels(wide, 3000, 2000);
        Assert.Equal(3000, p.W); Assert.InRange((double)p.W / p.H, 1.77, 1.78);
    }

    [Fact]
    public void ResizingByEdgesAndCornersWithAndWithoutAShape()
    {
        var b = new FeatherView.Core.Imaging.CropBox(0.25, 0.25, 0.5, 0.5);
        var free = FeatherView.Core.Imaging.CropMath.Resize(b, "R", 0.1, 0);
        Near(free.X, 0.25); Near(free.W, 0.6);
        var tl = FeatherView.Core.Imaging.CropMath.Resize(b, "TL", -0.1, -0.05);
        Near(tl.X, 0.15); Near(tl.Y, 0.2); Near(tl.Right, 0.75); Near(tl.Bottom, 0.75);
        var locked = FeatherView.Core.Imaging.CropMath.Resize(b, "BR", 0.1, 0.0, aspect: 1, imageW: 1000, imageH: 1000);       // square stays square
        Near(locked.W, locked.H); Near(locked.X, 0.25);
        var tooFar = FeatherView.Core.Imaging.CropMath.Resize(b, "R", 5, 0);
        Near(tooFar.Right, 1);
        var tiny = FeatherView.Core.Imaging.CropMath.Resize(b, "L", 5, 0);
        Assert.True(tiny.W >= FeatherView.Core.Imaging.CropMath.MinSize);
    }
}

public class FramePreviewIntegrationTests
{
    [SkippableFact]
    public async Task ExtractsAJpegFrameFromAVideo()
    {
        var ff = Environment.GetEnvironmentVariable("FV_FFMPEG") is { Length: > 0 } e && File.Exists(e) ? e : FeatherView.Core.Video.FfmpegLocator.Find(AppContext.BaseDirectory, Path.GetTempPath());
        Skip.If(ff == null, "ffmpeg not installed");
        var dir = Path.Combine(Path.GetTempPath(), "fv-prev-" + Guid.NewGuid().ToString("N")); Directory.CreateDirectory(dir);
        try
        {
            var src = Path.Combine(dir, "src.mp4");
            var psi = new System.Diagnostics.ProcessStartInfo(ff!) { UseShellExecute = false, RedirectStandardError = true };
            foreach (var a in new[] { "-y", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc=size=640x360:rate=25", "-t", "5", "-c:v", "libx264", "-pix_fmt", "yuv420p", src }) psi.ArgumentList.Add(a);
            using (var p = System.Diagnostics.Process.Start(psi)!) { var err = p.StandardError.ReadToEnd(); p.WaitForExit(); Assert.True(p.ExitCode == 0, err); }
            var jpg = await FeatherView.Core.Video.FramePreview.ExtractAsync(ff!, src, 2.5, 200);
            Assert.NotNull(jpg); Assert.Equal(0xFF, jpg![0]); Assert.Equal(0xD8, jpg[1]);         // JPEG start marker
            Assert.Null(await FeatherView.Core.Video.FramePreview.ExtractAsync(ff!, Path.Combine(dir, "missing.mp4"), 1, 200));
        }
        finally { Directory.Delete(dir, true); }
    }
}

public class YtDlpTests
{
    [Theory]
    [InlineData("https://www.youtube.com/watch?v=abc", true)]
    [InlineData("youtube.com/watch?v=abc", true)]
    [InlineData("  \"https://vimeo.com/123\"  ", true)]
    [InlineData("file:///C:/secret.txt", false)]
    [InlineData("javascript:alert(1)", false)]
    [InlineData("--exec calc", false)]
    [InlineData("hello world", false)]
    [InlineData("", false)]
    public void OnlyWebAddressesAreAccepted(string text, bool ok) => Assert.Equal(ok, FeatherView.Core.Video.YtDlp.TryParseUrl(text, out _));

    [Fact]
    public void DirectMediaAddressesNeedNoHelper()
    {
        Assert.True(FeatherView.Core.Video.YtDlp.IsDirectMedia(new Uri("https://cdn.example.com/a/b/movie.MP4?token=1")));
        Assert.True(FeatherView.Core.Video.YtDlp.IsDirectMedia(new Uri("https://live.example.com/stream.m3u8")));
        Assert.False(FeatherView.Core.Video.YtDlp.IsDirectMedia(new Uri("https://www.youtube.com/watch?v=abc")));
    }

    [Fact]
    public void ParsesSeparateVideoAndAudioStreamsWithHeaders()
    {
        const string json = """
        {"title":"A talk","duration":125.5,"is_live":false,"requested_formats":[
          {"url":"https://v.example/video.mp4","vcodec":"avc1","acodec":"none","http_headers":{"User-Agent":"UA/1","Referer":"https://site.example/"}},
          {"url":"https://v.example/audio.m4a","vcodec":"none","acodec":"mp4a"}]}
        """;
        var s = FeatherView.Core.Video.YtDlp.ParseJson(json, "https://site.example/watch");
        Assert.Equal("A talk", s.Title); Assert.Equal(125.5, s.Duration); Assert.Equal("https://v.example/video.mp4", s.VideoUrl); Assert.Equal("https://v.example/audio.m4a", s.AudioUrl);
        Assert.Equal("UA/1", s.Headers["user-agent"]); Assert.False(s.IsLive);
    }

    [Fact]
    public void ParsesASingleCombinedStreamAndRejectsEmptyAnswers()
    {
        var s = FeatherView.Core.Video.YtDlp.ParseJson("""{"title":"Clip","url":"https://v.example/c.mp4","http_headers":{"Referer":"r"}}""", "p");
        Assert.Equal("https://v.example/c.mp4", s.VideoUrl); Assert.Null(s.AudioUrl); Assert.Equal("r", s.Headers["Referer"]);
        Assert.Throws<FeatherView.Core.Video.YtDlpException>(() => FeatherView.Core.Video.YtDlp.ParseJson("""{"title":"x"}""", "p"));
    }

    [Fact]
    public void ArgumentsEndWithTheAddressAfterDoubleDash_AndQualityIsAFormatSelector()
    {
        var a = FeatherView.Core.Video.YtDlp.Args("https://x.example/?a=1", 720);
        Assert.Equal("--", a[^2]); Assert.Equal("https://x.example/?a=1", a[^1]);
        Assert.Equal("bv*[height<=?720]+ba/b[height<=?720]/best", FeatherView.Core.Video.YtDlp.FormatSelector(720));
        Assert.Equal("ba/b", FeatherView.Core.Video.YtDlp.FormatSelector(0));
    }

    [Fact]
    public void ReadsTheShaListAndTranslatesErrors()
    {
        const string sums = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa *yt-dlp\nbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb  yt-dlp.exe\n";
        Assert.Equal(new string('b', 64), FeatherView.Core.Video.YtDlp.ExpectedHash(sums, "yt-dlp.exe"));
        Assert.Null(FeatherView.Core.Video.YtDlp.ExpectedHash(sums, "other.exe"));
        Assert.Contains("signed in", FeatherView.Core.Video.YtDlp.FriendlyError("ERROR: [youtube] x: Sign in to confirm your age"));
        Assert.Contains("not a video page", FeatherView.Core.Video.YtDlp.FriendlyError("ERROR: Unsupported URL: https://x"));
    }
}
