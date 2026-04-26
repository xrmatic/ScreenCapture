// SettingsManager.h
// Persists user preferences using Windows.Storage.ApplicationData.LocalSettings
// (or a simple JSON file for non-packaged mode).
#pragma once
#include "pch.h"
#include "CaptureManager.h"   // for ImageFormat

namespace ScreenCapture
{
    struct AppSettings
    {
        std::wstring  saveFolder;        // empty = Documents\Captures
        std::wstring  filePrefix         = L"Capture";
        ImageFormat   imageFormat        = ImageFormat::PNG;
        bool          includeCursor      = true;
        bool          multiMonitor       = false;
        DWORD         delaySeconds       = 0;
        bool          autoSave           = false;
        bool          copyToClipboard    = true;
        bool          showThumbnailBadge = true;
    };

    class SettingsManager
    {
    public:
        SettingsManager();

        // Load persisted settings (call once at startup).
        void Load();

        // Persist the current settings.
        void Save() const;

        AppSettings& Settings() noexcept          { return m_settings; }
        const AppSettings& Settings() const noexcept { return m_settings; }

        // Helpers for the save folder using FutureAccessList (Store sandbox).
        void SetSaveFolderWithPicker(
            winrt::Windows::Storage::StorageFolder const& folder);

        winrt::Windows::Foundation::IAsyncOperation<
            winrt::Windows::Storage::StorageFolder>
            GetSaveFolderAsync() const;

    private:
        static constexpr const wchar_t* kFolderTokenKey = L"SaveFolderToken";

        AppSettings m_settings{};

        winrt::Windows::Storage::ApplicationDataContainer LocalSettings() const;

        // Helpers
        static std::wstring ReadString(
            winrt::Windows::Storage::ApplicationDataContainer const& c,
            const wchar_t* key,
            const std::wstring& defaultVal = {});

        static void WriteString(
            winrt::Windows::Storage::ApplicationDataContainer const& c,
            const wchar_t* key,
            const std::wstring& value);

        static bool ReadBool(
            winrt::Windows::Storage::ApplicationDataContainer const& c,
            const wchar_t* key,
            bool defaultVal = false);

        static void WriteBool(
            winrt::Windows::Storage::ApplicationDataContainer const& c,
            const wchar_t* key,
            bool value);

        static DWORD ReadDword(
            winrt::Windows::Storage::ApplicationDataContainer const& c,
            const wchar_t* key,
            DWORD defaultVal = 0);

        static void WriteDword(
            winrt::Windows::Storage::ApplicationDataContainer const& c,
            const wchar_t* key,
            DWORD value);
    };

} // namespace ScreenCapture
