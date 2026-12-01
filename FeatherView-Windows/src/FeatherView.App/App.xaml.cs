using System.IO;
using System.Windows;
using FeatherView.Core.Infrastructure;
using FeatherView.Core.Media;
using FeatherView.Core.Settings;
using FeatherView.Core.Tabs;
using FeatherView.Core.Video;
using FeatherView.Services;
using FeatherView.ViewModels;
using FeatherView.Views;

namespace FeatherView;

public partial class App : Application
{
    private SingleInstance? _single;

    private static void BringToFront(Window w)
    {
        if (w.WindowState == WindowState.Minimized) w.WindowState = WindowState.Normal;
        w.Show(); w.Activate();
        var was = w.Topmost; w.Topmost = true; w.Topmost = was;     // Windows only lets a background app to the front this way (the Always on top choice is kept)
        w.Focus();
    }

    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        var startupWatch = System.Diagnostics.Stopwatch.StartNew();

        // Command-line helpers used by the installer / uninstaller: (re)write or remove the "Open with" registration, then exit
        if (e.Args.Contains("--register") || e.Args.Contains("--unregister"))
        {
            try
            {
                if (e.Args.Contains("--unregister")) FileAssociations.Unregister();
                else FileAssociations.Register(Environment.ProcessPath ?? System.Reflection.Assembly.GetExecutingAssembly().Location);
            }
            catch (Exception) { /* the registry may be locked down: nothing else to do */ }
            Shutdown(); return;
        }

        // portable mode: a file "portable.txt" next to the program keeps settings, history and logs in a "data" folder beside it
        var appData = SettingsTransfer.PortableDataFolder(AppContext.BaseDirectory) ?? Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData);
        var log = new FileLog(Path.Combine(appData, "FeatherView", "featherview.log"));
        var version = FeatherView.Core.Infrastructure.AppVersion.Of(typeof(App).Assembly);
        log.Info($"Feather View {version} starting");

        DispatcherUnhandledException += (_, a) =>
        {
            log.Error("Unhandled UI error", a.Exception);
            MessageBox.Show("Something unexpected happened, but Feather View kept running. Details were written to the log file.", "Feather View", MessageBoxButton.OK, MessageBoxImage.Warning);
            a.Handled = true;
        };
        AppDomain.CurrentDomain.UnhandledException += (_, a) => log.Error("Fatal error", a.ExceptionObject as Exception);
        TaskScheduler.UnobservedTaskException += (_, a) => { log.Error("Background task error", a.Exception); a.SetObserved(); };

        var settingsService = new SettingsService(SettingsService.DefaultPath(appData), log);
        var settings = settingsService.Load();

        // One window: a second launch hands its file to the running instance (which opens a new tab) and quits.
        if (settings.SingleInstance)
        {
            _single = new SingleInstance();
            if (!_single.TryBecomePrimary())
            {
                var files = e.Args.Where(a => !a.StartsWith('-')).Select(a => { try { return Path.GetFullPath(a); } catch (Exception) { return a; } }).ToList();
                if (_single.SendToPrimary(files, TimeSpan.FromSeconds(6))) { log.Info("Handed the file to the running window."); _single.Dispose(); Shutdown(); return; }
                log.Warn("The running window did not answer; starting a separate window.");
                _single.Dispose(); _single = null;      // fall through: behave like a normal start
            }
        }
        var theme = new ThemeService();
        theme.Apply(settings.Theme);
        var thumbs = new ThumbnailService(settings.ThumbnailSize, settings.ThumbnailCacheItems, settings.ThumbnailParallelism, log);
        var dialogs = new WpfDialogService(theme);
        var history = new PlaybackHistory(Path.Combine(appData, "FeatherView", "playback.json"), log);
        var localAppData = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        var vm = new MainViewModel(settings, settingsService, thumbs, dialogs, theme, log,
            main => new VideoPlayerViewModel(() => main.Settings, dialogs, history, localAppData, log));
        var library = new MediaLibrary(Path.Combine(appData, "FeatherView", "library.json"), log);
        vm.Library = library; MediaItemViewModel.Library = library;
        vm.Updates = new UpdateController(dialogs, settingsService, () => vm.Settings, version, log);
        vm.RefreshRecent(); vm.RefreshQuickAccess();
        // Make sure Feather View is in the "Open with" list (pictures and videos). Cheap, per user, and repeated after updates so it never goes stale.
        if (settings.RegisterOpenWith)
        {
            var stamp = (Environment.ProcessPath ?? "") + "|" + version;
            if (settings.OpenWithRegisteredFor != stamp)
                _ = Task.Run(() =>
                {
                    try { FileAssociations.Register(Environment.ProcessPath ?? ""); settings.OpenWithRegisteredFor = stamp; settingsService.Save(settings); }
                    catch (Exception ex) { log.Warn($"Open-with registration skipped ({ex.GetType().Name})."); }
                });
        }

        var window = new MainWindow(vm, theme);
        MainWindow = window;
        window.Show();
        log.Info($"Start-up: window shown after {startupWatch.ElapsedMilliseconds} ms");

        vm.SessionPath = Path.Combine(appData, "FeatherView", "session.json");
        bool restored = false;
        if (settings.RestoreSession && new SessionStore(vm.SessionPath, log).Load() is { Tabs.Count: > 0 } session)
        {
            vm.Tabs.LoadSession(session); restored = true;
        }
        var arg = e.Args.FirstOrDefault(a => !a.StartsWith('-'));
        if (arg != null) { if (restored) vm.Tabs.OpenInNewTab(arg); else vm.OpenPath(arg); }

        _single?.StartListening(files => Dispatcher.BeginInvoke(new Action(() =>
        {
            foreach (var f in files) vm.Tabs.OpenInNewTab(f);       // every file gets its own tab
            BringToFront(window);
        })), log);

        Exit += (_, _) => { _single?.Dispose(); vm.Updates.InstallPendingOnExit(); };   // a downloaded update is installed when the app closes

        // Quiet daily update check a few seconds after start-up; the user is asked before anything is downloaded.
        _ = Dispatcher.InvokeAsync(async () =>
        {
            await Task.Delay(TimeSpan.FromSeconds(5));
            try { await vm.Updates.CheckAutomaticallyAsync(); } catch (Exception ex) { log.Warn($"Update check skipped ({ex.GetType().Name})."); }
        });
    }
}
