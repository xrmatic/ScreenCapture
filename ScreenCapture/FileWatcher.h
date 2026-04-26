// FileWatcher.h
// Background thread that monitors a folder using ReadDirectoryChangesW.
// Fires callbacks on the calling thread's dispatcher when files are
// added, removed, or renamed so the history gallery stays in sync.
#pragma once
#include "pch.h"

namespace ScreenCapture
{
    enum class FolderChangeType { Added, Removed, Renamed };

    struct FolderChangeEvent
    {
        FolderChangeType type;
        std::wstring     fileName;   // leaf name only
        std::wstring     oldName;    // non-empty for Renamed
    };

    using FolderChangeCallback = std::function<void(FolderChangeEvent)>;

    // ---------------------------------------------------------------
    // FileWatcher – start watching a folder, stop by destroying.
    // ---------------------------------------------------------------
    class FileWatcher
    {
    public:
        FileWatcher();
        ~FileWatcher();

        // Start watching folderPath.  Callback is invoked on the
        // dispatcher queue provided (typically the UI thread queue).
        bool Watch(
            const std::wstring& folderPath,
            FolderChangeCallback callback,
            winrt::Microsoft::UI::Dispatching::DispatcherQueue dispatcherQueue);

        void Stop();

        const std::wstring& FolderPath() const noexcept { return m_folderPath; }

    private:
        void WorkerThread();

        std::wstring                                          m_folderPath;
        FolderChangeCallback                                  m_callback;
        winrt::Microsoft::UI::Dispatching::DispatcherQueue   m_dispatcher{ nullptr };
        std::thread                                           m_thread;
        std::atomic<bool>                                     m_stop{ false };
        HANDLE                                                m_folderHandle = INVALID_HANDLE_VALUE;
        HANDLE                                                m_stopEvent    = nullptr;
    };

} // namespace ScreenCapture
