#include "Catalog.h"
#include "FileLock.h"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <fstream>
#include <iterator>

using namespace winrt;
using namespace Windows::Data::Json;

namespace album
{
    Root identifyRoot(fs::path const& chosen)
    {
        auto path = fs::absolute(chosen).lexically_normal().make_preferred();
        if (!path.has_filename() && path != path.root_path()) path = path.parent_path();
        auto raw = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (raw == INVALID_HANDLE_VALUE) throw_last_error();
        handle file(raw);
        BY_HANDLE_FILE_INFORMATION info{};
        check_bool(GetFileInformationByHandle(raw,&info));
        if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) throw hresult_invalid_argument(L"請選取資料夾。");
        std::string key;
        FILE_ID_INFO id{};
        if (GetFileInformationByHandleEx(raw,FileIdInfo,&id,sizeof(id)))
        {
            constexpr char hex[] = "0123456789abcdef";
            key = std::to_string(id.VolumeSerialNumber) + "-";
            for (auto byte : id.FileId.Identifier) { key += hex[byte >> 4]; key += hex[byte & 15]; }
        }
        auto uuid = Windows::Foundation::GuidHelper::CreateNewGuid();
        return {to_string(to_hstring(uuid)),path,path.has_filename()?path.filename().native():path.native(),key};
    }

    Settings readSettings(fs::path const& data)
    {
        Settings result;
        auto path = data / L"settings.json";
        std::ifstream input(path,std::ios::binary);
        if (!input)
        {
            if (!fs::exists(path)) return result;
            throw hresult_error(E_FAIL,L"無法讀取相冊設定。");
        }
        std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        auto object = JsonObject::Parse(to_hstring(text));
        auto sort = object.GetNamedNumber(L"sort",0);
        auto duration = object.GetNamedNumber(L"durationMs",3000);
        if (sort>=0 && sort<=3 && static_cast<int>(sort)==sort) result.sort=static_cast<Sort>(static_cast<int>(sort));
        if (duration>=500 && duration<=30000 && static_cast<int>(duration)==duration && static_cast<int>(duration)%500==0)
            result.durationMs=static_cast<int>(duration);
        for (auto const& value : object.GetNamedArray(L"roots"))
        {
            auto row = value.GetObject();
            Root root{to_string(row.GetNamedString(L"id")),row.GetNamedString(L"path").c_str(),
                      std::wstring(row.GetNamedString(L"name")),to_string(row.GetNamedString(L"fileId", L""))};
            if (root.id.empty() || !root.path.is_absolute()) throw hresult_invalid_argument(L"相冊根目錄設定無效。");
            result.roots.push_back(std::move(root));
        }
        return result;
    }

    void saveSettings(fs::path const& data, Settings const& settings)
    {
        JsonArray rows;
        for (auto const& r : settings.roots)
        {
            JsonObject row;
            row.Insert(L"id",JsonValue::CreateStringValue(to_hstring(r.id)));
            row.Insert(L"path",JsonValue::CreateStringValue(r.path.native()));
            row.Insert(L"name",JsonValue::CreateStringValue(r.name));
            row.Insert(L"fileId",JsonValue::CreateStringValue(to_hstring(r.fileId)));
            rows.Append(row);
        }
        JsonObject object;
        object.Insert(L"roots",rows);
        object.Insert(L"sort",JsonValue::CreateNumberValue(static_cast<int>(settings.sort)));
        object.Insert(L"durationMs",JsonValue::CreateNumberValue(settings.durationMs));
        auto text = to_string(object.Stringify());
        auto temp = data / L"settings.json.tmp";
        auto raw = CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (raw == INVALID_HANDLE_VALUE) throw_last_error();
        handle stream(raw);
        DWORD written{};
        check_bool(WriteFile(raw,text.data(),static_cast<DWORD>(text.size()),&written,nullptr));
        if (written != text.size()) throw hresult_error(HRESULT_FROM_WIN32(ERROR_DISK_FULL));
        check_bool(FlushFileBuffers(raw));
        stream.close();
        check_bool(MoveFileExW(temp.c_str(),(data/L"settings.json").c_str(),MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH));
    }

    void Catalog::setSort(Sort sort) const
    {
        if (sort<Sort::NameDesc || sort>Sort::DateDesc) throw hresult_invalid_argument();
        FileLock lock(m_data/L"settings.lock");
        auto entries=readSettings(m_data);
        entries.sort=sort;
        saveSettings(m_data,entries);
    }

    void Catalog::setDuration(int milliseconds,std::stop_token superseded) const
    {
        if (milliseconds<500 || milliseconds>30000 || milliseconds%500) throw hresult_invalid_argument();
        FileLock lock(m_data/L"settings.lock");
        if (superseded.stop_requested()) throw hresult_canceled();
        auto entries=readSettings(m_data);
        entries.durationMs=milliseconds;
        saveSettings(m_data,entries);
    }
}
