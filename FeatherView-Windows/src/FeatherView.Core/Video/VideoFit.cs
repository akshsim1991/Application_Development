using System.Text.Json.Serialization;

namespace FeatherView.Core.Video;

/// <summary>How the picture fills the window when its shape differs from the window's: whole picture with black bars, cropped to fill, or stretched.</summary>
[JsonConverter(typeof(JsonStringEnumConverter<VideoFit>))]
public enum VideoFit { Fit, Fill, Stretch }
