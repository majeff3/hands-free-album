#include "Catalog.h"
#include "ImageLoader.h"
#include <windows.h>
#include <winrt/base.h>
#include <algorithm>

namespace album
{
    namespace
    {
        bool digit(wchar_t c) { return c >= L'0' && c <= L'9'; }
        constexpr bool redirectsName(DWORD attributes,DWORD tag)
        {
            return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(tag);
        }
        static_assert(redirectsName(FILE_ATTRIBUTE_REPARSE_POINT,IO_REPARSE_TAG_MOUNT_POINT));
        static_assert(redirectsName(FILE_ATTRIBUTE_REPARSE_POINT,IO_REPARSE_TAG_SYMLINK));
        static_assert(!redirectsName(FILE_ATTRIBUTE_REPARSE_POINT,IO_REPARSE_TAG_CLOUD));
        static_assert(!redirectsName(FILE_ATTRIBUTE_REPARSE_POINT,IO_REPARSE_TAG_WOF));
        Id fileTime(FILETIME t) { return (Id(t.dwHighDateTime)<<32) | t.dwLowDateTime; }
        int ordinal(std::wstring_view a, std::wstring_view b, bool ignoreCase)
        {
            return CompareStringOrdinal(a.data(),int(a.size()),b.data(),int(b.size()),ignoreCase) - CSTR_EQUAL;
        }
    }

    bool nameLess(std::wstring_view left, std::wstring_view right)
    {
        auto a = left, b = right;
        while (!a.empty() && !b.empty())
        {
            if (digit(a.front()) && digit(b.front()))
            {
                auto na = a.find_first_not_of(L"0123456789");
                auto nb = b.find_first_not_of(L"0123456789");
                auto x = a.substr(0,na), y = b.substr(0,nb);
                a.remove_prefix(x.size()); b.remove_prefix(y.size());
                x.remove_prefix(std::min(x.size(),x.find_first_not_of(L'0')));
                y.remove_prefix(std::min(y.size(),y.find_first_not_of(L'0')));
                if (x.size() != y.size()) return x.size() < y.size();
                if (x != y) return x < y;
            }
            else
            {
                auto n = std::max(std::size_t{1},std::min({a.size(),b.size(),a.find_first_of(L"0123456789"),b.find_first_of(L"0123456789")}));
                int order = ordinal(a.substr(0,n),b.substr(0,n),true);
                if (order) return order < 0;
                a.remove_prefix(n); b.remove_prefix(n);
            }
        }
        if (a.empty() != b.empty()) return a.empty();
        return left < right;
    }

    Id directoryTime(fs::path const& directory)
    {
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        winrt::check_bool(GetFileAttributesExW(directory.c_str(),GetFileExInfoStandard,&attributes));
        if (!(attributes.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) throw winrt::hresult_invalid_argument(L"來源已不是資料夾。");
        return fileTime(attributes.ftLastWriteTime);
    }

    std::vector<SourceEntry> listSource(fs::path const& directory, std::stop_token stop)
    {
        if (stop.stop_requested()) throw winrt::hresult_canceled();
        ++SourceCounters::directories;
        WIN32_FIND_DATAW f{};
        HANDLE search = FindFirstFileExW((directory/L"*").c_str(),FindExInfoBasic,&f,FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH);
        if (search == INVALID_HANDLE_VALUE)
        {
            if (GetLastError() == ERROR_FILE_NOT_FOUND) return {};
            winrt::throw_last_error();
        }
        struct FindHandle { HANDLE value; ~FindHandle() { FindClose(value); } } close{search};
        std::vector<SourceEntry> entries;
        do
        {
            if (stop.stop_requested()) throw winrt::hresult_canceled();
            std::wstring name(f.cFileName);
            if (name == L"." || name == L".." || redirectsName(f.dwFileAttributes,f.dwReserved0)) continue;
            bool directoryEntry=(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)!=0;
            // StorageFile rejects hidden/system files, including AppleDouble sidecars
            // with image extensions. Keep directory traversal and real I/O errors intact.
            if (!directoryEntry && (f.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
            entries.push_back({std::move(name),directoryEntry,
                               fileTime(f.ftLastWriteTime),(Id(f.nFileSizeHigh)<<32) | f.nFileSizeLow});
        } while (FindNextFileW(search,&f));
        if (GetLastError() != ERROR_NO_MORE_FILES) winrt::throw_last_error();
        std::sort(entries.begin(),entries.end(),[](auto const& a,auto const& b) {
            if (a.directory != b.directory) return a.directory;
            if (!a.directory)
            {
                auto stem = [](std::wstring_view name) { return name.substr(0,name.rfind(L'.')); };
                auto left = stem(a.name), right = stem(b.name);
                if (left != right) return nameLess(left,right);
            }
            return nameLess(a.name,b.name);
        });
        return entries;
    }

    void orderPhotos(std::vector<SourceEntry>& entries, Sort sort)
    {
        // listSource supplies natural ascending order, including the name tie-break for dates.
        std::erase_if(entries, [](auto const& entry) { return entry.directory || !supportedExtension(entry.name); });
        if (sort == Sort::NameDesc) std::reverse(entries.begin(), entries.end());
        if (sort == Sort::DateAsc || sort == Sort::DateDesc)
            std::stable_sort(entries.begin(), entries.end(), [sort](auto const& a, auto const& b) {
                return sort == Sort::DateAsc ? a.modified < b.modified : a.modified > b.modified;
            });
    }
}
