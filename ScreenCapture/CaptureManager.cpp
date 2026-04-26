// CaptureManager.cpp
// Implementation of the core capture engine.
#include "pch.h"
#include "CaptureManager.h"
#include "ClipboardHelper.h"

using namespace winrt;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using namespace winrt::Windows::Graphics::DirectX::Direct3D11;
namespace fs = std::filesystem;

namespace ScreenCapture
{
    // ================================================================
    //  Utility: create a WinRT IDirect3DDevice from a D3D11 device
    // ================================================================
    static IDirect3DDevice CreateWinRTD3DDevice(ID3D11Device* d3dDevice)
    {
        winrt::com_ptr<IDXGIDevice> dxgiDevice;
        winrt::check_hresult(d3dDevice->QueryInterface(IID_PPV_ARGS(dxgiDevice.put())));

        winrt::com_ptr<IInspectable> inspectable;
        winrt::check_hresult(
            CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.get(), inspectable.put()));

        return inspectable.as<IDirect3DDevice>();
    }

    // ================================================================
    //  CaptureFrame
    // ================================================================
    CaptureFrame::CaptureFrame(
        winrt::com_ptr<ID3D11Texture2D>      texture,
        winrt::com_ptr<ID3D11Device>         device,
        winrt::com_ptr<ID3D11DeviceContext>  context,
        RECT                                 contentRect)
        : m_texture(std::move(texture))
        , m_device(std::move(device))
        , m_context(std::move(context))
        , m_contentRect(contentRect)
    {}

    winrt::com_ptr<IWICBitmap> CaptureFrame::ReadBack(RECT cropRect)
    {
        if (!m_texture) return nullptr;

        // Clamp cropRect to content bounds
        cropRect.left   = std::max(cropRect.left,   m_contentRect.left);
        cropRect.top    = std::max(cropRect.top,    m_contentRect.top);
        cropRect.right  = std::min(cropRect.right,  m_contentRect.right);
        cropRect.bottom = std::min(cropRect.bottom, m_contentRect.bottom);

        UINT cropW = static_cast<UINT>(cropRect.right  - cropRect.left);
        UINT cropH = static_cast<UINT>(cropRect.bottom - cropRect.top);
        if (cropW == 0 || cropH == 0) return nullptr;

        // --- GPU-side crop: copy only the region into a staging texture ---
        D3D11_TEXTURE2D_DESC stagingDesc{};
        stagingDesc.Width            = cropW;
        stagingDesc.Height           = cropH;
        stagingDesc.MipLevels        = 1;
        stagingDesc.ArraySize        = 1;
        stagingDesc.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
        stagingDesc.SampleDesc.Count = 1;
        stagingDesc.Usage            = D3D11_USAGE_STAGING;
        stagingDesc.CPUAccessFlags   = D3D11_CPU_ACCESS_READ;

        winrt::com_ptr<ID3D11Texture2D> stagingTex;
        winrt::check_hresult(
            m_device->CreateTexture2D(&stagingDesc, nullptr, stagingTex.put()));

        D3D11_BOX srcBox{};
        srcBox.left   = static_cast<UINT>(cropRect.left - m_contentRect.left);
        srcBox.top    = static_cast<UINT>(cropRect.top  - m_contentRect.top);
        srcBox.right  = srcBox.left + cropW;
        srcBox.bottom = srcBox.top  + cropH;
        srcBox.front  = 0;
        srcBox.back   = 1;

        m_context->CopySubresourceRegion(
            stagingTex.get(), 0, 0, 0, 0,
            m_texture.get(), 0, &srcBox);

        // --- CPU read-back (single copy) ---
        D3D11_MAPPED_SUBRESOURCE mapped{};
        winrt::check_hresult(
            m_context->Map(stagingTex.get(), 0, D3D11_MAP_READ, 0, &mapped));

        // Create WIC factory
        winrt::com_ptr<IWICImagingFactory2> wicFactory;
        winrt::check_hresult(CoCreateInstance(
            CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wicFactory.put())));

        // Create a WICBitmap backed by the mapped memory
        winrt::com_ptr<IWICBitmap> wicBitmap;
        HRESULT hr = wicFactory->CreateBitmapFromMemory(
            cropW, cropH,
            GUID_WICPixelFormat32bppBGRA,
            mapped.RowPitch,
            mapped.RowPitch * cropH,
            static_cast<BYTE*>(mapped.pData),
            wicBitmap.put());

        m_context->Unmap(stagingTex.get(), 0);

        if (FAILED(hr)) return nullptr;
        return wicBitmap;
    }

    // ================================================================
    //  CaptureManager – construction / destruction
    // ================================================================
    CaptureManager::CaptureManager() = default;

    CaptureManager::~CaptureManager()
    {
        StopCapture();
    }

    // ================================================================
    //  Initialise
    // ================================================================
    bool CaptureManager::Initialise(const CaptureOptions& opts)
    {
        m_options = opts;
        return InitialiseD3D();
    }

    bool CaptureManager::InitialiseD3D()
    {
        // Request a hardware D3D11 device at feature level 11.0+
        D3D_FEATURE_LEVEL featureLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
        };
        D3D_FEATURE_LEVEL achievedLevel{};

        UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
        flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

        HRESULT hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            flags,
            featureLevels, ARRAYSIZE(featureLevels),
            D3D11_SDK_VERSION,
            m_d3dDevice.put(),
            &achievedLevel,
            m_d3dContext.put());

        if (FAILED(hr))
        {
            // Fallback to WARP (software)
            hr = D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                flags, featureLevels, ARRAYSIZE(featureLevels),
                D3D11_SDK_VERSION,
                m_d3dDevice.put(), &achievedLevel, m_d3dContext.put());
            if (FAILED(hr)) return false;
        }

        winrt::check_hresult(
            m_d3dDevice->QueryInterface(IID_PPV_ARGS(m_dxgiDevice.put())));
        winrt::check_hresult(
            m_dxgiDevice->GetAdapter(m_dxgiAdapter.put()));

        winrt::com_ptr<IDXGIFactory2> factory;
        winrt::check_hresult(
            m_dxgiAdapter->GetParent(IID_PPV_ARGS(m_dxgiFactory.put())));

        return true;
    }

    // ================================================================
    //  StartCapture / StopCapture
    // ================================================================
    bool CaptureManager::StartCapture(HMONITOR hMonitor)
    {
        StopCapture();

        if (m_options.useWGC &&
            winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported())
        {
            return StartWGCCapture(hMonitor);
        }
        return StartDXGICapture(hMonitor);
    }

    bool CaptureManager::StartWGCCapture(HMONITOR hMonitor)
    {
        // Pick the monitor to capture
        auto interopFactory =
            winrt::get_activation_factory<
                winrt::Windows::Graphics::Capture::GraphicsCaptureItem,
                IGraphicsCaptureItemInterop>();

        if (!interopFactory) return false;

        winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{ nullptr };

        if (hMonitor)
        {
            winrt::check_hresult(
                interopFactory->CreateForMonitor(
                    hMonitor, guid_of<GraphicsCaptureItem>(),
                    winrt::put_abi(item)));
        }
        else
        {
            // Use the primary monitor
            HMONITOR primary = MonitorFromPoint({ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
            winrt::check_hresult(
                interopFactory->CreateForMonitor(
                    primary, guid_of<GraphicsCaptureItem>(),
                    winrt::put_abi(item)));
        }

        m_captureItem = item;
        auto size = item.Size();

        // Create WinRT D3D device wrapper
        IDirect3DDevice rtDevice = CreateWinRTD3DDevice(m_d3dDevice.get());

        // Create frame pool (2 frames, BGRA, full-monitor size)
        m_framePool = Direct3D11CaptureFramePool::Create(
            rtDevice,
            DirectXPixelFormat::B8G8R8A8UIntNormalized,
            2,
            size);

        // Register frame-arrived handler
        m_frameArrivedToken = m_framePool.FrameArrived(
            { this, &CaptureManager::OnFrameArrived });

        // Create and configure session
        m_session = m_framePool.CreateCaptureSession(item);
        m_session.IsCursorCaptureEnabled(m_options.includeCursor);

        m_session.StartCapture();
        m_capturing.store(true);
        return true;
    }

    bool CaptureManager::StartDXGICapture(HMONITOR hMonitor)
    {
        // Enumerate outputs and find the matching one
        UINT adapterIdx = 0;
        winrt::com_ptr<IDXGIAdapter1> adapter;

        while (m_dxgiFactory->EnumAdapters1(adapterIdx++, adapter.put()) == S_OK)
        {
            UINT outputIdx = 0;
            winrt::com_ptr<IDXGIOutput> output;

            while (adapter->EnumOutputs(outputIdx++, output.put()) == S_OK)
            {
                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(output->GetDesc(&desc)))
                {
                    if (!hMonitor || desc.Monitor == hMonitor)
                    {
                        winrt::com_ptr<IDXGIOutput1> output1;
                        if (FAILED(output->QueryInterface(IID_PPV_ARGS(output1.put()))))
                            continue;

                        HRESULT hr = output1->DuplicateOutput(
                            m_d3dDevice.get(), m_dxgiDuplication.put());

                        if (SUCCEEDED(hr))
                        {
                            m_capturing.store(true);
                            return true;
                        }
                    }
                }
                output = nullptr;
            }
            adapter = nullptr;
        }
        return false;
    }

    void CaptureManager::StopCapture()
    {
        m_capturing.store(false);

        if (m_framePool)
        {
            m_framePool.FrameArrived(m_frameArrivedToken);
            m_framePool.Close();
            m_framePool = nullptr;
        }
        if (m_session)
        {
            m_session.Close();
            m_session = nullptr;
        }
        m_captureItem = nullptr;
        m_dxgiDuplication = nullptr;

        std::lock_guard lock(m_frameMutex);
        m_latestTexture = nullptr;
    }

    // ================================================================
    //  Frame arrival (WGC path) – stores latest texture in VRAM
    // ================================================================
    void CaptureManager::OnFrameArrived(
        Direct3D11CaptureFramePool const& sender,
        IInspectable const&)
    {
        auto frame = sender.TryGetNextFrame();
        if (!frame) return;

        // Retrieve the underlying D3D11 texture via interop
        auto frameSurface = frame.Surface();
        winrt::com_ptr<ID3D11Texture2D> tex;

        {
            auto access =
                frameSurface.as<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
            winrt::check_hresult(
                access->GetInterface(IID_PPV_ARGS(tex.put())));
        }

        // Store without copying (zero-copy: stays in VRAM)
        std::lock_guard lock(m_frameMutex);
        m_latestTexture = std::move(tex);
    }

    // ================================================================
    //  AcquireFrame
    // ================================================================
    CaptureFrame CaptureManager::AcquireFrame()
    {
        if (!m_capturing.load()) return {};

        if (m_dxgiDuplication)
        {
            // DXGI Desktop Duplication path
            DXGI_OUTDUPL_FRAME_INFO info{};
            winrt::com_ptr<IDXGIResource> resource;

            HRESULT hr = m_dxgiDuplication->AcquireNextFrame(
                100 /*ms*/, &info, resource.put());

            if (hr == DXGI_ERROR_WAIT_TIMEOUT) return {};
            if (FAILED(hr)) return {};

            winrt::com_ptr<ID3D11Texture2D> tex;
            winrt::check_hresult(resource->QueryInterface(IID_PPV_ARGS(tex.put())));

            // Clone into our own texture so we can release the frame
            D3D11_TEXTURE2D_DESC desc{};
            tex->GetDesc(&desc);
            desc.Usage          = D3D11_USAGE_DEFAULT;
            desc.CPUAccessFlags = 0;
            desc.BindFlags      = D3D11_BIND_SHADER_RESOURCE;
            desc.MiscFlags      = 0;

            winrt::com_ptr<ID3D11Texture2D> cloned;
            winrt::check_hresult(m_d3dDevice->CreateTexture2D(&desc, nullptr, cloned.put()));
            m_d3dContext->CopyResource(cloned.get(), tex.get());

            m_dxgiDuplication->ReleaseFrame();

            RECT content{ 0, 0,
                static_cast<LONG>(desc.Width),
                static_cast<LONG>(desc.Height) };

            return CaptureFrame(cloned, m_d3dDevice, m_d3dContext, content);
        }
        else
        {
            // WGC path – return latest stored texture
            std::lock_guard lock(m_frameMutex);
            if (!m_latestTexture) return {};

            D3D11_TEXTURE2D_DESC desc{};
            m_latestTexture->GetDesc(&desc);

            RECT content{ 0, 0,
                static_cast<LONG>(desc.Width),
                static_cast<LONG>(desc.Height) };

            return CaptureFrame(m_latestTexture, m_d3dDevice, m_d3dContext, content);
        }
    }

    // ================================================================
    //  TakeScreenshotAsync – high-level helper
    // ================================================================
    IAsyncAction CaptureManager::TakeScreenshotAsync(RECT region, SaveOptions opts)
    {
        // Always switch to a background thread first
        co_await winrt::resume_background();

        // Apply optional capture delay
        if (opts.delaySeconds > 0)
        {
            std::this_thread::sleep_for(
                std::chrono::seconds(opts.delaySeconds));
        }

        auto frame = AcquireFrame();
        if (!frame.IsValid()) co_return;

        co_await SaveFrameAsync(std::move(frame), region, std::move(opts));
    }

    // ================================================================
    //  SaveFrameAsync
    // ================================================================
    IAsyncAction CaptureManager::SaveFrameAsync(
        CaptureFrame frame, RECT region, SaveOptions opts)
    {
        co_await winrt::resume_background();

        auto wicBitmap = frame.ReadBack(region);
        if (!wicBitmap) co_return;

        if (opts.copyToClipboard)
        {
            CopyBitmapToClipboard(wicBitmap.get());
        }

        if (!opts.folder.empty() || opts.autoSave)
        {
            std::wstring folder = ResolveFolder(opts);
            std::error_code ec;
            fs::create_directories(folder, ec);

            std::wstring filePath = folder + L"\\" + BuildFileName(opts);
            SaveWICBitmapToFile(wicBitmap.get(), filePath, opts.format);
        }
    }

    // ================================================================
    //  SaveWICBitmapToFile
    // ================================================================
    HRESULT CaptureManager::SaveWICBitmapToFile(
        IWICBitmap* bitmap,
        const std::wstring& filePath,
        ImageFormat format)
    {
        winrt::com_ptr<IWICImagingFactory2> wicFactory;
        HRESULT hr = CoCreateInstance(
            CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wicFactory.put()));
        if (FAILED(hr)) return hr;

        winrt::com_ptr<IWICStream> stream;
        hr = wicFactory->CreateStream(stream.put());
        if (FAILED(hr)) return hr;

        hr = stream->InitializeFromFilename(filePath.c_str(), GENERIC_WRITE);
        if (FAILED(hr)) return hr;

        GUID encoderClsid{};
        switch (format)
        {
        case ImageFormat::PNG: encoderClsid = GUID_ContainerFormatPng;  break;
        case ImageFormat::JPG: encoderClsid = GUID_ContainerFormatJpeg; break;
        case ImageFormat::BMP: encoderClsid = GUID_ContainerFormatBmp;  break;
        default:               encoderClsid = GUID_ContainerFormatPng;  break;
        }

        winrt::com_ptr<IWICBitmapEncoder> encoder;
        hr = wicFactory->CreateEncoder(encoderClsid, nullptr, encoder.put());
        if (FAILED(hr)) return hr;

        hr = encoder->Initialize(stream.get(), WICBitmapEncoderNoCache);
        if (FAILED(hr)) return hr;

        winrt::com_ptr<IWICBitmapFrameEncode> frameEncode;
        winrt::com_ptr<IPropertyBag2> props;
        hr = encoder->CreateNewFrame(frameEncode.put(), props.put());
        if (FAILED(hr)) return hr;

        // For JPEG, set quality = 95
        if (format == ImageFormat::JPG)
        {
            PROPBAG2 option{};
            option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
            VARIANT varValue{};
            varValue.vt    = VT_R4;
            varValue.fltVal = 0.95f;
            props->Write(1, &option, &varValue);
        }

        hr = frameEncode->Initialize(props.get());
        if (FAILED(hr)) return hr;

        UINT width = 0, height = 0;
        bitmap->GetSize(&width, &height);
        hr = frameEncode->SetSize(width, height);
        if (FAILED(hr)) return hr;

        WICPixelFormatGUID pfmt = GUID_WICPixelFormat32bppBGRA;
        hr = frameEncode->SetPixelFormat(&pfmt);
        if (FAILED(hr)) return hr;

        hr = frameEncode->WriteSource(bitmap, nullptr);
        if (FAILED(hr)) return hr;

        hr = frameEncode->Commit();
        if (FAILED(hr)) return hr;

        hr = encoder->Commit();
        return hr;
    }

    // ================================================================
    //  CopyBitmapToClipboard
    //  Delegates to ClipboardHelper which writes CF_DIB + PNG format.
    // ================================================================
    HRESULT CaptureManager::CopyBitmapToClipboard(IWICBitmap* bitmap)
    {
        return ClipboardHelper::CopyToClipboard(bitmap, nullptr);
    }

    // ================================================================
    //  Helpers
    // ================================================================
    std::wstring CaptureManager::BuildFileName(const SaveOptions& opts)
    {
        auto now = std::chrono::system_clock::now();
        auto tt  = std::chrono::system_clock::to_time_t(now);
        std::tm local{};
        localtime_s(&local, &tt);

        wchar_t dateBuf[32]{};
        wcsftime(dateBuf, 32, L"%Y-%m-%d_%H%M", &local);

        std::wstring prefix = opts.prefix.empty() ? L"Capture" : opts.prefix;

        std::wstring ext;
        switch (opts.format)
        {
        case ImageFormat::PNG: ext = L".png"; break;
        case ImageFormat::JPG: ext = L".jpg"; break;
        case ImageFormat::BMP: ext = L".bmp"; break;
        }

        return prefix + L"_" + dateBuf + ext;
    }

    std::wstring CaptureManager::ResolveFolder(const SaveOptions& opts)
    {
        if (!opts.folder.empty()) return opts.folder;

        wchar_t* docPath = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docPath)))
        {
            std::wstring result = std::wstring(docPath) + L"\\Captures";
            CoTaskMemFree(docPath);
            return result;
        }
        return L"C:\\Captures";
    }

    float CaptureManager::GetDpiScale(HWND hwnd) const noexcept
    {
        UINT dpi = (hwnd != nullptr)
            ? GetDpiForWindow(hwnd)
            : GetDpiForSystem();

        return static_cast<float>(dpi) / 96.0f;
    }

} // namespace ScreenCapture
