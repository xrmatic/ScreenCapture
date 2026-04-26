// MainWindow.xaml.h
#pragma once
#include "MainWindow.xaml.g.h"
#include "pch.h"
#include "CaptureManager.h"
#include "OverlayWindow.h"
#include "FileWatcher.h"
#include "SettingsManager.h"
#include "ClipboardHelper.h"

namespace winrt::ScreenCapture::implementation
{
    // ---------------------------------------------------------------
    // CaptureItemViewModel – wraps a single capture file for the
    // history GridView.
    // ---------------------------------------------------------------
    struct CaptureItemViewModel :
        winrt::implements<CaptureItemViewModel,
            winrt::Windows::Foundation::IInspectable>
    {
        winrt::hstring FileName;
        winrt::hstring FilePath;
        winrt::hstring DateString;
        winrt::Microsoft::UI::Xaml::Media::Imaging::BitmapImage Thumbnail{ nullptr };
    };

    // ---------------------------------------------------------------
    // MainWindowViewModel – lightweight observable ViewModel
    // ---------------------------------------------------------------
    struct MainWindowViewModel :
        winrt::implements<MainWindowViewModel,
            winrt::Windows::Foundation::IInspectable,
            winrt::Windows::Foundation::INotifyPropertyChanged>
    {
        // INotifyPropertyChanged
        winrt::event_token PropertyChanged(
            winrt::Windows::Foundation::PropertyChangedEventHandler const& handler)
        {
            return m_propertyChanged.add(handler);
        }
        void PropertyChanged(winrt::event_token const& token) noexcept
        {
            m_propertyChanged.remove(token);
        }

        // Properties
        bool IncludeCursor()              const noexcept { return m_includeCursor; }
        void IncludeCursor(bool v)        { m_includeCursor = v; Notify(L"IncludeCursor"); }

        bool MultiMonitor()               const noexcept { return m_multiMonitor; }
        void MultiMonitor(bool v)         { m_multiMonitor = v; Notify(L"MultiMonitor"); }

        int  DelayIndex()                 const noexcept { return m_delayIndex; }
        void DelayIndex(int v)            { m_delayIndex = v; Notify(L"DelayIndex"); }

        int  FormatIndex()                const noexcept { return m_formatIndex; }
        void FormatIndex(int v)           { m_formatIndex = v; Notify(L"FormatIndex"); }

        bool AutoSave()                   const noexcept { return m_autoSave; }
        void AutoSave(bool v)             { m_autoSave = v; Notify(L"AutoSave"); }

        bool CopyToClipboard()            const noexcept { return m_copyToClipboard; }
        void CopyToClipboard(bool v)      { m_copyToClipboard = v; Notify(L"CopyToClipboard"); }

        bool IsEmpty()                    const noexcept { return m_captureItems.Size() == 0; }

        winrt::hstring StatusMessage()    const noexcept { return m_statusMessage; }
        void StatusMessage(winrt::hstring v)
        {
            m_statusMessage = std::move(v);
            Notify(L"StatusMessage");
        }

        winrt::Windows::Foundation::Collections::IObservableVector<
            winrt::Windows::Foundation::IInspectable>
        CaptureItems() const noexcept { return m_captureItems; }

        // Synchronise from AppSettings
        void LoadFrom(const ::ScreenCapture::AppSettings& s)
        {
            m_includeCursor  = s.includeCursor;
            m_multiMonitor   = s.multiMonitor;
            m_autoSave       = s.autoSave;
            m_copyToClipboard= s.copyToClipboard;

            m_delayIndex =
                (s.delaySeconds == 3)  ? 1 :
                (s.delaySeconds == 5)  ? 2 :
                (s.delaySeconds == 10) ? 3 : 0;

            m_formatIndex =
                (s.imageFormat == ::ScreenCapture::ImageFormat::JPG) ? 1 :
                (s.imageFormat == ::ScreenCapture::ImageFormat::BMP) ? 2 : 0;
        }

        // Write back to AppSettings
        void SaveTo(::ScreenCapture::AppSettings& s) const
        {
            s.includeCursor   = m_includeCursor;
            s.multiMonitor    = m_multiMonitor;
            s.autoSave        = m_autoSave;
            s.copyToClipboard = m_copyToClipboard;

            static const DWORD delayMap[] = { 0, 3, 5, 10 };
            s.delaySeconds = (m_delayIndex >= 0 && m_delayIndex < 4)
                ? delayMap[m_delayIndex] : 0;

            s.imageFormat =
                (m_formatIndex == 1) ? ::ScreenCapture::ImageFormat::JPG :
                (m_formatIndex == 2) ? ::ScreenCapture::ImageFormat::BMP :
                                       ::ScreenCapture::ImageFormat::PNG;
        }

    private:
        void Notify(const wchar_t* name)
        {
            m_propertyChanged(*this,
                winrt::Windows::Foundation::PropertyChangedEventArgs{ name });
        }

        winrt::event<winrt::Windows::Foundation::PropertyChangedEventHandler>
            m_propertyChanged;

        bool           m_includeCursor   = true;
        bool           m_multiMonitor    = false;
        int            m_delayIndex      = 0;
        int            m_formatIndex     = 0;
        bool           m_autoSave        = false;
        bool           m_copyToClipboard = true;
        winrt::hstring m_statusMessage;

        winrt::Windows::Foundation::Collections::IObservableVector<
            winrt::Windows::Foundation::IInspectable>
            m_captureItems =
                winrt::single_threaded_observable_vector<
                    winrt::Windows::Foundation::IInspectable>();
    };

    // ---------------------------------------------------------------
    // MainWindow
    // ---------------------------------------------------------------
    class MainWindow : public MainWindowT<MainWindow>
    {
    public:
        MainWindow();

        winrt::com_ptr<MainWindowViewModel> ViewModel() const noexcept
        {
            return m_viewModel;
        }

        // XAML event handlers
        void CaptureButton_Click(
            winrt::Windows::Foundation::IInspectable const&,
            winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

        void FolderButton_Click(
            winrt::Windows::Foundation::IInspectable const&,
            winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

        void SettingsButton_Click(
            winrt::Windows::Foundation::IInspectable const&,
            winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

        void HistoryGridView_ItemClick(
            winrt::Windows::Foundation::IInspectable const&,
            winrt::Microsoft::UI::Xaml::Controls::ItemClickEventArgs const&);

        void CaptureOpen_Click(
            winrt::Windows::Foundation::IInspectable const&,
            winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

        void CaptureCopy_Click(
            winrt::Windows::Foundation::IInspectable const&,
            winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

        void CaptureDelete_Click(
            winrt::Windows::Foundation::IInspectable const&,
            winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

    private:
        // ── Initialisation ──────────────────────────────────────────
        void InitialiseCapture();
        void InitialiseOverlay();
        void StartFileWatcher(const std::wstring& folder);
        void LoadExistingCaptures(const std::wstring& folder);

        // ── Capture flow ────────────────────────────────────────────
        winrt::Windows::Foundation::IAsyncAction BeginCapture();
        void OnRegionSelected(RECT region);
        winrt::Windows::Foundation::IAsyncAction
            ProcessCaptureAsync(RECT region);
        winrt::Windows::Foundation::IAsyncAction
            LoadCaptureItem(std::wstring filePath);

        // ── UI helpers ──────────────────────────────────────────────
        void SetStatus(const std::wstring& msg);
        void HideWindow();
        void RestoreWindow();
        winrt::Microsoft::UI::Xaml::Media::Imaging::BitmapImage
            CreateThumbnail(const std::wstring& filePath);

        // ── Global hotkey (Ctrl+Shift+S) ────────────────────────────
        void RegisterHotKey();
        void UnregisterHotKey();
        static LRESULT CALLBACK HotkeyMsgProc(
            HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

        // ── Members ─────────────────────────────────────────────────
        winrt::com_ptr<MainWindowViewModel>  m_viewModel;
        ::ScreenCapture::CaptureManager      m_captureManager;
        ::ScreenCapture::OverlayWindow       m_overlay;
        ::ScreenCapture::FileWatcher         m_fileWatcher;
        ::ScreenCapture::SettingsManager     m_settings;

        winrt::Microsoft::UI::Windowing::AppWindow m_appWindow{ nullptr };
        HWND  m_hwnd       = nullptr;
        HWND  m_hotkeyHwnd = nullptr;   // hidden message-only window for hotkey
        bool  m_capturing  = false;
        std::wstring m_saveFolder;

        static constexpr int kHotKeyId = 0x5343; // 'SC'
    };
}

namespace winrt::ScreenCapture::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow> {};
}
