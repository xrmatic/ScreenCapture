// CaptureManager.h
// Core capture engine using Windows.Graphics.Capture (WGC) with DXGI
// Desktop Duplication as fallback.  All textures remain in VRAM until
// the user confirms a region, implementing a zero-copy approach.
#pragma once
#include "pch.h"

namespace ScreenCapture
{
    // ---------------------------------------------------------------
    // Capture options handed to the engine before starting a session.
    // ---------------------------------------------------------------
    struct CaptureOptions
    {
        bool  includeCursor    = true;
        bool  multiMonitor     = false;   // span all monitors
        DWORD delaySeconds     = 0;       // 0 = no delay
        bool  useWGC           = true;    // false forces DXGI path
    };

    // ---------------------------------------------------------------
    // SaveOptions – specifies how to persist a captured region.
    // ---------------------------------------------------------------
    enum class ImageFormat { PNG, JPG, BMP };

    struct SaveOptions
    {
        ImageFormat format   = ImageFormat::PNG;
        std::wstring folder;              // resolved at runtime
        std::wstring prefix;             // e.g. L"Capture" or L"FamilyTracker"
        bool         autoSave = false;   // skip Save-As dialog
        bool         copyToClipboard = false;
    };

    // ---------------------------------------------------------------
    // CaptureFrame – thin wrapper around a captured D3D11 texture.
    // The texture stays in VRAM.  Call ReadBack() once to materialise
    // system-memory pixels (one-shot, deferred copy).
    // ---------------------------------------------------------------
    class CaptureFrame
    {
    public:
        CaptureFrame() = default;
        explicit CaptureFrame(
            winrt::com_ptr<ID3D11Texture2D>  texture,
            winrt::com_ptr<ID3D11Device>     device,
            winrt::com_ptr<ID3D11DeviceContext> context,
            RECT contentRect);

        // GPU-crop and CPU read-back (called once, lazily).
        // Returns an IWICBitmap with the pixels of rect.
        winrt::com_ptr<IWICBitmap> ReadBack(RECT cropRect);

        bool IsValid() const noexcept { return m_texture != nullptr; }

        RECT ContentRect() const noexcept { return m_contentRect; }

    private:
        winrt::com_ptr<ID3D11Texture2D>       m_texture;
        winrt::com_ptr<ID3D11Device>          m_device;
        winrt::com_ptr<ID3D11DeviceContext>   m_context;
        RECT                                  m_contentRect{};
    };

    // ---------------------------------------------------------------
    // CaptureManager
    // Owns the D3D11/DXGI device, the WGC session, and the DXGI
    // Desktop Duplication fallback.  Thread-safe public interface.
    // ---------------------------------------------------------------
    class CaptureManager
    {
    public:
        CaptureManager();
        ~CaptureManager();

        // Initialise D3D11 and choose capture path.
        bool Initialise(const CaptureOptions& opts);

        // Begin a WGC capture session for the given monitor (or all
        // monitors when opts.multiMonitor is true).
        // Returns false if WGC is unavailable.
        bool StartCapture(HMONITOR hMonitor = nullptr);

        // Stop / release the capture session.
        void StopCapture();

        // Acquire the most-recent frame from the session.
        // Returns an invalid CaptureFrame if no frame is ready.
        CaptureFrame AcquireFrame();

        // High-level "take screenshot" helper used by MainWindow.
        // Applies delay, then grabs one frame and stores/copies it.
        winrt::Windows::Foundation::IAsyncAction
            TakeScreenshotAsync(RECT region, SaveOptions opts);

        // Current DPI scale for the primary monitor (or given HWND).
        float GetDpiScale(HWND hwnd = nullptr) const noexcept;

        bool IsCapturing() const noexcept { return m_capturing.load(); }

        // Provide access to the D3D11 device for Direct2D interop.
        winrt::com_ptr<ID3D11Device>        GetD3DDevice()  const { return m_d3dDevice; }
        winrt::com_ptr<ID3D11DeviceContext> GetD3DContext() const { return m_d3dContext; }
        winrt::com_ptr<IDXGIDevice>         GetDXGIDevice() const { return m_dxgiDevice; }

    private:
        // D3D11 / DXGI shared resources
        winrt::com_ptr<ID3D11Device>            m_d3dDevice;
        winrt::com_ptr<ID3D11DeviceContext>     m_d3dContext;
        winrt::com_ptr<IDXGIDevice>             m_dxgiDevice;
        winrt::com_ptr<IDXGIAdapter>            m_dxgiAdapter;
        winrt::com_ptr<IDXGIFactory2>           m_dxgiFactory;

        // Windows.Graphics.Capture session
        winrt::Windows::Graphics::Capture::GraphicsCaptureSession  m_session{ nullptr };
        winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool
                                                                    m_framePool{ nullptr };
        winrt::Windows::Graphics::Capture::GraphicsCaptureItem     m_captureItem{ nullptr };
        winrt::event_token m_frameArrivedToken{};

        // DXGI Desktop Duplication fallback
        winrt::com_ptr<IDXGIOutputDuplication>  m_dxgiDuplication;

        // Most-recent captured texture (protected by mutex)
        mutable std::mutex                      m_frameMutex;
        winrt::com_ptr<ID3D11Texture2D>         m_latestTexture;

        CaptureOptions  m_options{};
        std::atomic<bool> m_capturing{ false };

        // Internal helpers
        bool InitialiseD3D();
        bool StartWGCCapture(HMONITOR hMonitor);
        bool StartDXGICapture(HMONITOR hMonitor);
        void OnFrameArrived(
            winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool const& sender,
            winrt::Windows::Foundation::IInspectable const& args);

        winrt::Windows::Foundation::IAsyncAction
            SaveFrameAsync(CaptureFrame frame, RECT region, SaveOptions opts);

        static HRESULT SaveWICBitmapToFile(
            IWICBitmap* bitmap,
            const std::wstring& filePath,
            ImageFormat format);

        static HRESULT CopyBitmapToClipboard(IWICBitmap* bitmap);

        static std::wstring BuildFileName(const SaveOptions& opts);
        static std::wstring ResolveFolder(const SaveOptions& opts);
    };

} // namespace ScreenCapture
