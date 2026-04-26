// FileWatcher.cpp
#include "pch.h"
#include "FileWatcher.h"

namespace ScreenCapture
{

FileWatcher::FileWatcher() = default;

FileWatcher::~FileWatcher()
{
    Stop();
}

bool FileWatcher::Watch(
    const std::wstring& folderPath,
    FolderChangeCallback callback,
    winrt::Microsoft::UI::Dispatching::DispatcherQueue dispatcherQueue)
{
    Stop();

    m_folderPath  = folderPath;
    m_callback    = std::move(callback);
    m_dispatcher  = dispatcherQueue;
    m_stop.store(false);

    // Open handle to the folder
    m_folderHandle = CreateFileW(
        folderPath.c_str(),
        FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED,
        nullptr);

    if (m_folderHandle == INVALID_HANDLE_VALUE) return false;

    // Stop event (manual-reset, non-signalled)
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!m_stopEvent)
    {
        CloseHandle(m_folderHandle);
        m_folderHandle = INVALID_HANDLE_VALUE;
        return false;
    }

    m_thread = std::thread([this]() { WorkerThread(); });
    return true;
}

void FileWatcher::Stop()
{
    m_stop.store(true);

    if (m_stopEvent)
    {
        SetEvent(m_stopEvent);
    }

    if (m_thread.joinable())
        m_thread.join();

    if (m_folderHandle != INVALID_HANDLE_VALUE)
    {
        CloseHandle(m_folderHandle);
        m_folderHandle = INVALID_HANDLE_VALUE;
    }

    if (m_stopEvent)
    {
        CloseHandle(m_stopEvent);
        m_stopEvent = nullptr;
    }
}

void FileWatcher::WorkerThread()
{
    constexpr DWORD kBufSize = 32768;
    std::vector<BYTE> buf(kBufSize);

    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return;

    auto guard = std::shared_ptr<void>(ov.hEvent,
        [](HANDLE h) { if (h) CloseHandle(h); });

    while (!m_stop.load())
    {
        ResetEvent(ov.hEvent);

        DWORD bytesReturned = 0;
        BOOL ok = ReadDirectoryChangesW(
            m_folderHandle,
            buf.data(),
            kBufSize,
            FALSE,    // don't watch subtrees
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE,
            &bytesReturned,
            &ov,
            nullptr);

        if (!ok) break;

        HANDLE waitHandles[] = { ov.hEvent, m_stopEvent };
        DWORD waitResult = WaitForMultipleObjects(
            2, waitHandles, FALSE, INFINITE);

        if (waitResult == WAIT_OBJECT_0 + 1 || m_stop.load())
            break;  // stop event signalled

        if (waitResult != WAIT_OBJECT_0) break;

        if (!GetOverlappedResult(m_folderHandle, &ov, &bytesReturned, FALSE))
            break;

        if (bytesReturned == 0) continue;

        // Parse the notification records
        const BYTE* p   = buf.data();
        const BYTE* end = p + bytesReturned;
        bool stopParsing = false;

        while (!stopParsing && p < end)
        {
            const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(p);
            std::wstring fileName(
                info->FileName,
                info->FileNameLength / sizeof(WCHAR));

            FolderChangeEvent evt;
            evt.fileName = fileName;

            switch (info->Action)
            {
            case FILE_ACTION_ADDED:
                evt.type = FolderChangeType::Added;
                break;
            case FILE_ACTION_REMOVED:
                evt.type = FolderChangeType::Removed;
                break;
            case FILE_ACTION_RENAMED_OLD_NAME:
                evt.type    = FolderChangeType::Renamed;
                evt.oldName = fileName;
                // peek at the next record for the new name
                if (info->NextEntryOffset != 0)
                {
                    const auto* next = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(
                        p + info->NextEntryOffset);
                    evt.fileName = std::wstring(
                        next->FileName,
                        next->FileNameLength / sizeof(WCHAR));
                }
                break;
            default:
                // Skip unrecognised actions
                if (info->NextEntryOffset == 0)
                {
                    stopParsing = true;
                    continue;
                }
                p += info->NextEntryOffset;
                continue;
            }

            // Marshal to UI thread
            if (m_dispatcher && m_callback)
            {
                auto capturedEvt = evt;
                auto cb  = m_callback;
                m_dispatcher.TryEnqueue([cb, capturedEvt]()
                {
                    cb(capturedEvt);
                });
            }

            if (info->NextEntryOffset == 0) break;
            p += info->NextEntryOffset;
        }
    }
}

} // namespace ScreenCapture
