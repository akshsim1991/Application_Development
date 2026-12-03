using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Shapes;
using FeatherView.Services;
using FeatherView.ViewModels;

namespace FeatherView.Views;

/// <summary>Trim (several marked parts) and crop of a video. The picture follows the slider; marked parts are drawn as coloured bands on the timeline.</summary>
public partial class VideoEditWindow : Window
{
    private readonly VideoEditViewModel _vm;

    public VideoEditWindow(VideoEditViewModel vm)
    {
        InitializeComponent();
        DataContext = _vm = vm;
        Closing += (_, _) => _vm.CancelCommand.Execute(null);
        _vm.Parts.CollectionChanged += (_, _) => DrawBands();
        _vm.PropertyChanged += (_, e) => { if (e.PropertyName is nameof(VideoEditViewModel.Duration) or nameof(VideoEditViewModel.PendingStart)) DrawBands(); };
        Bands.SizeChanged += (_, _) => DrawBands();
        PreviewKeyDown += OnKey;
        Loaded += (_, _) => DrawBands();
    }

    private void OnKey(object sender, KeyEventArgs e)
    {
        if (Keyboard.FocusedElement is TextBox) return;
        double step = Keyboard.Modifiers.HasFlag(ModifierKeys.Shift) ? 10 : 1;
        switch (e.Key)
        {
            case Key.I: _vm.MarkIn(); e.Handled = true; break;
            case Key.O: _vm.MarkOut(); e.Handled = true; break;
            case Key.Left: _vm.Position -= step; e.Handled = true; break;
            case Key.Right: _vm.Position += step; e.Handled = true; break;
        }
    }

    private static readonly Brush[] BandColors = { MakeBrush("#CC6EA8FE"), MakeBrush("#CCFFB454"), MakeBrush("#CC5FD38D"), MakeBrush("#CCC792EA"), MakeBrush("#CCFF7B7B"), MakeBrush("#CC4DD0C4") };
    private static Brush MakeBrush(string c) { var b = (SolidColorBrush)new BrushConverter().ConvertFromString(c)!; b.Freeze(); return b; }

    private void DrawBands()
    {
        Bands.Children.Clear();
        double w = Bands.ActualWidth, d = _vm.Duration;
        if (w < 10 || d <= 0) return;
        for (int i = 0; i < _vm.Parts.Count; i++)
        {
            var s = _vm.Parts[i].Segment;
            var r = new Rectangle { Width = Math.Max(3, s.Length / d * w), Height = 12, RadiusX = 3, RadiusY = 3, Fill = BandColors[i % BandColors.Length], ToolTip = _vm.Parts[i].Label };
            Canvas.SetLeft(r, s.Start / d * w); Canvas.SetTop(r, 1);
            Bands.Children.Add(r);
        }
        if (_vm.PendingStart is double ps)
        {
            var m = new Rectangle { Width = 3, Height = 14, Fill = (Brush)FindResource("AccentBrush") };
            Canvas.SetLeft(m, ps / d * w); Canvas.SetTop(m, 0);
            Bands.Children.Add(m);
        }
    }

    private void PartsList_DoubleClick(object sender, MouseButtonEventArgs e)
    {
        if (PartsList.SelectedItem is PartItem p) _vm.Position = p.Segment.Start;      // jump to the start of that part
    }

    private void Mode0(object sender, RoutedEventArgs e) { if (_vm != null) { _vm.ModeIndex = 0; FastBox.IsEnabled = true; } }
    private void Mode1(object sender, RoutedEventArgs e) { if (_vm != null) { _vm.ModeIndex = 1; FastBox.IsEnabled = false; } }
    private void Mode2(object sender, RoutedEventArgs e) { if (_vm != null) { _vm.ModeIndex = 2; FastBox.IsEnabled = false; } }
    private void Show_Click(object sender, RoutedEventArgs e) { if (_vm.OutputPath != null) FileOperations.ShowInExplorer(_vm.OutputPath); }
    private void Close_Click(object sender, RoutedEventArgs e) => Close();
}
