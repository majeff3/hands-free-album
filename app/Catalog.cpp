#include "Catalog.h"
#include "CatalogOrder.h"
#include "Database.h"
#include "FileLock.h"
#include "ImageLoader.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <chrono>
#include <memory>
#include <limits>

using namespace winrt;
using namespace Windows::Graphics::Imaging;
using namespace Windows::Storage::Streams;

namespace album
{
    using sql::Connection;
    using sql::Statement;
    using sql::Transaction;

    namespace
    {
        constexpr char schema[] = R"sql(
CREATE TABLE RootState(root_id TEXT PRIMARY KEY,active_gen INTEGER,last_success INTEGER);
CREATE TABLE Generation(root_id TEXT,gen INTEGER,PRIMARY KEY(root_id,gen),
 FOREIGN KEY(root_id) REFERENCES RootState ON DELETE CASCADE) WITHOUT ROWID;
CREATE TABLE Node(root_id TEXT,gen INTEGER,node_id INTEGER,parent_id INTEGER,relative_path TEXT NOT NULL,
 name TEXT NOT NULL,kind INTEGER NOT NULL DEFAULT 0,mtime_utc INTEGER NOT NULL,name_rank INTEGER NOT NULL,image_count INTEGER DEFAULT 0,
 PRIMARY KEY(root_id,gen,node_id),UNIQUE(root_id,gen,relative_path),
 FOREIGN KEY(root_id,gen) REFERENCES Generation ON DELETE CASCADE,
 FOREIGN KEY(root_id,gen,parent_id) REFERENCES Node(root_id,gen,node_id) DEFERRABLE INITIALLY DEFERRED) WITHOUT ROWID;
CREATE INDEX node_name ON Node(root_id,gen,parent_id,name_rank);
CREATE TABLE ImageEntry(root_id TEXT,gen INTEGER,image_id INTEGER,album_id INTEGER NOT NULL,relative_path TEXT NOT NULL,
 name TEXT NOT NULL,mtime_utc INTEGER NOT NULL,bytes INTEGER,width INTEGER,height INTEGER,name_rank INTEGER NOT NULL,
 PRIMARY KEY(root_id,gen,image_id),UNIQUE(root_id,gen,relative_path),UNIQUE(root_id,gen,album_id,image_id),
 FOREIGN KEY(root_id,gen,album_id) REFERENCES Node(root_id,gen,node_id) ON DELETE CASCADE) WITHOUT ROWID;
CREATE INDEX image_name ON ImageEntry(root_id,gen,album_id,name_rank);
CREATE TABLE Thumbnail(root_id TEXT,gen INTEGER,image_id INTEGER,data BLOB NOT NULL,PRIMARY KEY(root_id,gen,image_id),
 FOREIGN KEY(root_id,gen,image_id) REFERENCES ImageEntry ON DELETE CASCADE) WITHOUT ROWID;
CREATE TABLE Cover(root_id TEXT,gen INTEGER,album_id INTEGER,sort_mode INTEGER,image_id INTEGER NOT NULL,
 PRIMARY KEY(root_id,gen,album_id,sort_mode),
 FOREIGN KEY(root_id,gen,album_id,image_id) REFERENCES ImageEntry(root_id,gen,album_id,image_id) ON DELETE CASCADE) WITHOUT ROWID;
PRAGMA user_version=1;
)sql";

        Id version(Connection const& db)
        {
            Statement ver(db,"PRAGMA user_version");
            ver.next();
            auto current=ver.number(0);
            if (current>Catalog::currentSchema) throw hresult_error(E_FAIL,L"索引版本較新，請更新應用程式。");
            return current;
        }

        void addCovers(Connection const& db,std::string const* root = nullptr,Id gen = 0)
        {
            for (auto mode : {Sort::NameAsc,Sort::DateAsc,Sort::DateDesc})
            {
                std::string query="INSERT INTO Cover SELECT a.root_id,a.gen,a.node_id,?1,"
                    "(SELECT n.image_id FROM ImageEntry n WHERE (n.root_id,n.gen,n.album_id)=(a.root_id,a.gen,a.node_id) ORDER BY ";
                query+=orderBy(mode);
                query+=" LIMIT 1) FROM Node a WHERE a.kind=1";
                if (root) query+=" AND a.root_id=?2 AND a.gen=?3";
                Statement choose(db,query.c_str());
                choose.bind(1,static_cast<int>(mode));
                if (root) { choose.bind(2,*root); choose.bind(3,gen); }
                choose.run();
            }
        }

        void prepareDatabase(fs::path const& path,int wanted,std::function<void()> const& beforeCommit)
        {
            Connection db(path,true);
            auto current=version(db);
            std::optional<FileLock> upgradeLock;
            std::optional<Transaction> migration;
            if (current<wanted)
            {
                if (current>0) upgradeLock.emplace(path.parent_path()/L"scan.lock");
                db.exec("PRAGMA journal_mode=WAL");
                migration.emplace(db,true);
                current=version(db);
                if (current==0) db.exec(schema);
                if (current<2 && wanted>=2)
                {
                    db.exec("CREATE INDEX node_date_asc ON Node(root_id,gen,parent_id,mtime_utc ASC,name_rank ASC);"
                            "CREATE INDEX node_date_desc ON Node(root_id,gen,parent_id,mtime_utc DESC,name_rank ASC);"
                            "CREATE INDEX image_date_asc ON ImageEntry(root_id,gen,album_id,mtime_utc ASC,name_rank ASC);"
                            "CREATE INDEX image_date_desc ON ImageEntry(root_id,gen,album_id,mtime_utc DESC,name_rank ASC);");
                    addCovers(db);
                    db.exec("PRAGMA user_version=2");
                }
                if (current<3 && wanted>=3)
                {
                    // Retain the covers of existing offline roots. Other image rows own their
                    // thumbnails through a cascading foreign key and are no longer needed.
                    db.exec(R"sql(
                        DELETE FROM ImageEntry AS i WHERE NOT EXISTS (
                            SELECT 1 FROM Cover c WHERE (c.root_id,c.gen,c.album_id,c.image_id)=
                                                        (i.root_id,i.gen,i.album_id,i.image_id));
                        ALTER TABLE Node ADD COLUMN album_count INTEGER NOT NULL DEFAULT 0;
                        WITH RECURSIVE ancestors(root_id,gen,node_id) AS (
                            SELECT root_id,gen,node_id FROM Node WHERE kind=1
                            UNION ALL SELECT n.root_id,n.gen,n.parent_id FROM ancestors a
                            JOIN Node n USING(root_id,gen,node_id) WHERE n.parent_id IS NOT NULL
                        ), counts AS (SELECT root_id,gen,node_id,count(*) AS total FROM ancestors GROUP BY 1,2,3)
                        UPDATE Node AS n SET album_count=c.total FROM counts c
                            WHERE (n.root_id,n.gen,n.node_id)=(c.root_id,c.gen,c.node_id);
                        PRAGMA user_version=3;
                    )sql");
                }
                if (current<4 && wanted>=4)
                    db.exec("CREATE INDEX node_kind_name ON Node(root_id,gen,parent_id,kind,name_rank);"
                            "CREATE INDEX node_kind_date_asc ON Node(root_id,gen,parent_id,kind,mtime_utc ASC,name_rank ASC);"
                            "CREATE INDEX node_kind_date_desc ON Node(root_id,gen,parent_id,kind,mtime_utc DESC,name_rank ASC);"
                            "DROP INDEX node_name; DROP INDEX node_date_asc; DROP INDEX node_date_desc;"
                            "PRAGMA user_version=4;");
                if (current<5 && wanted>=5)
                    db.exec("ALTER TABLE RootState ADD COLUMN format_gen INTEGER;"
                            "PRAGMA user_version=5;");
                if (current<6 && wanted>=6)
                {
                    // An existing v5 cache may have omitted a BOM-prefixed SVG
                    // album or stored the wrong GIF canvas or WebP orientation.
                    if (current==5) db.exec("UPDATE RootState SET format_gen=NULL");
                    db.exec("PRAGMA user_version=6;");
                }
                if (beforeCommit) beforeCommit();
            }
            Statement probe(db,"SELECT active_gen FROM RootState LIMIT 1");
            probe.next();
            if (migration) migration->commit();
        }

        void requireRegistered(Settings const& settings, Root const& expected)
        {
            if (std::none_of(settings.roots.begin(),settings.roots.end(),[&](auto const& root){
                return root.id==expected.id && root.path==expected.path;
            }))
                throw hresult_canceled();
        }
        void checkStop(std::stop_token stop) { if (stop.stop_requested()) throw hresult_canceled(); }

        bool invalidImage(hresult code)
        {
            switch(code)
            {
            case E_INVALIDARG: case WINCODEC_ERR_COMPONENTNOTFOUND: case WINCODEC_ERR_UNKNOWNIMAGEFORMAT:
            case WINCODEC_ERR_BADIMAGE: case WINCODEC_ERR_BADHEADER: case WINCODEC_ERR_BADSTREAMDATA:
            case WINCODEC_ERR_FRAMEMISSING: case WINCODEC_ERR_BADMETADATAHEADER: return true;
            default: return false;
            }
        }

        Bytes encodeThumbnail(SoftwareBitmap const& bitmap, fs::path const& name)
        {
            InMemoryRandomAccessStream stream;
            auto format = imageFormat(name);
            bool png = format != ImageFormat::Jpeg && format != ImageFormat::Bmp;
            auto encoder = BitmapEncoder::CreateAsync(png ? BitmapEncoder::PngEncoderId() : BitmapEncoder::JpegEncoderId(),stream).get();
            encoder.SetSoftwareBitmap(bitmap);
            encoder.FlushAsync().get();
            DataReader reader(stream.GetInputStreamAt(0));
            auto size = static_cast<uint32_t>(stream.Size());
            if (!size || reader.LoadAsync(size).get() != size) throw hresult_error(E_FAIL,L"縮圖寫入失敗。");
            Bytes result(size);
            reader.ReadBytes(result);
            return result;
        }

        DecodedPhoto decodeCover(fs::path const& path, std::stop_token stop)
        {
            try { return decodeThumbnail(path,stop); }
            catch (hresult_error const& error)
            {
                if (invalidImage(error.code()) || error.code()==HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) return {};
                throw;
            }
        }

        struct Frame
        {
            fs::path relative;
            Id id{}, images{}, cover{};
            Id childAlbums{};
            std::vector<SourceEntry> entries;
            size_t position{};
        };

        class Scanner
        {
        public:
            Scanner(Connection const& db, Root const& root, Id gen, std::stop_token stop, bool compact, Sort sort)
              : m_db(db),m_root(root),m_gen(gen),m_stop(stop),m_compact(compact),m_sort(sort),
                node(db,"INSERT INTO Node(root_id,gen,node_id,parent_id,relative_path,name,mtime_utc,name_rank) VALUES(?,?,?,?,?,?,?,?)"),
                photo(db,"INSERT INTO ImageEntry VALUES(?,?,?,?,?,?,?,?,?,?,?)"),
                thumb(db,"INSERT INTO Thumbnail VALUES(?,?,?,?)"),
                cover(db,"INSERT INTO Cover VALUES(?,?,?,?,?)"),
                finish(db,compact ? "UPDATE Node SET kind=?1,image_count=?2,album_count=?6 WHERE root_id=?3 AND gen=?4 AND node_id=?5"
                                  : "UPDATE Node SET kind=?,image_count=? WHERE root_id=? AND gen=? AND node_id=?"),
                prune(db,"DELETE FROM Node WHERE root_id=? AND gen=? AND node_id=?") {}

            void scan()
            {
                // Legacy imports batch every photo. In v3, source I/O can take seconds
                // on a removable drive; leave the writer available while reading a cover.
                std::optional<Transaction> batch;
                if (!m_compact) batch.emplace(m_db,true);
                push({},0,m_root.name,directoryTime(m_root.path),0);
                unsigned work{};
                while (!frames.empty())
                {
                    checkStop(m_stop);
                    auto& current = frames.back();
                    if (current.position < current.entries.size())
                    {
                        auto const& entry = current.entries[current.position++];
                        auto rank = static_cast<Id>(current.position);
                        auto path = current.relative / entry.name;
                        if (entry.directory) push(path,current.id,entry.name,entry.modified,rank);
                        else if (supportedExtension(path)) addImage(current,path,entry,rank);
                    }
                    else
                    {
                        auto albums = current.childAlbums + (current.images ? 1 : 0);
                        bool keep = albums || frames.size()==1;
                        if (keep)
                        {
                            finish.bind(1,current.images ? 1 : 0); finish.bind(2,current.images);
                            if (m_compact) finish.bind(6,albums);
                            keys(finish,3); finish.bind(5,current.id); finish.run();
                            if (current.images)
                            {
                                keys(cover); cover.bind(3,current.id); cover.bind(4,static_cast<int>(m_sort));
                                cover.bind(5,current.cover); cover.run();
                            }
                        }
                        else { keys(prune); prune.bind(3,current.id); prune.run(); }
                        frames.pop_back();
                        if (!frames.empty()) frames.back().childAlbums += albums;
                    }
                    if (batch && ++work % 50 == 0) { batch->commit(); batch.emplace(m_db,true); }
                }
                if (batch) batch->commit();
            }
        private:
            void keys(Statement& s,int start=1) { s.bind(start,m_root.id); s.bind(start+1,m_gen); }
            void push(fs::path relative,Id parent,std::wstring const& name,Id modified,Id rank)
            {
                Id id = ++nextNode;
                keys(node); node.bind(3,id);
                if (parent) node.bind(4,parent); else node.null(4);
                node.bind(5,relative.native()); node.bind(6,name); node.bind(7,modified); node.bind(8,rank); node.run();
                auto entries = listSource(m_root.path/relative,m_stop);
                Frame frame{std::move(relative),id};
                if (m_compact)
                {
                    // Keep just child directories on the traversal stack. Only the first
                    // decodable photo in the selected order contributes pixels to the index.
                    for (auto& entry : entries) if (entry.directory) frame.entries.push_back(std::move(entry));
                    orderPhotos(entries,m_sort);
                    for (size_t i=0;i<entries.size();++i)
                    {
                        addImage(frame,frame.relative/entries[i].name,entries[i],static_cast<Id>(i+1));
                        if (frame.cover) { frame.images=static_cast<Id>(entries.size()); break; }
                    }
                }
                else frame.entries=std::move(entries);
                frames.push_back(std::move(frame));
            }
            void addImage(Frame& frame,fs::path const& path,SourceEntry const& entry,Id rank)
            {
                auto image = decodeCover(m_root.path/path,m_stop);
                if (!image.bitmap) return;
                auto bytes = encodeThumbnail(image.bitmap,path);
                auto id = ++nextImage;
                std::optional<Transaction> write;
                if (m_compact) write.emplace(m_db,true);
                keys(photo); photo.bind(3,id); photo.bind(4,frame.id); photo.bind(5,path.native()); photo.bind(6,entry.name);
                photo.bind(7,entry.modified); photo.bind(8,entry.size); photo.bind(9,Id(image.original.width));
                photo.bind(10,Id(image.original.height)); photo.bind(11,rank); photo.run();
                keys(thumb); thumb.bind(3,id); thumb.bind(4,bytes); thumb.run();
                if (write) write->commit();
                ++frame.images;
                frame.cover = id;
            }
            Connection const& m_db;
            Root const& m_root;
            Id m_gen, nextNode{}, nextImage{};
            std::stop_token m_stop;
            bool m_compact;
            Sort m_sort;
            Statement node,photo,thumb,cover,finish,prune;
            std::vector<Frame> frames;
        };

        Id build(fs::path const& data,fs::path const& dbPath,Root const& root,std::stop_token stop,
                 std::function<void()> const& beforePublish)
        {
            checkStop(stop);
            Connection db(dbPath,true);
            Id gen;
            auto schemaVersion=version(db);
            Sort mode=Sort::NameDesc;
            {
                FileLock settingsLock(data/L"settings.lock");
                auto config=readSettings(data);
                requireRegistered(config,root);
                if (schemaVersion>=3) mode=config.sort;
                Transaction tx(db,true);
                Statement reg(db,"INSERT OR IGNORE INTO RootState(root_id) VALUES(?)");
                reg.bind(1,root.id); reg.run();
                Statement next(db,"SELECT coalesce(max(gen),0)+1 FROM Generation WHERE root_id=?");
                next.bind(1,root.id); next.next(); gen=next.number(0);
                Statement create(db,"INSERT INTO Generation VALUES(?,?)");
                create.bind(1,root.id); create.bind(2,gen); create.run();
                tx.commit();
            }
            try
            {
                Scanner(db,root,gen,stop,schemaVersion>=3,mode).scan();
                if (beforePublish) beforePublish();
                FileLock settingsLock(data/L"settings.lock");
                requireRegistered(readSettings(data),root);
                checkStop(stop);
                Transaction tx(db,true);
                Statement invalid(db,schemaVersion>=3 ? R"sql(SELECT 1 FROM Node n WHERE n.root_id=? AND n.gen=? AND n.kind=1
                    AND NOT EXISTS (SELECT 1 FROM Cover c JOIN Thumbnail t USING(root_id,gen,image_id)
                        WHERE (c.root_id,c.gen,c.album_id,c.sort_mode)=(n.root_id,n.gen,n.node_id,?)) LIMIT 1)sql"
                    : R"sql(SELECT 1 FROM Node n WHERE n.root_id=? AND n.gen=? AND n.kind=1 AND
                    (n.image_count!=(SELECT count(*) FROM ImageEntry i WHERE i.root_id=n.root_id AND i.gen=n.gen AND i.album_id=n.node_id)
                     OR (SELECT image_id FROM Cover c WHERE c.root_id=n.root_id AND c.gen=n.gen AND c.album_id=n.node_id AND c.sort_mode=0)
                     IS NOT (SELECT image_id FROM ImageEntry i WHERE i.root_id=n.root_id AND i.gen=n.gen AND i.album_id=n.node_id ORDER BY name_rank DESC LIMIT 1)) LIMIT 1)sql");
                invalid.bind(1,root.id); invalid.bind(2,gen);
                if (schemaVersion>=3) invalid.bind(3,static_cast<int>(mode));
                if (invalid.next()) throw hresult_error(E_FAIL,L"索引圖片數或封面不一致。");
                if (schemaVersion==2) addCovers(db,&root.id,gen);
                Statement publish(db,schemaVersion>=5
                    ? "UPDATE RootState SET active_gen=?1,format_gen=?1,last_success=unixepoch() WHERE root_id=?2"
                    : "UPDATE RootState SET active_gen=?,last_success=unixepoch() WHERE root_id=?");
                publish.bind(1,gen); publish.bind(2,root.id); publish.run();
                tx.commit();
            }
            catch (...)
            {
                try { Statement discard(db,"DELETE FROM Generation WHERE root_id=? AND gen=?"); discard.bind(1,root.id); discard.bind(2,gen); discard.run(); }
                catch (...) { /* Startup reclaim also handles interrupted cleanup. */ }
                throw;
            }
            Statement reclaim(db,"DELETE FROM Generation WHERE root_id=? AND gen<>?");
            reclaim.bind(1,root.id); reclaim.bind(2,gen); reclaim.run();
            return gen;
        }
    }

    Settings Catalog::settings(std::stop_token stop) const
    {
        FileLock lock(m_data/L"settings.lock",stop);
        return readSettings(m_data);
    }

    Settings Catalog::initialize(int schemaVersion,std::function<void()> const& beforeCommit) const
    {
        { std::lock_guard lock(m_filesMutex); m_files.reset(); }
        fs::create_directories(m_data);
        auto entries = settings();
        auto path = database();
        try { prepareDatabase(path,schemaVersion,beforeCommit); }
        catch (sql::Error const& error)
        {
            if (error.code!=SQLITE_CORRUPT && error.code!=SQLITE_NOTADB) throw;
            FileLock lock(m_data/L"scan.lock");
            // Reconstruct a separate database. Keep the damaged file until reconstruction succeeds.
            auto uuid = Windows::Foundation::GuidHelper::CreateNewGuid();
            auto suffix = std::wstring(to_hstring(uuid));
            auto fresh = m_data/(L"recovery-"+suffix+L".sqlite3");
            prepareDatabase(fresh,schemaVersion,beforeCommit);
            entries = settings();
            for (auto const& root : entries.roots) build(m_data,fresh,root,{},{});
            { Connection clean(fresh,true); clean.exec("PRAGMA wal_checkpoint(TRUNCATE)"); }
            for (auto ext : {L"-wal",L"-shm"})
            {
                fs::path side = path.native()+ext;
                if (fs::exists(side)) fs::rename(side,side.native()+L".damaged-"+suffix);
            }
            check_bool(ReplaceFileW(path.c_str(),fresh.c_str(),(m_data/(L"damaged-"+suffix+L".sqlite3")).c_str(),0,nullptr,nullptr));
        }
        FileLock scanLock(m_data/L"scan.lock",false);
        if (scanLock.acquired())
        {
            FileLock settingsLock(m_data/L"settings.lock");
            entries=readSettings(m_data);
            Connection db(path,true);
            Transaction tx(db,true);
            db.exec("DELETE FROM Generation WHERE NOT EXISTS(SELECT 1 FROM RootState r WHERE r.root_id=Generation.root_id AND r.active_gen=Generation.gen)");
            std::vector<std::string> unused;
            {
                Statement states(db,"SELECT root_id FROM RootState");
                while (states.next())
                {
                    auto id = to_string(states.wide(0));
                    if (std::none_of(entries.roots.begin(),entries.roots.end(),[&](auto const& r){return r.id==id;})) unused.push_back(id);
                }
            }
            Statement discard(db,"DELETE FROM RootState WHERE root_id=?");
            for (auto const& id : unused) { discard.bind(1,id); discard.run(); }
            tx.commit();
        }
        return entries;
    }

    Root Catalog::add(fs::path const& path) const
    {
        auto fresh=identifyRoot(path);
        FileLock lock(m_data/L"settings.lock");
        auto entries=readSettings(m_data);
        for (auto& root : entries.roots)
        {
            bool same = !fresh.fileId.empty() && !root.fileId.empty()
                ? fresh.fileId==root.fileId
                : CompareStringOrdinal(root.path.c_str(),-1,fresh.path.c_str(),-1,TRUE)==CSTR_EQUAL;
            if (!same) continue;
            std::error_code error;
            bool moved=root.path!=fresh.path && (samePath(root.path,fresh.path) || !fs::equivalent(root.path,fresh.path,error));
            bool foundId=root.fileId.empty() && !fresh.fileId.empty();
            if (moved)
            {
                root.path=fresh.path;
                root.name=fresh.name;
            }
            if (foundId) root.fileId=fresh.fileId;
            if (moved || foundId) saveSettings(m_data,entries);
            return root;
        }
        entries.roots.push_back(fresh);
        saveSettings(m_data,entries);
        return fresh;
    }

    void Catalog::remove(std::string const& id) const
    {
        FileLock lock(m_data/L"settings.lock");
        auto entries=readSettings(m_data);
        std::erase_if(entries.roots,[&](auto const& root){return root.id==id;});
        saveSettings(m_data,entries);
        Connection db(database(),true);
        Statement discard(db,"DELETE FROM RootState WHERE root_id=?");
        discard.bind(1,id); discard.run();
    }

    Id Catalog::generation(std::string const& root) const
    {
        Connection db(database(),false);
        Statement s(db,"SELECT active_gen FROM RootState WHERE root_id=?");
        s.bind(1,root); return s.next()?s.number(0):0;
    }

    bool Catalog::needsFormatScan(std::string const& root) const
    {
        Connection db(database(),false);
        Statement s(db,"SELECT 1 FROM RootState WHERE root_id=? AND active_gen=format_gen");
        s.bind(1,root);
        return !s.next();
    }

    bool includesPath(fs::path const& base,fs::path const& child)
    {
        auto current=child.begin();
        for (auto const& part:base)
        {
            if (current==child.end() || !samePath(part,*current)) return false;
            ++current;
        }
        return !base.empty();
    }

    std::vector<Root> Catalog::editAlbum(Root const& origin,fs::path const& path,std::string const& fileId,
                                        bool restoring,std::stop_token stop,std::function<void()> const& move) const
    {
        // Serialize edits with publication so a pre-edit scan cannot clear our retry marker.
        FileLock writer(m_data/L"scan.lock",stop);
        FileLock registrations(m_data/L"settings.lock",stop);
        auto roots=readSettings(m_data).roots;
        if (!restoring && std::find(roots.begin(),roots.end(),origin)==roots.end())
            throw hresult_changed_state(L"相冊位置已變更，請重新整理。");
        auto physical=fs::canonical(path.parent_path())/path.filename();
        auto volume=[](std::string_view id) {return id.substr(0,id.find('-'));};
        std::vector<Root> affected;
        for (auto const& root:roots)
        {
            bool inside=includesPath(path,root.path) || (!fileId.empty() && root.fileId==fileId);
            bool covers=includesPath(root.path,path);
            if (!inside && !covers && volume(root.fileId)==volume(fileId))
            {
                // Another root can reach this album via a junction or an alternate spelling.
                std::error_code ec;
                auto actual=fs::canonical(root.path,ec);
                if (!ec)
                {
                    inside=includesPath(physical,actual);
                    covers=includesPath(actual,physical);
                }
            }
            if (!restoring && inside) throw hresult_invalid_argument(L"請先移除相冊中的相冊庫入口。");
            if (covers || (restoring && inside)) affected.push_back(root);
        }
        checkStop(stop);
        {
            // Startup already retries a missing format_gen until a scan publishes.
            Connection db(database(),true);
            Transaction tx(db,true);
            Statement dirty(db,"UPDATE RootState SET format_gen=NULL WHERE root_id=?");
            for (auto const& root:affected) { dirty.bind(1,root.id); dirty.run(); }
            tx.commit();
        }
        move();
        return affected;
    }

    void Catalog::refreshFormats(Root const& root,std::stop_token stop) const
    {
        FileLock writer(m_data/L"scan.lock",stop);
        // Another window may have published this root while we waited.
        if (needsFormatScan(root.id)) build(m_data,database(),root,stop,{});
    }

    Id Catalog::rebuild(Root const& root,std::stop_token stop,std::function<void()> const& beforePublish) const
    {
        FileLock writer(m_data/L"scan.lock",stop);
        return build(m_data,database(),root,stop,beforePublish);
    }

    static Page indexedPage(fs::path const& database,std::string const& root,fs::path const& relative,
                            std::optional<Cursor> after,int folderLimit,int imageLimit,Sort sort,Id& sourceAlbum)
    {
        Connection db(database,false);
        Transaction read(db,false);
        Page result;
        bool compact=version(db)>=3;
        Statement state(db,"SELECT active_gen,last_success FROM RootState WHERE root_id=?");
        state.bind(1,root);
        if (!state.next() || !(result.generation=state.number(0))) return result;
        result.lastSuccess=state.number(1);
        if (after && after->generation!=result.generation) { after.reset(); result.restarted=true; }
        Statement node(db,compact ? "SELECT node_id,kind,album_count FROM Node WHERE root_id=? AND gen=? AND relative_path=?"
                                  : "SELECT node_id,kind,0 FROM Node WHERE root_id=? AND gen=? AND relative_path=?");
        node.bind(1,root); node.bind(2,result.generation); node.bind(3,relative.native());
        if (!node.next()) return result;
        result.found=true;
        result.album=node.number(1)!=0;
        result.total=node.number(2);
        if (compact && result.album) { sourceAlbum=node.number(0); return result; }
        if (after && (after->files || after->imageBookmark)) { after.reset(); result.restarted=true; }
        int limit=std::clamp(result.album ? imageLimit : folderLimit,1,(std::numeric_limits<int>::max)()-1);
        std::string select=result.album ?
            "SELECT 2,n.relative_path,n.name,0,n.image_id,n.name_rank,n.mtime_utc,NULL,NULL FROM ImageEntry n WHERE n.root_id=?1 AND n.gen=?2 AND n.album_id=?3"
            : R"sql(SELECT n.kind,n.relative_path,n.name,n.image_count,c.image_id,n.name_rank,n.mtime_utc,t.data,i.relative_path
               FROM Node n LEFT JOIN Cover c ON (c.root_id,c.gen,c.album_id,c.sort_mode)=(n.root_id,n.gen,n.node_id,?6)
               LEFT JOIN ImageEntry i ON (i.root_id,i.gen,i.image_id)=(c.root_id,c.gen,c.image_id)
               LEFT JOIN Thumbnail t ON (t.root_id,t.gen,t.image_id)=(c.root_id,c.gen,c.image_id)
               WHERE n.root_id=?1 AND n.gen=?2 AND n.parent_id=?3 AND n.kind=?8)sql";
        auto readKind=[&](Kind kind)
        {
            if (after && kind<after->kind) return;
            bool resume=after && kind==after->kind;
            auto query=select;
            if (resume) query+=afterCursor(sort);
            query+=" ORDER BY "; query+=orderBy(sort); query+=" LIMIT ?5";
            Statement list(db,query.c_str());
            list.bind(1,root); list.bind(2,result.generation); list.bind(3,node.number(0));
            list.bind(5,limit+1-static_cast<int>(result.entries.size()));
            if (!result.album) { list.bind(6,static_cast<int>(sort)); list.bind(8,static_cast<int>(kind)); }
            if (resume)
            {
                list.bind(4,after->rank);
                if (sort==Sort::DateAsc || sort==Sort::DateDesc) list.bind(7,after->modified);
            }
            while (list.next())
            {
                if (static_cast<int>(result.entries.size())==limit)
                {
                    auto const& last=result.entries.back();
                    result.next=Cursor{result.generation,last.rank,last.modified,{},last.kind};
                    break;
                }
                result.entries.push_back({kind,list.wide(1),list.wide(2),list.number(3),
                                          list.number(4),list.number(5),list.number(6),list.bytes(7),list.wide(8)});
            }
        };
        if (result.album) readKind(Kind::Image);
        else { readKind(Kind::Group); if (!result.next) readKind(Kind::Album); }
        return result;
    }

    std::vector<fs::path> Catalog::children(std::string const& root,fs::path const& folder,Sort sort,std::stop_token stop) const
    {
        checkStop(stop);
        Connection db(database(),false);
        Transaction read(db,false);
        std::vector<fs::path> paths;
        std::string query=R"sql(SELECT n.relative_path FROM RootState r
            JOIN Node p ON (p.root_id,p.gen,p.relative_path)=(r.root_id,r.active_gen,?2)
            JOIN Node n ON (n.root_id,n.gen,n.parent_id)=(p.root_id,p.gen,p.node_id)
            WHERE r.root_id=?1 AND n.kind=?3 ORDER BY )sql";
        query+=orderBy(sort);
        for (auto kind:{Kind::Group,Kind::Album})
        {
            Statement list(db,query.c_str());
            list.bind(1,root); list.bind(2,folder.native()); list.bind(3,static_cast<int>(kind));
            while (list.next()) { checkStop(stop); paths.emplace_back(list.wide(0)); }
        }
        return paths;
    }

    Page Catalog::page(std::string const& rootId,fs::path const& relative,std::optional<Cursor> after,
                       int folderLimit,int imageLimit,Sort sort,std::stop_token stop) const
    {
        checkStop(stop);
        Id sourceAlbum{};
        auto result=indexedPage(database(),rootId,relative,after,folderLimit,imageLimit,sort,sourceAlbum);
        if (!sourceAlbum) return result;
        auto roots=settings(stop).roots;
        auto root=std::find_if(roots.begin(),roots.end(),[&](auto const& item){ return item.id==rootId; });
        if (root==roots.end()) return {};
        auto files=albumFiles(*root,result.generation,sourceAlbum,relative,sort,stop,after ? after->files : nullptr);
        result.total=static_cast<Id>(files->entries.size());
        if (after && (after->imageBookmark ? after->rank<0 || after->rank>=result.total : after->files!=files)) result.restarted=true;
        auto offset=after && !result.restarted ? std::clamp<Id>(after->rank,0,result.total) : 0;
        if (after && after->imageBookmark) offset-=offset%std::max(imageLimit,1);
        result.imageStart=Cursor{result.generation,offset,0,files,Kind::Image};
        auto end=std::min(result.total,offset+std::max(imageLimit,1));
        for (Id i=offset;i<end;++i)
        {
            auto const& file=files->entries[static_cast<size_t>(i)];
            result.entries.push_back({Kind::Image,relative/file.name,file.name,0,0,i+1,file.modified,{},{}});
        }
        if (end<result.total) result.next=Cursor{result.generation,end,0,std::move(files),Kind::Image};
        return result;
    }

    Bytes Catalog::loadCover(Root const& root,Id gen,fs::path const& folder,Sort sort,std::stop_token stop) const
    {
        checkStop(stop);
        Connection db(database(),true);
        Id albumId{};
        {
            Statement current(db,R"sql(SELECT n.node_id,t.data FROM RootState r
                JOIN Node n ON (n.root_id,n.gen)=(r.root_id,r.active_gen)
                LEFT JOIN Cover c ON (c.root_id,c.gen,c.album_id,c.sort_mode)=(n.root_id,n.gen,n.node_id,?4)
                LEFT JOIN Thumbnail t ON (t.root_id,t.gen,t.image_id)=(c.root_id,c.gen,c.image_id)
                WHERE n.root_id=?1 AND n.gen=?2 AND n.relative_path=?3 AND n.kind=1)sql");
            current.bind(1,root.id); current.bind(2,gen); current.bind(3,folder.native()); current.bind(4,static_cast<int>(sort));
            if (!current.next()) return {};
            albumId=current.number(0);
            auto bytes=current.bytes(1);
            if (!bytes.empty()) return bytes;
        }
        requireRegistered(settings(stop),root);
        auto files=listSource(root.path/folder,stop);
        orderPhotos(files,sort);
        for (auto const& file : files)
        {
            checkStop(stop);
            auto relative=folder/file.name;
            Id imageId{};
            {
                Statement cached(db,"SELECT i.image_id FROM ImageEntry i JOIN Thumbnail t USING(root_id,gen,image_id)"
                                    " WHERE i.root_id=? AND i.gen=? AND i.relative_path=? AND i.mtime_utc=? AND i.bytes=?");
                cached.bind(1,root.id); cached.bind(2,gen); cached.bind(3,relative.native());
                cached.bind(4,file.modified); cached.bind(5,file.size);
                if (cached.next()) imageId=cached.number(0);
            }
            Bytes bytes;
            Size dimensions{};
            if (!imageId)
            {
                auto image=decodeCover(root.path/relative,stop);
                if (!image.bitmap) continue;
                dimensions=image.original;
                bytes=encodeThumbnail(image.bitmap,relative);
            }
            checkStop(stop);
            auto lockPath=m_data/L"settings.lock";
            std::optional<Transaction> publish;
            std::optional<FileLock> registration;
            db.check(sqlite3_busy_timeout(db.handle,0));
            auto deadline=std::chrono::steady_clock::now()+std::chrono::milliseconds(sql::busyTimeoutMs);
#ifdef ALBUM_DESKTOP_TESTS
            ++SourceCounters::coverWriteAttempts;
#endif
            for (;;)
            {
                // Take locks in the same order as root changes. A busy SQLite writer must
                // leave settings readable and let a cancelled thumbnail release its worker.
                checkStop(stop);
                registration.emplace(lockPath,stop);
                try { publish.emplace(db,true); break; }
                catch (sql::Error const& error)
                {
                    if (error.code!=SQLITE_BUSY || std::chrono::steady_clock::now()>=deadline) throw;
                }
                registration.reset();
                sqlite3_sleep(15);
            }
            checkStop(stop);
            requireRegistered(readSettings(m_data),root);
            Statement active(db,"SELECT 1 FROM RootState WHERE root_id=? AND active_gen=?");
            active.bind(1,root.id); active.bind(2,gen);
            if (!active.next()) return {};
            Statement winner(db,"SELECT t.data FROM Cover c JOIN Thumbnail t USING(root_id,gen,image_id)"
                                " WHERE c.root_id=? AND c.gen=? AND c.album_id=? AND c.sort_mode=?");
            winner.bind(1,root.id); winner.bind(2,gen); winner.bind(3,albumId); winner.bind(4,static_cast<int>(sort));
            if (winner.next()) return winner.bytes(0);
            if (imageId)
            {
                Statement thumb(db,"SELECT data FROM Thumbnail WHERE root_id=? AND gen=? AND image_id=?");
                thumb.bind(1,root.id); thumb.bind(2,gen); thumb.bind(3,imageId);
                if (!thumb.next()) throw hresult_error(E_FAIL,L"找不到相冊封面縮圖。");
                bytes=thumb.bytes(0);
            }
            else
            {
                Statement save(db,R"sql(INSERT INTO ImageEntry(root_id,gen,image_id,album_id,relative_path,name,mtime_utc,bytes,width,height,name_rank)
                    SELECT ?1,?2,coalesce(max(image_id),0)+1,?3,?4,?5,?6,?7,?8,?9,0 FROM ImageEntry WHERE root_id=?1 AND gen=?2
                    ON CONFLICT(root_id,gen,relative_path) DO UPDATE SET mtime_utc=excluded.mtime_utc,bytes=excluded.bytes,
                        width=excluded.width,height=excluded.height RETURNING image_id)sql");
                save.bind(1,root.id); save.bind(2,gen); save.bind(3,albumId); save.bind(4,relative.native());
                save.bind(5,file.name); save.bind(6,file.modified); save.bind(7,file.size);
                save.bind(8,Id(dimensions.width)); save.bind(9,Id(dimensions.height));
                if (!save.next()) throw hresult_error(E_FAIL,L"無法保存相冊封面。");
                imageId=save.number(0);
                Statement thumb(db,"INSERT INTO Thumbnail VALUES(?,?,?,?) ON CONFLICT(root_id,gen,image_id) DO UPDATE SET data=excluded.data");
                thumb.bind(1,root.id); thumb.bind(2,gen); thumb.bind(3,imageId); thumb.bind(4,bytes); thumb.run();
            }
            Statement cover(db,"INSERT INTO Cover VALUES(?,?,?,?,?)");
            cover.bind(1,root.id); cover.bind(2,gen); cover.bind(3,albumId);
            cover.bind(4,static_cast<int>(sort)); cover.bind(5,imageId); cover.run();
            checkStop(stop);
            publish->commit();
            return bytes;
        }
        return {};
    }

    Bytes Catalog::thumbnail(std::string const& root, Id gen, Id imageId) const
    {
        Connection db(database(),false);
        Statement thumb(db,"SELECT data FROM Thumbnail WHERE root_id=? AND gen=? AND image_id=?");
        thumb.bind(1,root); thumb.bind(2,gen); thumb.bind(3,imageId);
        return thumb.next() ? thumb.bytes(0) : Bytes{};
    }
}
