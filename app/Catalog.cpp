#include "Catalog.h"
#include "CatalogOrder.h"
#include "Database.h"
#include "FileLock.h"
#include "ImageLoader.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <algorithm>
#include <limits>
#include <memory>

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
            if (current>2) throw hresult_error(E_FAIL,L"索引版本較新，請更新應用程式。");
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
                if (current==1) upgradeLock.emplace(path.parent_path()/L"scan.lock");
                db.exec("PRAGMA journal_mode=WAL");
                migration.emplace(db,true);
                current=version(db);
                if (current==0) db.exec(schema);
                if (current<2 && wanted==2)
                {
                    db.exec("CREATE INDEX node_date_asc ON Node(root_id,gen,parent_id,mtime_utc ASC,name_rank ASC);"
                            "CREATE INDEX node_date_desc ON Node(root_id,gen,parent_id,mtime_utc DESC,name_rank ASC);"
                            "CREATE INDEX image_date_asc ON ImageEntry(root_id,gen,album_id,mtime_utc ASC,name_rank ASC);"
                            "CREATE INDEX image_date_desc ON ImageEntry(root_id,gen,album_id,mtime_utc DESC,name_rank ASC);");
                    addCovers(db);
                    if (beforeCommit) beforeCommit();
                    db.exec("PRAGMA user_version=2");
                }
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
            auto extension = name.extension().native();
            bool png = CompareStringOrdinal(extension.c_str(),-1,L".png",-1,TRUE)==CSTR_EQUAL;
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

        struct Frame
        {
            fs::path relative;
            Id id{}, images{}, cover{};
            bool hasChildren{};
            std::vector<SourceEntry> entries;
            size_t position{};
        };

        class Scanner
        {
        public:
            Scanner(Connection const& db, Root const& root, Id gen, std::stop_token stop)
              : m_db(db),m_root(root),m_gen(gen),m_stop(stop),
                node(db,"INSERT INTO Node(root_id,gen,node_id,parent_id,relative_path,name,mtime_utc,name_rank) VALUES(?,?,?,?,?,?,?,?)"),
                photo(db,"INSERT INTO ImageEntry VALUES(?,?,?,?,?,?,?,?,?,?,?)"),
                thumb(db,"INSERT INTO Thumbnail VALUES(?,?,?,?)"),
                cover(db,"INSERT INTO Cover VALUES(?,?,?,0,?)"),
                finish(db,"UPDATE Node SET kind=?,image_count=? WHERE root_id=? AND gen=? AND node_id=?"),
                prune(db,"DELETE FROM Node WHERE root_id=? AND gen=? AND node_id=?") {}

            void scan()
            {
                auto batch = std::make_unique<Transaction>(m_db,true);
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
                        bool keep = current.images || current.hasChildren || frames.size()==1;
                        if (keep)
                        {
                            finish.bind(1,current.images ? 1 : 0); finish.bind(2,current.images);
                            keys(finish,3); finish.bind(5,current.id); finish.run();
                            if (current.images) { keys(cover); cover.bind(3,current.id); cover.bind(4,current.cover); cover.run(); }
                        }
                        else { keys(prune); prune.bind(3,current.id); prune.run(); }
                        frames.pop_back();
                        if (!frames.empty() && keep) frames.back().hasChildren = true;
                    }
                    if (++work % 50 == 0) { batch->commit(); batch = std::make_unique<Transaction>(m_db,true); }
                }
                batch->commit();
            }
        private:
            void keys(Statement& s,int start=1) { s.bind(start,m_root.id); s.bind(start+1,m_gen); }
            void push(fs::path relative,Id parent,std::wstring const& name,Id modified,Id rank)
            {
                Id id = ++nextNode;
                keys(node); node.bind(3,id);
                if (parent) node.bind(4,parent); else node.null(4);
                node.bind(5,relative.native()); node.bind(6,name); node.bind(7,modified); node.bind(8,rank); node.run();
                auto entries = listSource(m_root.path/relative);
                frames.push_back({std::move(relative),id,0,0,false,std::move(entries),0});
            }
            void addImage(Frame& frame,fs::path const& path,SourceEntry const& entry,Id rank)
            {
                DecodedPhoto image;
                try { image = decodePhoto(m_root.path/path,{256,256},m_stop); }
                catch (hresult_error const& error) { if (invalidImage(error.code())) return; throw; }
                auto bytes = encodeThumbnail(image.bitmap,path);
                auto id = ++nextImage;
                keys(photo); photo.bind(3,id); photo.bind(4,frame.id); photo.bind(5,path.native()); photo.bind(6,entry.name);
                photo.bind(7,entry.modified); photo.bind(8,entry.size); photo.bind(9,Id(image.original.width));
                photo.bind(10,Id(image.original.height)); photo.bind(11,rank); photo.run();
                keys(thumb); thumb.bind(3,id); thumb.bind(4,bytes); thumb.run();
                ++frame.images;
                frame.cover = id;
            }
            Connection const& m_db;
            Root const& m_root;
            Id m_gen, nextNode{}, nextImage{};
            std::stop_token m_stop;
            Statement node,photo,thumb,cover,finish,prune;
            std::vector<Frame> frames;
        };

        Id build(fs::path const& data,fs::path const& dbPath,Root const& root,std::stop_token stop,
                 std::function<void()> const& beforePublish)
        {
            checkStop(stop);
            Connection db(dbPath,true);
            Id gen;
            {
                FileLock settingsLock(data/L"settings.lock");
                requireRegistered(readSettings(data),root);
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
                Scanner(db,root,gen,stop).scan();
                if (beforePublish) beforePublish();
                FileLock settingsLock(data/L"settings.lock");
                requireRegistered(readSettings(data),root);
                checkStop(stop);
                Transaction tx(db,true);
                Statement invalid(db,R"sql(SELECT 1 FROM Node n WHERE n.root_id=? AND n.gen=? AND n.kind=1 AND
                    (n.image_count!=(SELECT count(*) FROM ImageEntry i WHERE i.root_id=n.root_id AND i.gen=n.gen AND i.album_id=n.node_id)
                     OR (SELECT image_id FROM Cover c WHERE c.root_id=n.root_id AND c.gen=n.gen AND c.album_id=n.node_id AND c.sort_mode=0)
                     IS NOT (SELECT image_id FROM ImageEntry i WHERE i.root_id=n.root_id AND i.gen=n.gen AND i.album_id=n.node_id ORDER BY name_rank DESC LIMIT 1)) LIMIT 1)sql");
                invalid.bind(1,root.id); invalid.bind(2,gen);
                if (invalid.next()) throw hresult_error(E_FAIL,L"索引圖片數或封面不一致。");
                if (version(db)==2) addCovers(db,&root.id,gen);
                Statement publish(db,"UPDATE RootState SET active_gen=?,last_success=unixepoch() WHERE root_id=?");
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

    Settings Catalog::settings() const
    {
        FileLock lock(m_data/L"settings.lock");
        return readSettings(m_data);
    }

    Settings Catalog::initialize(int schemaVersion,std::function<void()> const& beforeCommit) const
    {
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

    Id Catalog::rebuild(Root const& root,std::stop_token stop,std::function<void()> const& beforePublish) const
    {
        FileLock writer(m_data/L"scan.lock");
        return build(m_data,database(),root,stop,beforePublish);
    }

    Page Catalog::page(std::string const& root,fs::path const& relative,std::optional<Cursor> after,
                       int folderLimit,int imageLimit,Sort sort) const
    {
        Connection db(database(),false);
        Transaction read(db,false);
        Page result;
        Statement state(db,"SELECT active_gen,last_success FROM RootState WHERE root_id=?");
        state.bind(1,root);
        if (!state.next() || !(result.generation=state.number(0))) return result;
        result.lastSuccess=state.number(1);
        if (after && after->generation!=result.generation) { after.reset(); result.restarted=true; }
        Statement node(db,"SELECT node_id,kind FROM Node WHERE root_id=? AND gen=? AND relative_path=?");
        node.bind(1,root); node.bind(2,result.generation); node.bind(3,relative.native());
        if (!node.next()) return result;
        result.found=true;
        result.album=node.number(1)!=0;
        int limit = std::clamp(result.album ? imageLimit : folderLimit,1,256);
        std::string query=result.album ?
            "SELECT 2,n.relative_path,n.name,0,n.image_id,n.name_rank,n.mtime_utc,NULL FROM ImageEntry n WHERE n.root_id=?1 AND n.gen=?2 AND n.album_id=?3"
            : R"sql(SELECT n.kind,n.relative_path,n.name,n.image_count,c.image_id,n.name_rank,n.mtime_utc,t.data
               FROM Node n LEFT JOIN Cover c ON (c.root_id,c.gen,c.album_id,c.sort_mode)=(n.root_id,n.gen,n.node_id,?6)
               LEFT JOIN Thumbnail t ON (t.root_id,t.gen,t.image_id)=(c.root_id,c.gen,c.image_id)
               WHERE n.root_id=?1 AND n.gen=?2 AND n.parent_id=?3)sql";
        if (after) query+=afterCursor(sort);
        query+=" ORDER BY "; query+=orderBy(sort); query+=" LIMIT ?5";
        Statement list(db,query.c_str());
        list.bind(1,root); list.bind(2,result.generation); list.bind(3,node.number(0));
        list.bind(5,limit+1);
        if (!result.album) list.bind(6,static_cast<int>(sort));
        if (after)
        {
            list.bind(4,after->rank);
            if (sort==Sort::DateAsc || sort==Sort::DateDesc) list.bind(7,after->modified);
        }
        while (list.next())
        {
            if (int(result.entries.size())==limit)
            {
                auto const& last=result.entries.back(); result.next=Cursor{result.generation,last.rank,last.modified}; break;
            }
            result.entries.push_back({Kind(list.number(0)),list.wide(1),list.wide(2),list.number(3),
                                      list.number(4),list.number(5),list.number(6),list.bytes(7)});
        }
        return result;
    }

    Bytes Catalog::thumbnail(std::string const& root, Id gen, Id imageId) const
    {
        Connection db(database(),false);
        Statement thumb(db,"SELECT data FROM Thumbnail WHERE root_id=? AND gen=? AND image_id=?");
        thumb.bind(1,root); thumb.bind(2,gen); thumb.bind(3,imageId);
        return thumb.next() ? thumb.bytes(0) : Bytes{};
    }
}
