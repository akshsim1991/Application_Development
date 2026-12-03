using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Shapes;
using FeatherView.Core.Imaging;
using FeatherView.Core.Media;
using FeatherView.Services;

namespace FeatherView.Views;

/// <summary>Crop editor: drag a frame over the picture, pick a shape, turn the picture, save the result as a new file.</summary>
public partial class CropWindow : Window
{
    private readonly MediaFile _file = null!;
    private readonly bool _pick;           // "choose the area" mode used by the video editor: no saving, the frame is returned
    public CropBox? Result { get; private set; }
    private BitmapSource _original = null!, _shown = null!;
    private CropBox _box = CropMath.Full;
    private int _quarter;
    private double? _aspect;            // width / height of the shape in pixels (null = free)
    private bool _swap;
    private string _handle = "";        // what the mouse grabbed: "", "M" (move) or edges "L", "TR" ...
    private Point _last;
    private Rect _img;                  // where the picture is drawn inside the host
    public string? SavedPath { get; private set; }

    private static readonly (string Label, double? W, double? H)[] Shapes =
    {
        ("Free", null, null), ("Original shape", -1, -1), ("Square 1:1", 1, 1), ("4:3", 4, 3), ("3:2", 3, 2), ("16:9", 16, 9), ("5:4", 5, 4), ("2:1 wide", 2, 1),
    };

    public CropWindow(MediaFile file)
    {
        InitializeComponent();
        _file = file; FileText.Text = file.Name;
        try { _original = ImageLoader.Load(file.Path).Image; }
        catch (Exception) { _original = new WriteableBitmap(2, 2, 96, 96, PixelFormats.Bgr32, null); StatusText.Text = "This picture could not be opened."; }
        var ext = System.IO.Path.GetExtension(file.Name).ToLowerInvariant();
        if (ext is ".png" or ".gif" or ".bmp") FmtPng.IsChecked = true;
        for (int i = 0; i < Shapes.Length; i++)
        {
            int idx = i;
            var r = new RadioButton { Content = Shapes[i].Label, GroupName = "shape", IsChecked = i == 0 };
            r.Checked += (_, _) => SetShape(idx);
            ShapePanel.Children.Add(r);
        }
        ShowPicture();
        PreviewKeyDown += (_, e) => { if (e.Key == Key.Enter) { Save_Click(this, e); e.Handled = true; } };
    }

    /// <summary>Choose-an-area mode for videos: shows one frame, the person draws the crop, <see cref="Result"/> holds it.</summary>
    public CropWindow(BitmapSource frame, string title)
    {
        InitializeComponent();
        _pick = true; _original = frame; Title = "Choose the crop area"; FileText.Text = title;
        RotLabel.Visibility = RotPanel.Visibility = FmtJpeg.Visibility = FmtPng.Visibility = Visibility.Collapsed;
        SaveButton.Content = "Use this area";
        for (int i = 0; i < Shapes.Length; i++)
        {
            int idx = i;
            var r = new RadioButton { Content = Shapes[i].Label, GroupName = "shape", IsChecked = i == 0 };
            r.Checked += (_, _) => SetShape(idx);
            ShapePanel.Children.Add(r);
        }
        ShowPicture();
        PreviewKeyDown += (_, e) => { if (e.Key == Key.Enter) { Save_Click(this, e); e.Handled = true; } };
    }

    private void ShowPicture()
    {
        _shown = _quarter == 0 ? _original : ImageLoader.Transform(_original, _quarter, false);
        Pic.Source = _shown;
        Redraw();
    }

    private void SetShape(int index)
    {
        var (_, w, h) = Shapes[index];
        if (w == null) _aspect = null;
        else if (w < 0) _aspect = (double)_shown.PixelWidth / _shown.PixelHeight;
        else { _aspect = (double)w!.Value / h!.Value; if (_shown.PixelHeight > _shown.PixelWidth && w != h) _aspect = 1 / _aspect; if (_swap && w != h) _aspect = 1 / _aspect; }
        if (_aspect is double a) _box = CropMath.WithAspect(_box, a, _shown.PixelWidth, _shown.PixelHeight);
        Redraw();
    }

    private void Swap_Click(object sender, RoutedEventArgs e)
    {
        _swap = !_swap;
        if (_aspect is double a && Math.Abs(a - 1) > 1e-6) { _aspect = 1 / a; _box = CropMath.WithAspect(_box, _aspect.Value, _shown.PixelWidth, _shown.PixelHeight); Redraw(); }
    }

    private void RotL_Click(object sender, RoutedEventArgs e) => Turn(-1);
    private void RotR_Click(object sender, RoutedEventArgs e) => Turn(1);
    private void Turn(int d) { _quarter = ((_quarter + d) % 4 + 4) % 4; _box = CropMath.Full; if (_aspect is double a) _aspect = 1 / a; ShowPicture(); if (_aspect is double b) { _box = CropMath.WithAspect(_box, b, _shown.PixelWidth, _shown.PixelHeight); Redraw(); } }
    private void Reset_Click(object sender, RoutedEventArgs e) { _box = CropMath.Full; if (_aspect is double a) _box = CropMath.WithAspect(_box, a, _shown.PixelWidth, _shown.PixelHeight); Redraw(); }
    private void Host_SizeChanged(object sender, SizeChangedEventArgs e) => Redraw();
    private void Close_Click(object sender, RoutedEventArgs e) => Close();

    // ---- drawing ----
    private void Redraw()
    {
        if (_shown == null || Host.ActualWidth < 10 || Host.ActualHeight < 10) return;
        double iw = _shown.PixelWidth, ih = _shown.PixelHeight, s = Math.Min(Host.ActualWidth / iw, Host.ActualHeight / ih);
        double dw = iw * s, dh = ih * s;
        _img = new Rect((Host.ActualWidth - dw) / 2, (Host.ActualHeight - dh) / 2, dw, dh);
        double l = _img.X + _box.X * dw, t = _img.Y + _box.Y * dh, w = _box.W * dw, h = _box.H * dh;
        Place(DimTop, _img.X, _img.Y, dw, t - _img.Y); Place(DimBottom, _img.X, t + h, dw, _img.Bottom - (t + h));
        Place(DimLeft, _img.X, t, l - _img.X, h); Place(DimRight, l + w, t, _img.Right - (l + w), h);
        Place(Frame, l, t, w, h);
        Line(V1, l + w / 3, t, l + w / 3, t + h); Line(V2, l + 2 * w / 3, t, l + 2 * w / 3, t + h); Line(H1, l, t + h / 3, l + w, t + h / 3); Line(H2, l, t + 2 * h / 3, l + w, t + 2 * h / 3);
        Dot(HTL, l, t); Dot(HT, l + w / 2, t); Dot(HTR, l + w, t); Dot(HL, l, t + h / 2); Dot(HR, l + w, t + h / 2); Dot(HBL, l, t + h); Dot(HB, l + w / 2, t + h); Dot(HBR, l + w, t + h);
        var px = CropMath.ToPixels(_box, _shown.PixelWidth, _shown.PixelHeight);
        SizeText.Text = $"Crop: {px.W} × {px.H} pixels";
    }

    private static void Place(FrameworkElement e, double x, double y, double w, double h) { Canvas.SetLeft(e, x); Canvas.SetTop(e, y); e.Width = Math.Max(0, w); e.Height = Math.Max(0, h); }
    private static void Line(System.Windows.Shapes.Line ln, double x1, double y1, double x2, double y2) { ln.X1 = x1; ln.Y1 = y1; ln.X2 = x2; ln.Y2 = y2; }
    private static void Dot(FrameworkElement e, double cx, double cy) { Canvas.SetLeft(e, cx - 6); Canvas.SetTop(e, cy - 6); }

    // ---- mouse ----
    private string HitTest(Point p)
    {
        double dw = _img.Width, dh = _img.Height;
        double l = _img.X + _box.X * dw, t = _img.Y + _box.Y * dh, r = l + _box.W * dw, b = t + _box.H * dh;
        const double g = 10;
        bool nearL = Math.Abs(p.X - l) <= g, nearR = Math.Abs(p.X - r) <= g, nearT = Math.Abs(p.Y - t) <= g, nearB = Math.Abs(p.Y - b) <= g;
        bool inX = p.X >= l - g && p.X <= r + g, inY = p.Y >= t - g && p.Y <= b + g;
        string hz = inY && nearL ? "L" : inY && nearR ? "R" : "";
        string vt = inX && nearT ? "T" : inX && nearB ? "B" : "";
        if (hz.Length + vt.Length > 0) return vt + hz;                  // an edge ("L") or a corner ("TL")
        return p.X > l && p.X < r && p.Y > t && p.Y < b ? "M" : "";
    }

    private void Overlay_Down(object sender, MouseButtonEventArgs e)
    {
        _last = e.GetPosition(Overlay); _handle = HitTest(_last);
        if (_handle.Length > 0) Overlay.CaptureMouse();
    }

    private void Overlay_Move(object sender, MouseEventArgs e)
    {
        var p = e.GetPosition(Overlay);
        if (_handle.Length == 0 || e.LeftButton != MouseButtonState.Pressed)
        {
            var h = HitTest(p);
            Overlay.Cursor = h switch { "M" => Cursors.SizeAll, "L" or "R" => Cursors.SizeWE, "T" or "B" => Cursors.SizeNS, "TL" or "BR" => Cursors.SizeNWSE, "TR" or "BL" => Cursors.SizeNESW, _ => Cursors.Arrow };
            return;
        }
        double dx = (p.X - _last.X) / _img.Width, dy = (p.Y - _last.Y) / _img.Height;
        _last = p;
        _box = _handle == "M" ? CropMath.Move(_box, dx, dy) : CropMath.Resize(_box, _handle, dx, dy, _aspect, _shown.PixelWidth, _shown.PixelHeight);
        Redraw();
    }

    private void Overlay_Up(object sender, MouseButtonEventArgs e) { _handle = ""; Overlay.ReleaseMouseCapture(); }

    // ---- save ----
    private void Save_Click(object sender, RoutedEventArgs e)
    {
        if (_pick) { Result = _box; Close(); return; }
        try
        {
            SavedPath = ImageExport.ExportCrop(_file.Path, _box, _quarter, FmtPng.IsChecked == true ? ExportFormat.Png : ExportFormat.Jpeg, 95, System.IO.Path.GetDirectoryName(_file.Path)!);
            StatusText.Text = "Saved as " + System.IO.Path.GetFileName(SavedPath);
            Close();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or NotSupportedException or InvalidOperationException or System.Runtime.InteropServices.COMException)
        { StatusText.Text = "The cropped copy could not be saved."; }
    }
}
