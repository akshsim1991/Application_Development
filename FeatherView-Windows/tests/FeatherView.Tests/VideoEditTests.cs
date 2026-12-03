using System.Diagnostics;
using FeatherView.Core.Imaging;
using FeatherView.Core.Video;
using Xunit;

namespace FeatherView.Tests;

public class SegmentTests
{
    [Fact]
    public void NormalizeSortsMergesAndClamps()
    {
        var r = Segments.Normalize(new[] { new Segment(20, 30), new Segment(5, 10), new Segment(9, 12), new Segment(28, 99), new Segment(40, 40.01) }, 50);
        Assert.Equal(new[] { new Segment(5, 12), new Segment(20, 50) }, r);
    }

    [Fact]
    public void NormalizeFixesReversedAndDropsTiny()
    {
        var r = Segments.Normalize(new[] { new Segment(10, 4), new Segment(2, 2.05) }, 0);
        Assert.Equal(new[] { new Segment(4, 10) }, r);
    }

    [Fact]
    public void InvertKeepsTheRest()
    {
        var keep = Segments.Invert(new[] { new Segment(10, 20), new Segment(50, 60) }, 100);
        Assert.Equal(new[] { new Segment(0, 10), new Segment(20, 50), new Segment(60, 100) }, keep);
        Assert.Equal(new[] { new Segment(0, 100) }, Segments.Invert(Array.Empty<Segment>(), 100));
        Assert.Empty(Segments.Invert(new[] { new Segment(0, 100) }, 100));
        Assert.Equal(new[] { new Segment(5, 100) }, Segments.Invert(new[] { new Segment(0, 5) }, 100));
    }

    [Fact]
    public void CropFilterIsEvenAndInsideThePicture()
    {
        Assert.Equal("crop=960:540:480:270", VideoEdit.CropFilter(new CropBox(0.25, 0.25, 0.5, 0.5), 1920, 1080));
        var odd = VideoEdit.CropFilter(new CropBox(0.001, 0.001, 0.999, 0.999), 641, 361);
        var n = odd["crop=".Length..].Split(':').Select(int.Parse).ToArray();
        Assert.True(n[0] % 2 == 0 && n[1] % 2 == 0 && n[2] % 2 == 0 && n[3] % 2 == 0);
        Assert.True(n[2] + n[0] <= 641 && n[3] + n[1] <= 361);
    }

    [Fact]
    public void JoinArgsBuildsAConcatGraph()
    {
        var a = VideoEdit.JoinArgs("in.mp4", "out.mp4", new[] { new Segment(1, 2), new Segment(5, 7.5) }, "crop=100:100:0:0", hasAudio: true);
        var g = a[Array.IndexOf(a, "-filter_complex") + 1];
        Assert.Contains("concat=n=2:v=1:a=1[v][a]", g); Assert.Contains("atrim=start=5:end=7.5", g); Assert.Contains("crop=100:100:0:0", g);
        var silent = VideoEdit.JoinArgs("in.mp4", "out.mp4", new[] { new Segment(1, 2), new Segment(5, 7) }, null, hasAudio: false);
        Assert.Contains("a=0[v]", silent[Array.IndexOf(silent, "-filter_complex") + 1]); Assert.DoesNotContain("[a]", silent);
    }

    [Fact]
    public void TrimArgsWithCropReencodes()
    {
        var a = VideoTools.TrimArgs("in.mp4", "out.mp4", 1, 3, copy: true, cropFilter: "crop=100:100:0:0");
        Assert.Contains("libx264", a); Assert.Contains("crop=100:100:0:0", a); Assert.DoesNotContain("copy", a);
    }
}

public class VideoEditIntegrationTests
{
    [SkippableFact]
    public async Task MultiPartTrimAndCropWithRealFfmpeg()
    {
        var ff = Environment.GetEnvironmentVariable("FV_FFMPEG") is { Length: > 0 } e && File.Exists(e) ? e : FfmpegLocator.Find(AppContext.BaseDirectory, Path.GetTempPath());
        Skip.If(ff == null, "ffmpeg not installed");
        var dir = Path.Combine(Path.GetTempPath(), "fv-ve-" + Guid.NewGuid().ToString("N")); Directory.CreateDirectory(dir);
        try
        {
            var src = Path.Combine(dir, "src.mp4");
            var psi = new ProcessStartInfo(ff!) { UseShellExecute = false, RedirectStandardError = true };
            foreach (var a in new[] { "-y", "-loglevel", "error", "-f", "lavfi", "-i", "testsrc=size=320x240:rate=25", "-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000", "-t", "8", "-c:v", "libx264", "-g", "25", "-pix_fmt", "yuv420p", "-c:a", "aac", src }) psi.ArgumentList.Add(a);
            using (var p = Process.Start(psi)!) { var err = p.StandardError.ReadToEnd(); p.WaitForExit(); Assert.True(p.ExitCode == 0, err); }
            var edit = new VideoEdit(ff!); var m = new VideoMerger(ff!);
            var parts = new[] { new Segment(1, 3), new Segment(5, 7) };

            var joined = await edit.RunAsync(src, dir, "src", parts, joined: true, fastCopy: false, cropFilter: null, hasAudio: true);
            Assert.True(joined.Success, joined.Error); Assert.Single(joined.Outputs);
            var jp = await m.ProbeAsync(joined.Outputs[0]); Assert.InRange(jp.Duration, 3.6, 4.5); Assert.True(jp.HasAudio);

            var sep = await edit.RunAsync(src, dir, "src", parts, joined: false, fastCopy: false, cropFilter: null, hasAudio: true);
            Assert.True(sep.Success, sep.Error); Assert.Equal(2, sep.Outputs.Count); Assert.All(sep.Outputs, o => Assert.InRange(m.ProbeAsync(o).Result.Duration, 1.6, 2.5));

            var crop = VideoEdit.CropFilter(new CropBox(0, 0, 0.5, 0.5), 320, 240);
            var cropped = await edit.RunAsync(src, dir, "src", new[] { new Segment(0, 8) }, joined: false, fastCopy: true, cropFilter: crop, hasAudio: true);
            Assert.True(cropped.Success, cropped.Error);
            var cp = await m.ProbeAsync(cropped.Outputs[0]); Assert.Equal(160, cp.Width); Assert.Equal(120, cp.Height);

            var silentJoined = await edit.RunAsync(src, dir, "silent", parts, joined: true, fastCopy: false, cropFilter: crop, hasAudio: false);
            Assert.True(silentJoined.Success, silentJoined.Error);
            Assert.False((await edit.RunAsync(src, dir, "x", Array.Empty<Segment>(), true, false, null, true)).Success);
        }
        finally { Directory.Delete(dir, true); }
    }
}
