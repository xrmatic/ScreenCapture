// ClipboardHelper.h
// High-performance clipboard integration.
// Encodes a WIC bitmap to a PNG memory stream and places it on the
// Windows clipboard as both a CF_DIB (for legacy apps) and a
// DataPackage PNG stream (for modern WinRT apps like Office 365).
#pragma once
#include "pch.h"

namespace ScreenCapture
{
    class ClipboardHelper
    {
    public:
        // Copy WIC bitmap to clipboard.  Returns S_OK on success.
        static HRESULT CopyToClipboard(IWICBitmap* bitmap, HWND ownerHwnd = nullptr);

    private:
        // Build a CF_DIB HGLOBAL from a WIC bitmap
        static HGLOBAL BuildDIBFromWICBitmap(IWICBitmap* bitmap);
    };

} // namespace ScreenCapture
