// ClipboardHelper.cpp
#include "pch.h"
#include "ClipboardHelper.h"

namespace ScreenCapture
{

// ================================================================
//  BuildDIBFromWICBitmap
//  Creates a BITMAPV4HEADER + pixel data HGLOBAL for CF_DIB.
// ================================================================
HGLOBAL ClipboardHelper::BuildDIBFromWICBitmap(IWICBitmap* bitmap)
{
    UINT width = 0, height = 0;
    bitmap->GetSize(&width, &height);

    // Stride: 4 bytes per pixel, BGRA
    const UINT stride   = width * 4;
    const UINT imgBytes = stride * height;

    const SIZE_T totalBytes = sizeof(BITMAPV4HEADER) + imgBytes;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, totalBytes);
    if (!hMem) return nullptr;

    auto* pBuf = static_cast<BYTE*>(GlobalLock(hMem));
    if (!pBuf) { GlobalFree(hMem); return nullptr; }

    // Fill BITMAPV4HEADER
    auto* bmi = reinterpret_cast<BITMAPV4HEADER*>(pBuf);
    ZeroMemory(bmi, sizeof(BITMAPV4HEADER));
    bmi->bV4Size          = sizeof(BITMAPV4HEADER);
    bmi->bV4Width         = static_cast<LONG>(width);
    bmi->bV4Height        = -static_cast<LONG>(height); // top-down
    bmi->bV4Planes        = 1;
    bmi->bV4BitCount      = 32;
    bmi->bV4V4Compression = BI_BITFIELDS;
    bmi->bV4SizeImage     = imgBytes;
    bmi->bV4XPelsPerMeter = 2835;
    bmi->bV4YPelsPerMeter = 2835;
    bmi->bV4RedMask       = 0x00FF0000;
    bmi->bV4GreenMask     = 0x0000FF00;
    bmi->bV4BlueMask      = 0x000000FF;
    bmi->bV4AlphaMask     = 0xFF000000;
    bmi->bV4CSType        = LCS_WINDOWS_COLOR_SPACE;

    // Copy pixel data
    BYTE* pixelDst = pBuf + sizeof(BITMAPV4HEADER);

    WICRect rcLock{ 0, 0,
        static_cast<INT>(width),
        static_cast<INT>(height) };

    winrt::com_ptr<IWICBitmapLock> lock;
    HRESULT hr = bitmap->Lock(&rcLock, WICBitmapLockRead, lock.put());
    if (FAILED(hr))
    {
        GlobalUnlock(hMem);
        GlobalFree(hMem);
        return nullptr;
    }

    UINT cbStride = 0, cbSize = 0;
    BYTE* srcData = nullptr;
    lock->GetStride(&cbStride);
    lock->GetDataPointer(&cbSize, &srcData);

    // WIC lock provides BGRA — that is exactly what we need for CF_DIB
    for (UINT row = 0; row < height; ++row)
    {
        std::memcpy(
            pixelDst + row * stride,
            srcData  + row * cbStride,
            stride);
    }

    GlobalUnlock(hMem);
    return hMem;
}

// ================================================================
//  CopyToClipboard
// ================================================================
HRESULT ClipboardHelper::CopyToClipboard(IWICBitmap* bitmap, HWND ownerHwnd)
{
    if (!bitmap) return E_INVALIDARG;

    if (!OpenClipboard(ownerHwnd)) return HRESULT_FROM_WIN32(GetLastError());

    EmptyClipboard();

    HRESULT hr = S_OK;

    // ---- CF_DIB (Device-Independent Bitmap) ----
    HGLOBAL hDIB = BuildDIBFromWICBitmap(bitmap);
    if (hDIB)
    {
        if (!SetClipboardData(CF_DIB, hDIB))
        {
            hr = HRESULT_FROM_WIN32(GetLastError());
            GlobalFree(hDIB);
        }
        // Ownership transferred to clipboard on success
    }
    else
    {
        hr = E_OUTOFMEMORY;
    }

    // ---- PNG format (registered format) ----
    // Encode to PNG and add as a named clipboard format so modern apps
    // (Slack, Teams, GitHub) can paste the original lossless image.
    if (SUCCEEDED(hr))
    {
        static UINT sCfPng = RegisterClipboardFormatW(L"PNG");

        winrt::com_ptr<IWICImagingFactory2> wicFactory;
        if (SUCCEEDED(CoCreateInstance(
            CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(wicFactory.put()))))
        {
            winrt::com_ptr<IStream> memStream;
            if (SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, memStream.put())))
            {
                winrt::com_ptr<IWICStream> wicStream;
                wicFactory->CreateStream(wicStream.put());
                wicStream->InitializeFromIStream(memStream.get());

                winrt::com_ptr<IWICBitmapEncoder> encoder;
                wicFactory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put());
                encoder->Initialize(wicStream.get(), WICBitmapEncoderNoCache);

                winrt::com_ptr<IWICBitmapFrameEncode> frame;
                winrt::com_ptr<IPropertyBag2> props;
                encoder->CreateNewFrame(frame.put(), props.put());
                frame->Initialize(nullptr);

                UINT w = 0, h = 0;
                bitmap->GetSize(&w, &h);
                frame->SetSize(w, h);
                WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                frame->SetPixelFormat(&fmt);
                frame->WriteSource(bitmap, nullptr);
                frame->Commit();
                encoder->Commit();

                // Get the raw HGLOBAL backing the stream
                HGLOBAL hPng = nullptr;
                if (SUCCEEDED(GetHGlobalFromStream(memStream.get(), &hPng)) && hPng)
                {
                    SIZE_T pngBytes = GlobalSize(hPng);
                    HGLOBAL hCopy = GlobalAlloc(GMEM_MOVEABLE, pngBytes);
                    if (hCopy)
                    {
                        void* dst = GlobalLock(hCopy);
                        void* src = GlobalLock(hPng);
                        if (dst && src)
                            std::memcpy(dst, src, pngBytes);
                        if (src) GlobalUnlock(hPng);
                        if (dst) GlobalUnlock(hCopy);

                        if (!SetClipboardData(sCfPng, hCopy))
                            GlobalFree(hCopy);
                    }
                }
            }
        }
    }

    CloseClipboard();
    return hr;
}

} // namespace ScreenCapture
