using System.IO;
using System.IO.Pipes;
using System.Text;
using FeatherView.Core.Infrastructure;

namespace FeatherView.Services;

/// <summary>
/// One Feather View window per Windows user: a second launch (for example opening another picture in Explorer) hands its file to the
/// running window, which opens it in a new tab, and then quits. The pipe is limited to the current user and only existing paths are accepted.
/// </summary>
public sealed class SingleInstance : IDisposable
{
    private readonly string _pipeName = "FeatherView-Open-" + Environment.UserName.Replace('\\', '_');
    private Mutex? _mutex;
    private CancellationTokenSource? _cts;

    /// <summary>True when this process is the first (primary) instance.</summary>
    public bool TryBecomePrimary()
    {
        _mutex = new Mutex(initiallyOwned: true, @"Local\FeatherView-SingleInstance", out bool created);
        if (!created) { _mutex.Dispose(); _mutex = null; }
        return created;
    }

    /// <summary>Sends the files to the running instance. Returns false when it could not be reached (then the caller just starts normally).</summary>
    public bool SendToPrimary(IEnumerable<string> paths, TimeSpan timeout)
    {
        var deadline = DateTime.UtcNow + timeout;
        while (DateTime.UtcNow < deadline)
        {
            try
            {
                using var client = new NamedPipeClientStream(".", _pipeName, PipeDirection.Out, PipeOptions.CurrentUserOnly);
                client.Connect(500);
                using var w = new StreamWriter(client, new UTF8Encoding(false));
                foreach (var p in paths) w.WriteLine(p);
                w.WriteLine("");           // an empty message just brings the window to the front
                w.Flush();
                return true;
            }
            catch (Exception ex) when (ex is TimeoutException or IOException or UnauthorizedAccessException) { Thread.Sleep(150); }
        }
        return false;
    }

    /// <summary>Starts listening; <paramref name="onFiles"/> is called on a background thread with the received paths (possibly none).</summary>
    public void StartListening(Action<IReadOnlyList<string>> onFiles, ILog log)
    {
        _cts = new CancellationTokenSource();
        var ct = _cts.Token;
        _ = Task.Run(async () =>
        {
            while (!ct.IsCancellationRequested)
            {
                try
                {
                    await using var server = new NamedPipeServerStream(_pipeName, PipeDirection.In, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
                    await server.WaitForConnectionAsync(ct).ConfigureAwait(false);
                    using var r = new StreamReader(server, new UTF8Encoding(false));
                    var list = new List<string>();
                    string? line;
                    while ((line = await r.ReadLineAsync(ct).ConfigureAwait(false)) != null && list.Count < 64)
                    {
                        line = line.Trim();
                        if (line.Length is > 0 and < 32768 && (File.Exists(line) || Directory.Exists(line))) list.Add(line);
                    }
                    onFiles(list);
                }
                catch (OperationCanceledException) { break; }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or ObjectDisposedException) { log.Warn($"Single-instance listener hiccup ({ex.GetType().Name})."); await Task.Delay(300, CancellationToken.None).ConfigureAwait(false); }
            }
        });
    }

    public void Dispose()
    {
        try { _cts?.Cancel(); } catch { }
        try { _mutex?.ReleaseMutex(); } catch { }
        _mutex?.Dispose();
    }
}
