#include "Catalog.h"
#include "FileLock.h"
#include "Database.h"
#include <algorithm>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <fstream>
#include <iterator>

using namespace winrt;
using namespace Windows::Data::Json;

namespace album
{
    static bool validDuration(double value)
    {
        return value>=500 && value<=30000 && value==static_cast<int>(value) && static_cast<int>(value)%500==0;
    }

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
        if (validDuration(duration)) result.durationMs=static_cast<int>(duration);
        auto defaultDuration=object.GetNamedNumber(L"defaultDurationMs",0);
        if (validDuration(defaultDuration)) result.defaultDurationMs=static_cast<int>(defaultDuration);
        auto language=object.GetNamedString(L"language",L"zh-Hant");
        auto theme=object.GetNamedString(L"theme",L"white");
        for (size_t i=0;i<std::size(themeTags);++i)
            if (theme==themeTags[i]) result.theme=static_cast<Theme>(i);
        auto width=object.GetNamedNumber(L"coverWidth",CoverLayout::defaultWidth);
        auto count=object.GetNamedNumber(L"coversPerPage",CoverLayout::defaultPerPage);
        if (CoverLayout::validWidth(width)) result.covers.width=static_cast<int>(width);
        if (CoverLayout::validCount(count)) result.covers.perPage=static_cast<int>(count);
        result.covers.automatic=object.GetNamedBoolean(L"autoCoverPage",true);
        for (size_t i=0;i<std::size(languageTags);++i)
            if (language==languageTags[i]) result.language=static_cast<Language>(i);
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
        object.Insert(L"language",JsonValue::CreateStringValue(languageTags[static_cast<int>(settings.language)]));
        object.Insert(L"theme",JsonValue::CreateStringValue(themeTags[static_cast<int>(settings.theme)]));
        object.Insert(L"coverWidth",JsonValue::CreateNumberValue(settings.covers.width));
        object.Insert(L"coversPerPage",JsonValue::CreateNumberValue(settings.covers.perPage));
        object.Insert(L"autoCoverPage",JsonValue::CreateBooleanValue(settings.covers.automatic));
        if (settings.defaultDurationMs)
            object.Insert(L"defaultDurationMs",JsonValue::CreateNumberValue(*settings.defaultDurationMs));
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
        auto destination=data/L"settings.json";
        auto deadline=GetTickCount64()+1000;
        // A short-lived reader can prevent Windows from replacing the old file.
        while (!MoveFileExW(temp.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        {
            DWORD error=GetLastError();
            if ((error!=ERROR_SHARING_VIOLATION && error!=ERROR_ACCESS_DENIED) || GetTickCount64()>=deadline)
                throw_hresult(HRESULT_FROM_WIN32(error));
            Sleep(20);
        }
    }

    Settings Catalog::applySettings(Settings const& original, std::vector<RootPath> const& paths,
                                    Language language, int defaultDurationMs, std::optional<CoverLayout> covers,
                                    std::optional<Theme> theme) const
    {
        auto layout=covers.value_or(original.covers);
        auto appearance=theme.value_or(original.theme);
        if (language<Language::Traditional || language>Language::English || !validDuration(defaultDurationMs) ||
            appearance<Theme::Black || appearance>Theme::Yellow ||
            !CoverLayout::validWidth(layout.width) || !CoverLayout::validCount(layout.perPage))
            throw hresult_invalid_argument();
        std::vector<Root> roots;
        for (auto const& row : paths)
        {
            auto old=std::find_if(original.roots.begin(),original.roots.end(),[&](auto const& r){return r.id==row.id;});
            if (!row.id.empty() && old==original.roots.end()) throw hresult_invalid_argument();
            auto path=row.path;
            auto const& typed=row.path.native();
            if (typed.size()>=2 && typed.front()==L'"' && typed.back()==L'"')
                path=typed.substr(1,typed.size()-2); // Explorer's "Copy as path" includes these quotes.
            if (!path.is_absolute()) throw hresult_invalid_argument(L"請輸入完整的資料夾路徑。");
            Root root;
            if (old!=original.roots.end() && path==old->path)
                root=*old; // An unchanged, offline library can still keep its index.
            else
            {
                root=identifyRoot(path);
                if (old!=original.roots.end())
                {
                    bool sameDirectory=!root.fileId.empty() && !old->fileId.empty()
                        ? root.fileId==old->fileId : samePath(root.path,old->path);
                    if (sameDirectory) root.id=old->id;
                }
            }
            if (std::any_of(roots.begin(),roots.end(),[&](auto const& r) {
                return samePath(root.path,r.path) || (!root.fileId.empty() && root.fileId==r.fileId);
            })) throw hresult_invalid_argument(L"這個資料夾已在清單中。");
            roots.push_back(std::move(root));
        }

        Settings current;
        bool editRoots=roots!=original.roots;
        {
            FileLock lock(m_data/L"settings.lock");
            current=readSettings(m_data);
            bool changed=false;
            auto merge=[&](auto& value, auto const& baseline, auto const& draft) {
                if (draft==baseline || draft==value) return;
                if (value!=baseline) throw hresult_changed_state(L"其他視窗已修改設置，請取消後重新開啟。");
                value=draft;
                changed=true;
            };
            merge(current.roots,original.roots,roots);
            merge(current.language,original.language,language);
            merge(current.theme,original.theme,appearance);
            merge(current.defaultDurationMs,original.defaultDurationMs,std::optional{defaultDurationMs});
            merge(current.covers.width,original.covers.width,layout.width);
            merge(current.covers.perPage,original.covers.perPage,layout.perPage);
            merge(current.covers.automatic,original.covers.automatic,layout.automatic);
            if (changed) saveSettings(m_data,current);
        }
        // Detached IDs cannot be reused by a later registration. Startup retries interrupted reclamation.
        if (editRoots)
        {
            try {
                sql::Connection db(database(),true);
                sql::Transaction tx(db,true);
                sql::Statement discard(db,"DELETE FROM RootState WHERE root_id=?");
                for (auto const& prior : original.roots)
                    if (std::none_of(current.roots.begin(),current.roots.end(),[&](auto const& r){return r.id==prior.id;}))
                    { discard.bind(1,prior.id); discard.run(); }
                tx.commit();
            } catch (sql::Error const&) { }
        }
        return current;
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
        if (!validDuration(milliseconds)) throw hresult_invalid_argument();
        FileLock lock(m_data/L"settings.lock");
        if (superseded.stop_requested()) throw hresult_canceled();
        auto entries=readSettings(m_data);
        entries.durationMs=milliseconds;
        saveSettings(m_data,entries);
    }
}
