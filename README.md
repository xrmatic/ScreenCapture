# ScreenCapture

A high-performance, Screenpresso-like desktop screen capture utility for **Windows 11**, built with **C++20** and **WinUI 3 (Windows App SDK)**.

---

## Features

| Feature | Implementation |
|---|---|
| **Region Selector** | Transparent layered Win32 overlay, click-and-drag selection |
| **Marching Ants** | Direct2D animated dash-offset stroke (≈ 60 fps timer) |
| **Magnifying-Glass Loupe** | Direct2D bitmap crop + 4× zoom at cursor for pixel-perfect selection |
| **DPI-Aware Coordinates** | `GetDpiForWindow` used throughout; scales correctly at 100 %–200 % |
| **Include / Exclude Cursor** | `IsCursorCaptureEnabled` on the WGC session |
| **Multi-Monitor Spanning** | Virtual-screen overlay + `SM_XVIRTUALSCREEN` / `SM_CXVIRTUALSCREEN` |
| **Capture Delay** | 0 s / 3 s / 5 s / 10 s – background thread sleep before frame grab |
| **PNG / JPG / BMP Output** | WIC `IWICBitmapEncoder` with 95 % JPEG quality |
| **Zero-Copy GPU Path** | Frames stay in VRAM (WGC frame pool); CPU read-back only at save time |
| **DXGI Desktop Duplication Fallback** | Used automatically when WGC is unavailable |
| **Copy to Clipboard** | CF_DIB + registered PNG format via Win32 `OpenClipboard` / `SetClipboardData` |
| **File Watcher** | `ReadDirectoryChangesW` on a background thread; gallery updates in real-time |
| **Configurable Save Folder** | `FolderPicker` + `StorageApplicationPermissions.FutureAccessList` for Store sandbox |
| **Auto-Save** | Skips Save-As dialog; file named `Prefix_YYYY-MM-DD_HHMM.ext` |
| **Persistent Settings** | `Windows.Storage.ApplicationData.LocalSettings` |
| **Global Hotkey** | `Ctrl+Shift+S` via `RegisterHotKey` on a hidden message-only window |
| **Suspend / Resume** | `App.Suspending` / `App.Resuming` handlers for Store power-efficiency |
| **MSIX Packaging** | `Package.appxmanifest` with `broadFileSystemAccess` restricted capability |
| **WinUI 3 UI** | Acrylic backdrop, Segoe Fluent Icons, custom title bar, GridView history gallery |

---

## Architecture

```
ScreenCapture/
├── ScreenCapture.sln                   Visual Studio 2022 solution
└── ScreenCapture/
    ├── pch.h / pch.cpp                 Precompiled header (all WinRT / Win32 includes)
    ├── App.xaml[.h/.cpp]               WinUI 3 application entry point
    ├── MainWindow.xaml[.h/.cpp]        Main window: toolbar, history gallery, orchestration
    ├── CaptureManager.h/.cpp           Capture engine (WGC + DXGI fallback, WIC encoding)
    ├── OverlayWindow.h/.cpp            Win32 layered overlay with Direct2D marching-ants
    ├── FileWatcher.h/.cpp              ReadDirectoryChangesW background thread
    ├── ClipboardHelper.h/.cpp          CF_DIB + PNG clipboard integration
    ├── SettingsManager.h/.cpp          ApplicationData.LocalSettings persistence
    ├── Package.appxmanifest            MSIX manifest (broadFileSystemAccess, file assoc.)
    ├── packages.config                 NuGet: Microsoft.Windows.CppWinRT + WindowsAppSDK
    └── Assets/                         App icons (replace placeholders before publishing)
```

### Component Interactions

```
MainWindow (WinUI 3)
    │
    ├─► CaptureManager      — owns D3D11 device, WGC session, WIC encoder
    │       │
    │       └─► OverlayWindow  — Win32 HWND, Direct2D render target
    │
    ├─► FileWatcher         — background thread → DispatcherQueue → UI
    ├─► ClipboardHelper     — CF_DIB + PNG clipboard formats
    └─► SettingsManager     — ApplicationData ↔ AppSettings ↔ ViewModel
```

---

## Prerequisites

| Requirement | Version |
|---|---|
| Visual Studio 2022 | 17.x with "Desktop development with C++" and "Windows application development" workloads |
| Windows App SDK | 1.5 (installed via NuGet; see `packages.config`) |
| Windows SDK | 10.0.22621.0 (Windows 11 22H2) |
| NuGet CLI | For `nuget restore` (or use VS Package Manager) |

---

## Build Instructions

```powershell
# 1. Clone the repository
git clone https://github.com/xrmatic/ScreenCapture.git
cd ScreenCapture

# 2. Restore NuGet packages
nuget restore ScreenCapture.sln

# 3. Open in Visual Studio 2022
start ScreenCapture.sln
# Then: Build → Build Solution  (Ctrl+Shift+B)

# 4. Run / deploy
# Press F5 for Debug, or use Ctrl+F5 for a non-debug run.
# The MSIX package is produced in x64\Release\AppPackages\.
```

---

## Capture Flow

1. Press **Ctrl+Shift+S** (global hotkey) or click the **Capture** button.
2. The main window minimises.  A **full-screen transparent overlay** appears.
3. A **WGC capture session** begins immediately (frame in VRAM).
4. Click and drag to draw a selection rectangle.  
   - The region outside the selection is dimmed.  
   - The border animates with "marching ants" (Direct2D dash-offset timer).  
   - A **magnifying-glass loupe** follows the cursor for sub-pixel accuracy.
5. Release the mouse button.  The overlay hides instantly.
6. The selected region is **GPU-cropped** (no full frame CPU copy).  Only the cropped pixels are read back from VRAM.
7. The image is saved to `Documents\Captures\Prefix_YYYY-MM-DD_HHMM.png`  
   (or the user-chosen folder / format).
8. If **Copy to Clipboard** is enabled the image is also placed on the clipboard as CF_DIB + PNG.
9. The history gallery updates in real-time via the FileWatcher.

---

## High-DPI / Multi-Monitor

All screen coordinates are translated through `GetDpiForWindow` before
being used in Direct2D render calls.  The overlay spans the entire virtual
screen (`SM_XVIRTUALSCREEN` / `SM_CXVIRTUALSCREEN`) so captures work
identically on single-monitor, dual-monitor, and 4K + 1080p mixed-DPI
configurations.

---

## Microsoft Store Compliance

- Packaged as **MSIX** with `Package.appxmanifest`.
- Uses `broadFileSystemAccess` for unrestricted folder access (declared in the manifest and requires Store review approval).
- Uses `FutureAccessList` to persist access to user-chosen folders across restarts without requesting broad access again.
- Implements `App.Suspending` / `App.Resuming` to release and re-acquire GPU resources for power efficiency.
- Icons and store assets are in `Assets/` (replace placeholders before submitting).

---

## License

MIT — see [LICENSE](LICENSE) (add your license file before publishing).
