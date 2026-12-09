#include "Playback.h"
#include "CatalogOrder.h"
#include "Database.h"
#include <winrt/Windows.Foundation.h>
#include <algorithm>
#include <array>
#include <iostream>
#include <set>

using namespace album;
using namespace std::chrono_literals;
void require(bool,char const*);

namespace
{
    using Five=std::array<int,5>;
    constexpr std::array<Five,4> folders{{{10,4,3,2,1},{1,2,3,4,10},{10,2,4,3,1},{1,3,2,4,10}}};
    constexpr std::array<Five,4> photos{{{10,4,3,2,1},{1,2,3,4,10},{2,4,10,1,3},{3,1,4,10,2}}};
    fs::path image(int n) { return L"P"+std::to_wstring(n)+L".jpg"; }
    auto at(int ms) {return Playback::Clock::time_point{}+std::chrono::milliseconds(ms);}
    void tickShown(Playback& player,int ms) {player.shown(player.token(),at(ms));}
    Id scalar(fs::path const& path,char const* sql)
    {
        sql::Connection db(path,false); sql::Statement s(db,sql);
        require(s.next(),"missing scalar result"); return s.number(0);
    }
    std::vector<Row> allPages(Catalog const& lib,Root const& root,fs::path const& relative,Sort mode)
    {
        std::vector<Row> rows;
        std::optional<Cursor> cursor;
        do {
            auto page=lib.page(root.id,relative,cursor,2,2,mode);
            rows.insert(rows.end(),page.entries.begin(),page.entries.end()); cursor=page.next;
            require((!cursor || !page.entries.empty()) && Id(rows.size())<=page.total,"cursor repeated a page");
        } while (cursor);
        return rows;
    }
    void checkFolderPlan(fs::path const& dbPath,Sort mode)
    {
        sql::Connection db(dbPath,false);
        std::string query="EXPLAIN QUERY PLAN SELECT n.relative_path FROM Node n WHERE root_id=?1 AND gen=?2 AND parent_id=?3 AND kind=?8";
        query+=afterCursor(mode); query+=" ORDER BY "; query+=orderBy(mode); query+=" LIMIT 50";
        sql::Statement s(db,query.c_str());
        std::string plan;
        while(s.next()) plan+=winrt::to_string(s.wide(3));
        std::string expected="node_kind_";
        expected+=mode==Sort::DateAsc ? "date_asc" : mode==Sort::DateDesc ? "date_desc" : "name";
        require(plan.find(expected)!=plan.npos && plan.find("TEMP")==plan.npos,"unexpected list query plan");
        std::cout<<"  "<<plan<<"\n";
    }

    void timelines()
    {
        Playback p;
        for (size_t n=0;n<4;++n)
        {
            Playlist list; for(auto i:photos[n]) list.paths.push_back(image(i));
            list.current=std::find(list.paths.begin(),list.paths.end(),image(n<2?3:1))-list.paths.begin();
            for (int direction:{-1,1})
            {
                int keyTime=direction<0?1500:1900;
                auto first=p.start(list,2000); tickShown(p,0);
                p.move(direction); auto token=p.token();
                require(p.target()==list.paths[list.current+direction],"wrong adjacent file");
                tickShown(p,keyTime);
                require(!p.expired(first,at(2000)) && !p.expired(token,at(keyTime+1999)),"old or early deadline fired");
                require(p.expired(token,at(keyTime+2000)),"missed reset deadline");
                size_t next=list.current+direction+1;
                require(next==list.paths.size()?p.active() && p.holding():p.target()==list.paths[next],"wrong target after key dwell");
            }
        }
        std::cout<<"PASS T3-04/05 all eight left/right targets and old deadlines\n";
        Playlist list{{image(3),image(2),image(1)},0};
        for(int d:{500,2500,30000}) {
            auto first=p.start(list,d); tickShown(p,0);
            require(!p.expired(first,at(d-1)) && p.expired(first,at(d)) && p.target()==image(2),"duration endpoint");
        }
        for(size_t i:{0u,2u}) {
            list.current=i; auto old=p.start(list,500); tickShown(p,0);
            p.move(i==0?-1:1); auto boundary=p.token(); tickShown(p,400);
            require(p.target()==list.paths[i] && !p.expired(old,at(500)) && !p.expired(boundary,at(899)) && p.expired(boundary,at(900)),"boundary reset");
            require(i==0?p.target()==image(2):p.active() && p.holding() && !p.deadline(),"boundary end");
        }
        auto single=p.start({{image(3)},0},500); tickShown(p,0);
        require(p.expired(single,at(500)) && p.active() && p.holding() && !p.expired(single,at(1500)),"single image hold");
        require(!p.shown(p.token(),at(1700)) && !p.deadline(),"held image restarted without an arrow");
        p.move(1); tickShown(p,2000);
        require(!p.holding() && p.deadline()==at(2500),"boundary key did not resume a full dwell");
        p.stop();
        require(!p.active() && !p.holding() && !p.deadline(),"explicit exit did not clear held playback");
        std::cout<<"PASS T3-03/06 500, 2500 and 30000 ms, first/last keys, single and final hold\n";
        list.current=0;
        auto first=p.start(list,2000); tickShown(p,0); p.move(1); auto slow=p.token();
        require(!p.expired(first,at(2000)) && !p.deadline(),"load inherited a deadline");
        tickShown(p,2700);
        require(!p.expired(slow,at(3900)) && !p.expired(slow,at(4699)) && p.expired(slow,at(4700)),"slow target lost dwell");
        tickShown(p,7500); require(!p.expired(p.token(),at(9499)) && p.expired(p.token(),at(9500)),"slow automatic load lost dwell");
        p.start(list,2000); p.move(1); slow=p.token(); p.move(-1); p.shown(slow,at(200));
        require(p.target()==image(3) && !p.deadline(),"stale load accepted");
        p.move(1); p.failed(p.token()); require(p.target()==image(1),"missing image not skipped");
        p.failed(p.token()); require(p.active() && p.holding() && !p.deadline() && p.target()==image(3),"all missing must retain displayed image");
        p.start(list,500); p.move(1); auto bound=p.token();
        require(!p.targetIsDisplayed(),"pending target already on screen");
        p.displayed(bound);
        require(p.targetIsDisplayed() && !p.deadline(),"binding the bitmap started its clock before rendering");
        p.move(1); p.displayed(bound); p.failed(p.token());
        require(p.holding() && p.targetIsDisplayed() && p.target()==image(2),"hold lost the last bound bitmap");
        p.start(list,500); p.move(1); slow=p.token(); p.stop(); p.shown(slow,at(100));
        require(!p.deadline() && !p.expired(slow,at(700)),"stopped callback accepted");
        std::cout<<"PASS T3-08 delayed loads, fast opposite keys, missing successors, stale callbacks\n";
    }
}

static void mixedFormats(fs::path const& fixture, fs::path const& data)
{
    Catalog lib(data);
    lib.initialize(5);
    auto root=lib.add(fixture/L"F-FORMATS");
    require(lib.needsFormatScan(root.id),"empty root skipped first scan");
    auto opens=SourceCounters::originals.load(), full=SourceCounters::fullImages.load();
    auto gen=lib.rebuild(root);
    auto albums=lib.page(root.id,{});
    require(albums.total==5 && !lib.needsFormatScan(root.id) &&
            scalar(lib.database(),"SELECT count(*) FROM ImageEntry")==5 &&
            scalar(lib.database(),"SELECT count(*) FROM Thumbnail")==5 &&
            SourceCounters::originals==opens+9 && SourceCounters::fullImages==full,
            "format scan missed albums or read beyond five covers and four invalid candidates");
    for (auto const& row:albums.entries)
    {
        require(!row.cover.empty(),"missing single-format cover");
        if (row.name==L"Fallback") require(row.coverPath.filename()==L"P7.webp","broken cover fallback");
        if (row.name==L"svg-only" || row.name==L"gif-only" || row.name==L"webp-only")
            require(row.cover[0]==0x89,"new format cover should use PNG");
    }
    using Names=std::vector<fs::path>;
    Names asc{L"P1.SvG",L"P2.WeBp",L"P2-extra.JPG",L"P3.GiF",L"P4.jpeg",L"P5.BmP",L"P6.jpg",L"P6.png",L"P10.PNG"};
    Names dateAsc{L"P3.GiF",L"P6.jpg",L"P10.PNG",L"P2-extra.JPG",L"P5.BmP",L"P4.jpeg",L"P6.png",L"P1.SvG",L"P2.WeBp"};
    Names dateDesc{L"P2.WeBp",L"P1.SvG",L"P4.jpeg",L"P6.png",L"P5.BmP",L"P2-extra.JPG",L"P10.PNG",L"P6.jpg",L"P3.GiF"};
    std::array<Names,4> expected{Names(asc.rbegin(),asc.rend()),asc,dateAsc,dateDesc};
    for (int m=0;m<4;++m)
    {
        auto mode=static_cast<Sort>(m);
        auto const& names=expected[m];
        auto rows=allPages(lib,root,L"Mixed",mode);
        auto file=root.path/L"Mixed/P2.WeBp";
        auto list=lib.playlist(file,mode), direct=folderPlaylist(file,mode);
        require(rows.size()==names.size() && list.paths==direct.paths && list.paths.size()==names.size() &&
                list.paths.at(list.current)==file && list.current==direct.current,"mixed playlist/selection");
        for (size_t i=0;i<names.size();++i)
            require(rows[i].name==names[i].native() && list.paths[i].filename()==names[i],"mixed-format natural/date order");
        auto cover=lib.loadCover(root,gen,L"Mixed",mode);
        auto groups=allPages(lib,root,{},mode);
        require(!cover.empty() && std::any_of(groups.begin(),groups.end(),[&](auto const& row) {
            return row.name==L"Mixed" && row.cover==cover && row.coverPath.filename()==names.front();
        }),"mixed cover differs from playback order");
    }
    Catalog reopened(data);
    try { reopened.initialize(6,[]{throw std::runtime_error("abort format correction");}); }
    catch (std::runtime_error const& e) { require(std::string(e.what())=="abort format correction","unexpected correction failure"); }
    require(scalar(lib.database(),"PRAGMA user_version")==5 && !lib.needsFormatScan(root.id),
            "failed correction changed v5 scan marker");
    reopened.initialize();
    require(reopened.needsFormatScan(root.id) && reopened.generation(root.id)==gen && reopened.page(root.id,{}).total==5,
            "old cache must remain readable until the corrected covers are published");
    reopened.refreshFormats(root);
    auto corrected=reopened.generation(root.id);
    auto dirs=SourceCounters::directories.load();
    // A second window that queued the v5 upgrade before the first one finished.
    lib.refreshFormats(root);
    reopened.initialize();
    require(corrected!=gen && !reopened.needsFormatScan(root.id) && reopened.generation(root.id)==corrected &&
            SourceCounters::directories==dirs,"format refresh repeated after another publisher or restart");
    std::cout<<"PASS review v5 cover correction, rollback and queued second window skips a completed scan\n";
    std::cout<<"PASS T2-16 mixed formats, cover-only indexing, invalid candidates, four orders, paged and direct playlists\n";
}

void playbackTests(fs::path const& fixture)
{
    auto id=winrt::Windows::Foundation::GuidHelper::CreateNewGuid();
    auto data=fixture/(L"playback-"+std::wstring(winrt::to_hstring(id)));
    mixedFormats(fixture,data/L"formats");
    Catalog lib(data);
    auto config=lib.initialize(1);
    require(config.sort==Sort::NameDesc && config.durationMs==3000,"initial preferences");
    auto a=lib.add(fixture/L"F-LIB/甲"), b=lib.add(fixture/L"F-LIB/乙");
    lib.rebuild(a); lib.rebuild(b);
    auto foldersBefore=SourceCounters::directories.load(), filesBefore=SourceCounters::originals.load();
    bool rolledBack=false;
    try {lib.initialize(2,[]{throw std::runtime_error("injected migration failure");});}
    catch(std::runtime_error const& e) {rolledBack=std::string(e.what())=="injected migration failure";}
    require(rolledBack && scalar(lib.database(),"PRAGMA user_version")==1 && scalar(lib.database(),"SELECT count(*) FROM Cover")==6,"v1 rollback");
    require(lib.page(a.id,L"行程\\卷3").entries.front().name==L"P10.jpg","rollback lost v1 hot read");
    {
        sql::Connection damaged(lib.database(),true);
        damaged.exec("ALTER TABLE RootState RENAME COLUMN active_gen TO damaged_gen");
    }
    bool probeFailed=false;
    try { lib.initialize(); } catch (sql::Error const& error) { probeFailed=error.code==SQLITE_ERROR; }
    require(probeFailed && scalar(lib.database(),"PRAGMA user_version")==1 &&
            scalar(lib.database(),"SELECT count(*) FROM Cover")==6,"failed root-state probe committed migration");
    {
        sql::Connection repaired(lib.database(),true);
        repaired.exec("ALTER TABLE RootState RENAME COLUMN damaged_gen TO active_gen");
    }
    lib.initialize(2);
    require(scalar(lib.database(),"PRAGMA user_version")==2 && scalar(lib.database(),"SELECT count(*) FROM Cover")==24,"v2 backfill");
    rolledBack=false;
    try { lib.initialize(3,[]{throw std::runtime_error("v3 rollback");}); }
    catch(std::runtime_error const& e) { rolledBack=std::string(e.what())=="v3 rollback"; }
    require(rolledBack && scalar(lib.database(),"PRAGMA user_version")==2 &&
            scalar(lib.database(),"SELECT count(*) FROM ImageEntry")==10,"failed compact migration changed v2");
    lib.initialize(3);
    try { lib.initialize(4,[]{throw std::runtime_error("v4 rollback");}); }
    catch(std::runtime_error const& e) { require(std::string(e.what())=="v4 rollback","unexpected migration failure"); }
    require(scalar(lib.database(),"PRAGMA user_version")==3 && lib.page(a.id,{}).total==5,"failed grouping migration changed v3");
    lib.initialize(4);
    try { lib.initialize(5,[]{throw std::runtime_error("v5 rollback");}); }
    catch(std::runtime_error const& e) { require(std::string(e.what())=="v5 rollback","unexpected v5 migration failure"); }
    require(scalar(lib.database(),"PRAGMA user_version")==4 && lib.page(a.id,{}).total==5,"failed format migration changed v4");
    lib.initialize();
    require(scalar(lib.database(),"PRAGMA user_version")==Catalog::currentSchema && lib.needsFormatScan(a.id) && lib.needsFormatScan(b.id) &&
            scalar(lib.database(),"SELECT count(*) FROM ImageEntry")==scalar(lib.database(),"SELECT count(*) FROM (SELECT DISTINCT root_id,gen,image_id FROM Cover)") &&
            scalar(lib.database(),"SELECT count(*) FROM Thumbnail")==scalar(lib.database(),"SELECT count(*) FROM ImageEntry") &&
            lib.page(a.id,{}).total==5 && SourceCounters::directories==foldersBefore && SourceCounters::originals==filesBefore,
            "compact migration lost covers, retained other pictures or touched sources");
    fs::path relative=L"行程\\卷3"; auto folder=a.path/relative;
    for(int m=0;m<4;++m)
    {
        auto mode=static_cast<Sort>(m); lib.setSort(mode);
        auto groups=allPages(lib,a,L"行程",mode),entries=allPages(lib,a,relative,mode);
        auto list=lib.playlist(folder/L"P3.jpg",mode);
        require(entries.size()==5 && groups.size()==5 && list.paths.size()==5 && list.paths[list.current].filename()==image(3),"paged sizes");
        for(size_t i=0;i<5;++i)
        {
            require(groups[i].name==L"卷"+std::to_wstring(folders[m][i]),"directory modification time/order");
            require(entries[i].name==image(photos[m][i]) && list.paths[i].filename()==entries[i].name,"photo order");
            if (groups[i].name==L"卷3") require(groups[i].coverPath==entries.front().relative && !groups[i].cover.empty(),"mode cover");
        }
        checkFolderPlan(lib.database(),mode);
    }
    require(foldersBefore+4==SourceCounters::directories && filesBefore==SourceCounters::originals,"album snapshot reused across paging and playback");
    auto old=lib.generation(b.id);
    std::stop_source interrupted;
    try { lib.rebuild(b,interrupted.get_token(),[&]{interrupted.request_stop();}); }
    catch(winrt::hresult_canceled const&) {}
    require(lib.needsFormatScan(b.id) && lib.generation(b.id)==old,"failed scan discarded old index or suppressed retry");
    lib.rebuild(b);
    require(!lib.needsFormatScan(b.id) && lib.needsFormatScan(a.id),"format upgrade marker must be per root");
    std::cout<<"PASS T2-17 v5 migration rollback, offline covers, interrupted refresh and per-root publication\n";
    lib.setSort(Sort::DateAsc);
    for (int ms=500;ms<=30000;ms+=500) { lib.setDuration(ms); require(lib.settings().durationMs==ms,"duration persistence"); }
    std::stop_source superseded;
    superseded.request_stop();
    bool discarded=false;
    try { lib.setDuration(500,superseded.get_token()); } catch (winrt::hresult_canceled const&) { discarded=true; }
    require(discarded && lib.settings().durationMs==30000,"superseded duration overwrote the confirmed value");
    auto reopened=Catalog(data).initialize();
    require(reopened.sort==Sort::DateAsc && reopened.durationMs==30000 && reopened.roots[0].id==a.id && reopened.roots[1].id==b.id,"reopened preferences");
    std::cout<<"PASS T3-01/09 four orders and covers, upgrade rollback and v6 migration without source reads\n";
    auto outside=lib.playlist(fixture/L"庫外/Outside2.png",Sort::NameDesc);
    require(outside.paths.at(outside.current+1).filename()==L"Outside1.png","direct-open outside fallback");
    auto mixed=lib.playlist(folder/L"p3.JPG",Sort::NameDesc);
    require(mixed.paths[mixed.current].filename()==image(3),"Windows case insensitive path");
    auto copy=data/L"source/album";
    fs::create_directories(copy.parent_path());
    fs::copy(folder,copy,fs::copy_options::recursive);
    auto parent=lib.add(copy.parent_path()),overlap=lib.add(copy);
    lib.rebuild(parent); lib.rebuild(overlap);
    auto held=lib.playlist(copy/image(10),Sort::NameDesc);
    auto previous=lib.generation(parent.id);
    fs::copy_file(copy/image(4),copy/image(5));
    auto fresh=lib.playlist(copy/image(5),Sort::NameDesc);
    require(fresh.paths.size()==6 && fresh.paths.at(fresh.current+1).filename()==image(4) && lib.generation(parent.id)==previous && lib.settings().roots.size()==4,"unindexed photo fallback");
    lib.rebuild(parent);
    require(held.paths.size()==5 && lib.playlist(copy/image(10),Sort::NameDesc).paths.size()==5 && lib.playlist(copy/image(10),Sort::NameDesc,parent.id).paths.size()==6,"deepest root or immutable snapshot");
    lib.remove(overlap.id);
    require(lib.playlist(copy/image(10),Sort::NameDesc).paths.size()==6,"fresh playlist after refresh");
    std::cout<<"PASS T3-02 direct file, overlap, offline snapshot, not-yet-indexed sibling, refreshed snapshot\n";
    timelines();
}
