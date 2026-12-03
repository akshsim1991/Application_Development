using System.Windows;

namespace FeatherView.Views;

public sealed record ShortcutItem(string Keys, string What);
public sealed record ShortcutGroup(string Title, IReadOnlyList<ShortcutItem> Items);

public partial class ShortcutsWindow : Window
{
    public ShortcutsWindow()
    {
        InitializeComponent();
        Groups.ItemsSource = new[]
        {
            new ShortcutGroup("Browsing", new ShortcutItem[]
            {
                new("Left / Right", "Previous / next picture or video (in the gallery: move the selection)"), new("Home / End", "First / last"),
                new("G", "Switch between gallery and viewer"), new("Enter / double-click", "Open (several videos ticked: play them as a playlist)"),
                new("F5", "Refresh the folder"), new("F2", "Rename the file"), new("Shift+F2", "Batch rename the selected files"), new("N / P", "Next / previous file (video: next / previous in the folder)"), new("E", "Show the file in Explorer"), new("Ctrl+Shift+C", "Copy the file path"), new("Alt+Enter", "Properties"), new("F3 or Ctrl+F", "Search"), new("Ctrl+U", "Play from a web address (YouTube, Vimeo, Facebook...)"), new("Ctrl+Shift+D", "Find duplicates"), new("Delete", "Move to the Recycle Bin"),
                new("Ctrl+T / Ctrl+W", "New tab / close tab"), new("Ctrl+Shift+T", "Reopen the last closed tab"), new("Ctrl+Tab / Ctrl+Shift+Tab", "Next / previous tab"), new("Ctrl+F", "Search"), new("Ctrl+O / Ctrl+Shift+O", "Open file / folder"), new("Page Up / Page Down", "Previous / next file"), new("F10", "Open the ... menu"), new("F1", "This list"),
            }),
            new ShortcutGroup("Selecting", new ShortcutItem[]
            {
                new("Ctrl+A", "Select all"), new("Shift+arrows", "Extend the selection"), new("Ctrl+arrows, Ctrl+Space", "Move without selecting / tick the current picture"),
                new("Ctrl+click / Shift+click", "Add one / select a range"), new("Drag a rectangle", "Select the thumbnails inside"), new("Esc", "Clear the selection"),
            }),
            new ShortcutGroup("Pictures", new ShortcutItem[]
            {
                new("+ / - / mouse wheel", "Zoom"), new("0 / 1", "Fit to window / actual size"), new("R / L", "Rotate right / left"), new("Ctrl+C", "Copy the picture"),
                new("C", "Crop a picture, or trim and crop a video (opens the editor)"), new("Ctrl+Shift+S", "Save a copy with the current rotation / flip"), new("Ctrl+D", "Add to favorites"), new("Alt+1 ... Alt+5, Alt+0", "Rate 1-5 stars / clear the rating"), new("Ctrl+K", "Keywords"), new("Ctrl+P", "Print"), new("S", "Slideshow"), new("I", "Details panel"), new("T", "Thumbnail strip"), new("Ctrl+B", "Sidebar"), new("F / F11", "Full screen"),
            }),
            new ShortcutGroup("Videos", new ShortcutItem[]
            {
                new("Space", "Play / pause"), new("Left / Right", "Seek 5 seconds (the controls stay hidden in full screen until you move the mouse)"),
                new("Ctrl+Left / Ctrl+Right", "Seek 30 seconds"), new("Up / Down / wheel", "Volume"), new("M", "Mute"), new("[ / ]", "Slower / faster"),
                new(", / .", "Previous / next frame (extended engine)"), new("A", "Repeat A-B"), new("Ctrl+L", "Loop"), new("Ctrl+J", "Go to time"), new("Ctrl+S", "Save a screenshot"),
                new("Shift+Left / Shift+Right", "Previous / next video of the playlist"), new("Z", "Cycle picture fit: Fit, Fill, Stretch"), new("Shift+Z", "Remove black bars built into the video (again: undo)"), new("B", "Add a bookmark here"), new("Ctrl+M", "Merge the selected videos"), new("Ctrl+Page Up / Down", "Previous / next chapter"), new("Double-click", "Full screen"), new("Esc", "Leave full screen"),
            }),
        };
    }
    private void Close_Click(object sender, RoutedEventArgs e) => Close();
}
