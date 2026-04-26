// MainWindow.xaml.cpp
// WinUI 3 main window: orchestrates capture, overlay, file watcher,
// clipboard, and the history gallery.
#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.xaml.g.cpp")
#  include "MainWindow.xaml.g.cpp"
#endif

using namespace winrt;
using namespace winrt::Microsoft::UI::Xaml;
using namespace winrt::Microsoft::UI::Xaml::Controls;
using namespace winrt::Microsoft::UI::Xaml::Media::Imaging;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Storage;
using namespace winrt::Windows::Storage::Pickers;
using namespace winrt::Microsoft::UI::Windowing;

namespace winrt::ScreenCapture::implementation
{

// ================================================================
//  Constructor
// ================================================================
MainWindow::MainWindow()
{
    InitializeComponent();

    // Store HWND
    auto nativeWindow = this->try_as<IWindowNative>();
    if (nativeWindow) nativeWindow->get_WindowHandle(&m_hwnd);

    // AppWindow for title-bar customisation
    auto windowId = winrt::Microsoft::UI::GetWindowIdFromWindow(m_hwnd);
    m_appWindow = AppWindow::GetFromWindowId(windowId);
    m_appWindow.Title(L"ScreenCapture");
    m_appWindow.Resize({ 900, 650 });

    // Custom title bar
    if (AppWindowTitleBar::IsCustomizationSupported())
    {
        auto titleBar = m_appWindow.TitleBar();
        titleBar.ExtendsContentIntoTitleBar(true);
        titleBar.PreferredHeightOption(
            winrt::Microsoft::UI::Windowing::TitleBarHeightOption::Tall);
        titleBar.ButtonBackgroundColor(winrt::Windows::UI::Colors::Transparent());
        titleBar.ButtonInactiveBackgroundColor(winrt::Windows::UI::Colors::Transparent());
    }

    // ViewModel
    m_viewModel = winrt::make_self<MainWindowViewModel>();

    // Settings
    m_settings.Load();
    m_viewModel->LoadFrom(m_settings.Settings());

    // Capture engine
    InitialiseCapture();

    // Overlay
    InitialiseOverlay();

    // Start file watcher on the save folder
    [this]() -> IAsyncAction
    {
        auto folder = co_await m_settings.GetSaveFolderAsync();
        m_saveFolder = std::wstring(folder.Path().c_str());

        co_await winrt::resume_foreground(DispatcherQueue());
        LoadExistingCaptures(m_saveFolder);
        StartFileWatcher(m_saveFolder);
    }();

    // Register global hotkey Ctrl+Shift+S
    RegisterHotKey();
}

// ================================================================
//  InitialiseCapture
// ================================================================
void MainWindow::InitialiseCapture()
{
    ::ScreenCapture::CaptureOptions opts{};
    m_viewModel->SaveTo(m_settings.Settings());
    opts.includeCursor = m_settings.Settings().includeCursor;
    opts.multiMonitor  = m_settings.Settings().multiMonitor;

    if (!m_captureManager.Initialise(opts))
    {
        SetStatus(L"Warning: capture engine initialisation failed.");
    }
}

// ================================================================
//  InitialiseOverlay
// ================================================================
void MainWindow::InitialiseOverlay()
{
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    m_overlay.Create(hInst);

    m_overlay.SetSelectionCallback([this](RECT region)
    {
        OnRegionSelected(region);
    });

    m_overlay.SetCancelCallback([this]()
    {
        RestoreWindow();
        SetStatus(L"Capture cancelled.");
    });
}

// ================================================================
//  StartFileWatcher
// ================================================================
void MainWindow::StartFileWatcher(const std::wstring& folder)
{
    m_fileWatcher.Watch(
        folder,
        [this](::ScreenCapture::FolderChangeEvent evt)
        {
            // Already on UI thread (dispatcher marshals for us)
            if (evt.type == ::ScreenCapture::FolderChangeType::Added)
            {
                auto fullPath = m_saveFolder + L"\\" + evt.fileName;
                LoadCaptureItem(fullPath);
            }
            else if (evt.type == ::ScreenCapture::FolderChangeType::Removed)
            {
                // Remove from ViewModel
                auto& items = m_viewModel->CaptureItems();
                for (uint32_t i = 0; i < items.Size(); ++i)
                {
                    auto item = items.GetAt(i).as<CaptureItemViewModel>();
                    if (item->FileName == winrt::hstring(evt.fileName))
                    {
                        items.RemoveAt(i);
                        break;
                    }
                }
            }
        },
        DispatcherQueue());
}

// ================================================================
//  LoadExistingCaptures – populate gallery from disk on startup
// ================================================================
void MainWindow::LoadExistingCaptures(const std::wstring& folder)
{
    namespace fs = std::filesystem;

    std::error_code ec;
    for (auto& entry : fs::directory_iterator(folder, ec))
    {
        if (!entry.is_regular_file()) continue;

        auto ext = entry.path().extension().wstring();
        // Lower-case comparison
        std::transform(ext.begin(), ext.end(), ext.begin(), ::towlower);

        if (ext != L".png" && ext != L".jpg" && ext != L".bmp") continue;

        LoadCaptureItem(entry.path().wstring());
    }
}

// ================================================================
//  BeginCapture
// ================================================================
IAsyncAction MainWindow::BeginCapture()
{
    if (m_capturing) co_return;
    m_capturing = true;

    // Sync settings from ViewModel
    m_viewModel->SaveTo(m_settings.Settings());
    m_settings.Save();

    // Re-init capture manager with updated options
    InitialiseCapture();

    // Start a WGC session so the overlay captures the live screen
    m_captureManager.StartCapture();

    // Hide main window so it doesn't appear in the capture.
    // Yield the UI thread rather than blocking it with Sleep().
    HideWindow();
    co_await winrt::resume_after(std::chrono::milliseconds(150));

    SetStatus(L"Select a region…");
    m_overlay.Show();
}

// ================================================================
//  OnRegionSelected
// ================================================================
void MainWindow::OnRegionSelected(RECT region)
{
    ProcessCaptureAsync(region);
}

IAsyncAction MainWindow::ProcessCaptureAsync(RECT region)
{
    ::ScreenCapture::SaveOptions opts{};
    auto& s = m_settings.Settings();
    opts.folder          = m_saveFolder;
    opts.prefix          = s.filePrefix;
    opts.format          = s.imageFormat;
    opts.autoSave        = s.autoSave;
    opts.copyToClipboard = s.copyToClipboard;
    opts.delaySeconds    = s.delaySeconds;

    co_await winrt::resume_foreground(DispatcherQueue());
    SetStatus(L"Capturing…");

    co_await m_captureManager.TakeScreenshotAsync(region, opts);

    m_captureManager.StopCapture();

    co_await winrt::resume_foreground(DispatcherQueue());
    m_capturing = false;
    RestoreWindow();
    SetStatus(L"Capture saved to " + m_saveFolder + L".");
}

// ================================================================
//  LoadCaptureItem – creates a ViewModel entry with thumbnail
// ================================================================
IAsyncAction MainWindow::LoadCaptureItem(std::wstring filePath)
{
    co_await winrt::resume_background();

    namespace fs = std::filesystem;
    fs::path p(filePath);
    if (!fs::exists(p)) co_return;

    auto item = winrt::make_self<CaptureItemViewModel>();
    item->FilePath  = winrt::hstring(filePath);
    item->FileName  = winrt::hstring(p.filename().wstring());

    // Date from file write time
    auto ftime = fs::last_write_time(p);
    auto sctp  = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        ftime - fs::file_time_type::clock::now() +
        std::chrono::system_clock::now());
    auto tt = std::chrono::system_clock::to_time_t(sctp);
    std::tm local{};
    localtime_s(&local, &tt);
    wchar_t buf[32]{};
    wcsftime(buf, 32, L"%Y-%m-%d %H:%M", &local);
    item->DateString = winrt::hstring(buf);

    // Build BitmapImage thumbnail on UI thread
    co_await winrt::resume_foreground(DispatcherQueue());

    auto bmp = BitmapImage();
    bmp.UriSource(winrt::Windows::Foundation::Uri(
        winrt::hstring(L"file:///") + winrt::hstring(filePath)));
    bmp.DecodePixelWidth(180);
    item->Thumbnail = bmp;

    // Insert at the front so newest is first
    m_viewModel->CaptureItems().InsertAt(0,
        item.as<winrt::Windows::Foundation::IInspectable>());
}

// ================================================================
//  Window show / hide helpers
// ================================================================
void MainWindow::HideWindow()
{
    ShowWindow(m_hwnd, SW_MINIMIZE);
}

void MainWindow::RestoreWindow()
{
    ShowWindow(m_hwnd, SW_RESTORE);
    SetForegroundWindow(m_hwnd);
}

void MainWindow::SetStatus(const std::wstring& msg)
{
    m_viewModel->StatusMessage(winrt::hstring(msg));
}

// ================================================================
//  Global hotkey: Ctrl+Shift+S
// ================================================================
void MainWindow::RegisterHotKey()
{
    // Create a hidden message-only window for the hotkey WM_HOTKEY
    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = HotkeyMsgProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SC_HotkeyMsgWnd";
    RegisterClassExW(&wc);

    m_hotkeyHwnd = CreateWindowExW(
        0, L"SC_HotkeyMsgWnd", nullptr, 0,
        0, 0, 0, 0,
        HWND_MESSAGE, nullptr,
        GetModuleHandleW(nullptr),
        static_cast<LPVOID>(this));

    if (m_hotkeyHwnd)
    {
        ::RegisterHotKey(m_hotkeyHwnd, kHotKeyId,
            MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'S');
    }
}

void MainWindow::UnregisterHotKey()
{
    if (m_hotkeyHwnd)
    {
        ::UnregisterHotKey(m_hotkeyHwnd, kHotKeyId);
        DestroyWindow(m_hotkeyHwnd);
        m_hotkeyHwnd = nullptr;
    }
}

LRESULT CALLBACK MainWindow::HotkeyMsgProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_HOTKEY)
    {
        auto* self = reinterpret_cast<MainWindow*>(
            GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self && wParam == kHotKeyId)
        {
            self->BeginCapture();
        }
    }
    else if (msg == WM_NCCREATE)
    {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ================================================================
//  XAML Event Handlers
// ================================================================
void MainWindow::CaptureButton_Click(
    IInspectable const&, RoutedEventArgs const&)
{
    BeginCapture(); // fire-and-forget coroutine
}

void MainWindow::FolderButton_Click(
    IInspectable const&, RoutedEventArgs const&)
{
    [this]() -> IAsyncAction
    {
        FolderPicker picker;
        picker.as<IInitializeWithWindow>()->Initialize(m_hwnd);
        picker.FileTypeFilter().Append(L"*");
        picker.SuggestedStartLocation(PickerLocationId::PicturesLibrary);

        auto folder = co_await picker.PickSingleFolderAsync();
        if (!folder) co_return;

        m_settings.SetSaveFolderWithPicker(folder);
        m_saveFolder = std::wstring(folder.Path().c_str());
        m_settings.Save();

        // Restart file watcher on new folder
        m_fileWatcher.Stop();
        m_viewModel->CaptureItems().Clear();
        LoadExistingCaptures(m_saveFolder);
        StartFileWatcher(m_saveFolder);

        co_await winrt::resume_foreground(DispatcherQueue());
        SetStatus(L"Save folder: " + m_saveFolder);
    }();
}

void MainWindow::SettingsButton_Click(
    IInspectable const&, RoutedEventArgs const&)
{
    // Open a simple ContentDialog for settings
    [this]() -> IAsyncAction
    {
        ContentDialog dlg;
        dlg.XamlRoot(Content().XamlRoot());
        dlg.Title(winrt::box_value(L"Settings"));
        dlg.PrimaryButtonText(L"Save");
        dlg.CloseButtonText(L"Cancel");

        // Simple text block – a full settings page is beyond this scope
        TextBlock tb;
        tb.Text(
            L"Settings are persisted automatically.\n\n"
            L"• Toggle cursor inclusion, multi-monitor, and\n"
            L"  delay with the toolbar controls.\n"
            L"• Choose your save format and folder.\n"
            L"• Captures are auto-named:\n"
            L"  Prefix_YYYY-MM-DD_HHMM.ext\n\n"
            L"Hotkey: Ctrl+Shift+S");
        tb.TextWrapping(TextWrapping::Wrap);
        dlg.Content(winrt::box_value(tb));

        auto result = co_await dlg.ShowAsync();
        if (result == ContentDialogResult::Primary)
        {
            m_viewModel->SaveTo(m_settings.Settings());
            m_settings.Save();
        }
    }();
}

void MainWindow::HistoryGridView_ItemClick(
    IInspectable const&,
    ItemClickEventArgs const& e)
{
    if (auto item = e.ClickedItem().try_as<CaptureItemViewModel>())
    {
        // Open the file with its default handler
        winrt::Windows::System::Launcher::LaunchUriAsync(
            winrt::Windows::Foundation::Uri(
                winrt::hstring(L"file:///") + item->FilePath));
    }
}

void MainWindow::CaptureOpen_Click(
    IInspectable const& sender, RoutedEventArgs const&)
{
    if (auto mfi = sender.try_as<MenuFlyoutItem>())
    {
        auto path = winrt::unbox_value<winrt::hstring>(mfi.Tag());
        winrt::Windows::System::Launcher::LaunchUriAsync(
            winrt::Windows::Foundation::Uri(
                winrt::hstring(L"file:///") + path));
    }
}

void MainWindow::CaptureCopy_Click(
    IInspectable const& sender, RoutedEventArgs const&)
{
    if (auto mfi = sender.try_as<MenuFlyoutItem>())
    {
        auto path = std::wstring(
            winrt::unbox_value<winrt::hstring>(mfi.Tag()).c_str());

        [this, path]() -> IAsyncAction
        {
            co_await winrt::resume_background();

            // Load the file as a WIC bitmap and copy to clipboard
            winrt::com_ptr<IWICImagingFactory2> wicFactory;
            if (FAILED(CoCreateInstance(
                CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(wicFactory.put()))))
                co_return;

            winrt::com_ptr<IWICBitmapDecoder> decoder;
            if (FAILED(wicFactory->CreateDecoderFromFilename(
                path.c_str(), nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnLoad, decoder.put())))
                co_return;

            winrt::com_ptr<IWICBitmapFrameDecode> frame;
            if (FAILED(decoder->GetFrame(0, frame.put()))) co_return;

            winrt::com_ptr<IWICFormatConverter> converter;
            wicFactory->CreateFormatConverter(converter.put());
            converter->Initialize(
                frame.get(), GUID_WICPixelFormat32bppBGRA,
                WICBitmapDitherTypeNone, nullptr, 0.0,
                WICBitmapPaletteTypeCustom);

            winrt::com_ptr<IWICBitmap> bmp;
            UINT w = 0, h = 0;
            frame->GetSize(&w, &h);
            wicFactory->CreateBitmapFromSource(
                converter.get(), WICBitmapNoCache, bmp.put());

            ::ScreenCapture::ClipboardHelper::CopyToClipboard(bmp.get(), m_hwnd);

            co_await winrt::resume_foreground(DispatcherQueue());
            SetStatus(L"Copied to clipboard.");
        }();
    }
}

void MainWindow::CaptureDelete_Click(
    IInspectable const& sender, RoutedEventArgs const&)
{
    if (auto mfi = sender.try_as<MenuFlyoutItem>())
    {
        auto path = std::wstring(
            winrt::unbox_value<winrt::hstring>(mfi.Tag()).c_str());

        [this, path]() -> IAsyncAction
        {
            co_await winrt::resume_background();

            std::error_code ec;
            std::filesystem::remove(path, ec);

            co_await winrt::resume_foreground(DispatcherQueue());
            SetStatus(ec ? L"Failed to delete file." : L"File deleted.");
        }();
    }
}

} // namespace winrt::ScreenCapture::implementation
