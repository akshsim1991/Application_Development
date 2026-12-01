# Benchmark and feature gaps (2026-12-01)

Compared with: ImageGlass, XnView MP, IrfanView, nomacs, qView, the Windows 11 Photos app (2026 redesign), VLC, MPC-HC, PotPlayer and mpv.
Evidence is from public pages (vendor sites and review roundups; treat rankings with care). What Feather View already has is not repeated here.

## Must add (high impact)
1. More image formats: HEIC/HEIF, AVIF, JPEG XL, camera RAW (CR2, NEF, ARW, DNG...), SVG, PSD. Today everything depends on Windows codecs (WIC).
2. Duplicate finder: exact duplicates and similar pictures.
3. Ratings, colour labels and keywords (XMP sidecar compatible), with filter and sort by rating.
4. Metadata editing: fix dates, captions, strip GPS in place or in a copy.
5. Basic editing with Save: crop, straighten, brightness/contrast, annotate; lossless JPEG rotate that really saves.
6. Colour management (ICC) and HDR picture display.
7. Video seek-bar thumbnails (preview frame on hover) and chapter marks on the seek bar.
8. Video trim/cut without re-encode, extract audio, make GIF.
9. Search and filters: recursive name search with date, size, type, dimension and rating filters; timeline/calendar view.
10. Performance proof and tuning: published start-up time, memory and 100k-file folder results; preload next/previous picture.

## Should add
11. Batch rename with patterns and batch metadata/rotate operations.
12. Slideshow transitions, per-slide time, music, screensaver mode.
13. Albums / collections (virtual folders).
14. Video: speed 0.1x-12x, audio output device choice, HDR tone mapping and optional upscaling shaders (mpv supports them), picture-in-picture mini player.
15. Compare 2-4 pictures with synchronised zoom (nomacs-style) and overlay/difference mode.
16. Customisable shortcuts and mouse buttons; touch and pen gestures.
17. Languages (English only now), high-contrast theme, full screen-reader labels.
18. Settings export/import, portable mode, winget/Microsoft Store packaging, code-signed installer.

## Nice to have
19. Contact sheet / PDF export, print layouts. 20. Open from URL or cloud folders. 21. Plugin or script hooks.

## Sources
- https://xnview.com/en/xnviewmp/ and https://www.xnview.com/en/faq/ (XnView MP: 500+ formats, batch convert, duplicate finder, XMP ratings/keywords)
- https://www.mintlify.com/d2phap/ImageGlass/guide/features (ImageGlass: HEIC/AVIF/RAW/JXL, ICC colour management, slideshow)
- https://blogs.windows.com/windowsexperience/2026/10/15/meet-the-new-photos-app-on-windows-11/ (Photos: new Gallery, native Editor, HEIC editing, SVG)
- https://www.linuxlinks.com/nomacs/ (nomacs: synchronised viewing, image compare)
- https://mundobytes.com/en/comparison-vlc-vs-potplayer-vs-gom-player/ and https://www.anymp4.com/player/potplayer-review.html (PotPlayer / VLC / MPC-HC)
- https://www.techspot.com/downloads/7060-mpv-player.html and libplacebo/Anime4K docs (mpv: HDR tone mapping, shaders)
