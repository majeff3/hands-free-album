#pragma once
#include <windows.h>
#include <winrt/base.h>
#include <filesystem>

namespace album
{
    // A byte-range lock is shared across processes and released by Windows on process exit.
    class FileLock
    {
    public:
        explicit FileLock(std::filesystem::path const& path, bool wait = true)
        {
            auto raw = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (raw == INVALID_HANDLE_VALUE) winrt::throw_last_error();
            m_file.attach(raw);
            OVERLAPPED range{};
            if (LockFileEx(raw,LOCKFILE_EXCLUSIVE_LOCK | (wait ? 0 : LOCKFILE_FAIL_IMMEDIATELY),0,1,0,&range)) m_locked = true;
            else if (wait || GetLastError() != ERROR_LOCK_VIOLATION) winrt::throw_last_error();
        }
        FileLock(FileLock const&) = delete;
        bool acquired() const { return m_locked; }
    private:
        winrt::handle m_file;
        bool m_locked{};
    };
}
