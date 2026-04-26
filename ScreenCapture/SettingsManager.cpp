// SettingsManager.cpp
#include "pch.h"
#include "SettingsManager.h"

using namespace winrt::Windows::Storage;
using namespace winrt::Windows::Storage::AccessCache;
using namespace winrt::Windows::Foundation;

namespace ScreenCapture
{

SettingsManager::SettingsManager() = default;

// ================================================================
//  LocalSettings helper
// ================================================================
ApplicationDataContainer SettingsManager::LocalSettings() const
{
    return ApplicationData::Current().LocalSettings();
}

// ================================================================
//  Load
// ================================================================
void SettingsManager::Load()
{
    try
    {
        auto ls = LocalSettings();
        m_settings.filePrefix    = ReadString(ls, L"FilePrefix", L"Capture");
        m_settings.includeCursor = ReadBool(  ls, L"IncludeCursor", true);
        m_settings.multiMonitor  = ReadBool(  ls, L"MultiMonitor",  false);
        m_settings.delaySeconds  = ReadDword( ls, L"DelaySeconds",  0);
        m_settings.autoSave      = ReadBool(  ls, L"AutoSave",      false);
        m_settings.copyToClipboard = ReadBool(ls, L"CopyToClipboard", true);
        m_settings.showThumbnailBadge = ReadBool(ls, L"ShowThumbnailBadge", true);

        DWORD fmt = ReadDword(ls, L"ImageFormat", 0);
        m_settings.imageFormat =
            (fmt == 1) ? ImageFormat::JPG :
            (fmt == 2) ? ImageFormat::BMP :
                         ImageFormat::PNG;
    }
    catch (...) {}
}

// ================================================================
//  Save
// ================================================================
void SettingsManager::Save() const
{
    try
    {
        auto ls = LocalSettings();
        WriteString(ls, L"FilePrefix",         m_settings.filePrefix);
        WriteBool(  ls, L"IncludeCursor",      m_settings.includeCursor);
        WriteBool(  ls, L"MultiMonitor",       m_settings.multiMonitor);
        WriteDword( ls, L"DelaySeconds",       m_settings.delaySeconds);
        WriteBool(  ls, L"AutoSave",           m_settings.autoSave);
        WriteBool(  ls, L"CopyToClipboard",    m_settings.copyToClipboard);
        WriteBool(  ls, L"ShowThumbnailBadge", m_settings.showThumbnailBadge);
        WriteDword( ls, L"ImageFormat",
            m_settings.imageFormat == ImageFormat::JPG ? 1u :
            m_settings.imageFormat == ImageFormat::BMP ? 2u : 0u);
    }
    catch (...) {}
}

// ================================================================
//  SetSaveFolderWithPicker  (Store sandbox – FutureAccessList)
// ================================================================
void SettingsManager::SetSaveFolderWithPicker(
    winrt::Windows::Storage::StorageFolder const& folder)
{
    auto& fal = StorageApplicationPermissions::FutureAccessList();
    auto token = fal.Add(folder);

    // Persist the token
    try
    {
        WriteString(LocalSettings(), kFolderTokenKey,
            std::wstring(token.c_str()));
    }
    catch (...) {}

    m_settings.saveFolder = std::wstring(folder.Path().c_str());
}

// ================================================================
//  GetSaveFolderAsync
// ================================================================
IAsyncOperation<StorageFolder>
    SettingsManager::GetSaveFolderAsync() const
{
    try
    {
        auto token = ReadString(LocalSettings(), kFolderTokenKey);
        if (!token.empty())
        {
            auto& fal = StorageApplicationPermissions::FutureAccessList();
            auto folder = co_await fal.GetFolderAsync(
                winrt::hstring(token));
            co_return folder;
        }
    }
    catch (...) {}

    // Default: Documents\Captures
    auto docs = co_await StorageLibrary::GetLibraryAsync(
        KnownLibraryId::Documents);
    auto saveFolder = co_await docs.SaveFolder().CreateFolderAsync(
        L"Captures",
        CreationCollisionOption::OpenIfExists);
    co_return saveFolder;
}

// ================================================================
//  Read / Write helpers
// ================================================================
std::wstring SettingsManager::ReadString(
    ApplicationDataContainer const& c,
    const wchar_t* key,
    const std::wstring& defaultVal)
{
    auto vals = c.Values();
    if (vals.HasKey(key))
    {
        auto v = vals.Lookup(key);
        if (auto s = v.try_as<winrt::hstring>())
            return std::wstring(s->c_str());
    }
    return defaultVal;
}

void SettingsManager::WriteString(
    ApplicationDataContainer const& c,
    const wchar_t* key,
    const std::wstring& value)
{
    c.Values().Insert(key, winrt::box_value(winrt::hstring(value)));
}

bool SettingsManager::ReadBool(
    ApplicationDataContainer const& c,
    const wchar_t* key,
    bool defaultVal)
{
    auto vals = c.Values();
    if (vals.HasKey(key))
    {
        auto v = vals.Lookup(key);
        if (auto b = v.try_as<bool>()) return *b;
    }
    return defaultVal;
}

void SettingsManager::WriteBool(
    ApplicationDataContainer const& c,
    const wchar_t* key,
    bool value)
{
    c.Values().Insert(key, winrt::box_value(value));
}

DWORD SettingsManager::ReadDword(
    ApplicationDataContainer const& c,
    const wchar_t* key,
    DWORD defaultVal)
{
    auto vals = c.Values();
    if (vals.HasKey(key))
    {
        auto v = vals.Lookup(key);
        if (auto n = v.try_as<uint32_t>()) return *n;
    }
    return defaultVal;
}

void SettingsManager::WriteDword(
    ApplicationDataContainer const& c,
    const wchar_t* key,
    DWORD value)
{
    c.Values().Insert(key, winrt::box_value(static_cast<uint32_t>(value)));
}

} // namespace ScreenCapture
