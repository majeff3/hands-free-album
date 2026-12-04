#include <windows.h>
#include "CatalogOrder.h"
#include "Database.h"
#include "ImageLoader.h"
#include <algorithm>

namespace album
{
    bool samePath(fs::path const& a,fs::path const& b)
    {
        return CompareStringOrdinal(a.c_str(),-1,b.c_str(),-1,TRUE)==CSTR_EQUAL;
    }

    namespace
    {
        Playlist locateCurrent(std::vector<fs::path> paths,fs::path const& photo)
        {
            auto it=std::find(paths.begin(),paths.end(),photo);
            if (it==paths.end()) it=std::find_if(paths.begin(),paths.end(),[&](auto const& item){return samePath(item,photo);});
            if (it==paths.end()) throw winrt::hresult_error(E_FAIL,L"目前圖片已移動，請重新選圖。");
            auto index=static_cast<size_t>(it-paths.begin());
            return {std::move(paths),index};
        }

        fs::path underRoot(fs::path const& photo,fs::path const& root)
        {
            auto part=photo.begin();
            for (auto const& component:root)
            {
                if (part==photo.end() || !samePath(*part,component)) return {};
                ++part;
            }
            fs::path relative;
            for (;part!=photo.end();++part) relative/=*part;
            return relative;
        }

        Id findAlbum(sql::Connection const& db,Root const& root,Id gen,fs::path const& relative,bool compact)
        {
            std::string lookup=compact ? "SELECT node_id FROM Node WHERE kind=1 AND root_id=? AND gen=? AND relative_path=?"
                                       : "SELECT album_id FROM ImageEntry WHERE root_id=? AND gen=? AND relative_path=?";
            auto lookupWith=[&](std::string query)->Id {
                sql::Statement entry(db,query.c_str());
                entry.bind(1,root.id); entry.bind(2,gen); entry.bind(3,compact ? relative.parent_path().native() : relative.native());
                return entry.next() ? entry.number(0) : 0;
            };
            if (auto album=lookupWith(lookup)) return album;
            // FileOpenPicker can return a spelling with different Windows path casing.
            return lookupWith(std::string(lookup)+" COLLATE windows_path");
        }
    }

    std::shared_ptr<AlbumFiles const> Catalog::albumFiles(Root const& root,Id gen,Id albumId,fs::path const& folder,
        Sort sort,std::stop_token stop,std::shared_ptr<AlbumFiles const> retained) const
    {
        if (stop.stop_requested()) throw winrt::hresult_canceled();
        auto matches=[&](std::shared_ptr<AlbumFiles const> const& files) {
            return files && files->root.id==root.id && files->root.path==root.path &&
                   files->generation==gen && files->albumId==albumId && files->sort==sort;
        };
        {
            std::lock_guard lock(m_filesMutex);
            if (matches(retained)) m_files=std::move(retained);
            if (matches(m_files)) return m_files;
        }
        auto directory=root.path/folder;
        auto entries=listSource(directory,stop);
        orderPhotos(entries,sort);
        auto files=std::make_shared<AlbumFiles>(AlbumFiles{root,gen,albumId,std::move(directory),sort,std::move(entries)});
        std::lock_guard lock(m_filesMutex);
        if (stop.stop_requested()) throw winrt::hresult_canceled();
        m_files=files;
        return files;
    }

    Playlist Catalog::playlist(fs::path const& photo,Sort sort,std::string const& preferredRoot) const
    {
        auto path=fs::absolute(photo).lexically_normal().make_preferred();
        if (!fs::is_regular_file(path)) throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND),L"目前圖片已移動，請重新選圖。");
        auto roots=settings().roots;
        std::stable_sort(roots.begin(),roots.end(),[&](auto const& a,auto const& b) {
            if ((a.id==preferredRoot)!=(b.id==preferredRoot)) return a.id==preferredRoot;
            return a.path.native().size()>b.path.native().size();
        });
        std::optional<Root> indexedRoot;
        Id indexedGeneration{}, indexedAlbum{};
        {
            sql::Connection db(database(),false);
            db.check(sqlite3_create_collation(db.handle,"windows_path",SQLITE_UTF16,nullptr,
                [](void*,int na,void const* a,int nb,void const* b) {
                    return CompareStringOrdinal(static_cast<wchar_t const*>(a),na/2,
                        static_cast<wchar_t const*>(b),nb/2,TRUE)-CSTR_EQUAL;
                }));
            sql::Transaction read(db,false);
            sql::Statement schema(db,"PRAGMA user_version");
            schema.next();
            bool compact=schema.number(0)>=3;
            for (auto const& root:roots)
            {
                auto relative=underRoot(path,root.path);
                if (relative.empty()) continue;
                sql::Statement generation(db,"SELECT active_gen FROM RootState WHERE root_id=?");
                generation.bind(1,root.id);
                if (!generation.next()) continue;
                auto gen=generation.number(0);
                auto album=findAlbum(db,root,gen,relative,compact);
                if (!album) continue;
                if (compact)
                {
                    indexedRoot=root;
                    indexedGeneration=gen;
                    indexedAlbum=album;
                    break;
                }
                std::string query="SELECT n.relative_path FROM ImageEntry n WHERE n.root_id=? AND n.gen=? AND n.album_id=? ORDER BY ";
                query+=orderBy(sort);
                sql::Statement entries(db,query.c_str());
                entries.bind(1,root.id); entries.bind(2,gen); entries.bind(3,album);
                std::vector<fs::path> paths;
                while (entries.next()) paths.push_back(root.path/entries.wide(0));
                return locateCurrent(std::move(paths),path);
            }
        }
        if (indexedRoot)
        {
            auto folder=underRoot(path,indexedRoot->path).parent_path();
            auto files=albumFiles(*indexedRoot,indexedGeneration,indexedAlbum,folder,sort);
            std::vector<fs::path> paths;
            paths.reserve(files->entries.size());
            bool present=false;
            for (auto const& entry : files->entries)
            {
                paths.push_back(files->directory/entry.name);
                if (samePath(paths.back(),path)) present=true;
            }
            if (present) return locateCurrent(std::move(paths),path);
        }
        return folderPlaylist(path,sort);
    }

    Playlist folderPlaylist(fs::path const& path,Sort sort)
    {
        auto siblings=listSource(path.parent_path());
        orderPhotos(siblings,sort);
        std::vector<fs::path> paths;
        paths.reserve(siblings.size());
        for (auto const& entry:siblings) paths.push_back(path.parent_path()/entry.name);
        return locateCurrent(std::move(paths),path);
    }
}
