#include "Catalog.h"
#include "Database.h"
#include "ImageLoader.h"
#include <winrt/Windows.Foundation.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace album;
void require(bool,char const*);
void recoveryTests(Catalog const& lib,fs::path const& data,Root const& a,Root const& b);

static Id countRows(Catalog const& lib,char const* query)
{
    sql::Connection db(lib.database(),false);
    sql::Statement count(db,query);
    require(count.next(),"missing SQL count");
    return count.number(0);
}

static void lazyCoverTests(fs::path const& fixture)
{
    auto data=fixture/L"lazy-data", source=fixture/L"lazy-source", folder=source/L"nested"/L"album";
    fs::create_directories(folder);
    for (int i=1;i<=80;++i) fs::copy_file(fixture/L"F-VIEW/Alpha.png",folder/(std::to_wstring(i)+L".png"));
    std::ofstream(folder/L"0.png")<<"invalid image";
    Catalog lib(data); lib.initialize();
    auto root=lib.add(source);
    auto opens=SourceCounters::originals.load();
    auto gen=lib.rebuild(root);
    require(SourceCounters::originals==opens+1 && countRows(lib,"SELECT count(*) FROM ImageEntry")==1 &&
            countRows(lib,"SELECT count(*) FROM Thumbnail")==1,"import decoded or indexed non-cover images");
    auto dirs=SourceCounters::directories.load();
    auto group=lib.page(root.id,L"nested");
    require(lib.page(root.id,{}).total==1 && group.total==1 && group.entries.at(0).coverPath.filename()==L"80.png" &&
            !group.entries[0].cover.empty() && SourceCounters::directories==dirs,"hot hierarchy or cover");
    auto album=fs::path(L"nested")/L"album";
    auto first=lib.page(root.id,album,{},12,10);
    auto second=lib.page(root.id,album,first.next,12,10);
    require(first.total==81 && first.entries.front().name==L"80.png" && second.entries.front().name==L"70.png" &&
            SourceCounters::directories==dirs+1 && SourceCounters::originals==opens+1,"album metadata was decoded or enumerated per page");
    require(countRows(lib,"SELECT count(*) FROM ImageEntry")==1,"browsing persisted individual photos");
    auto alt=lib.page(root.id,L"nested",{},12,50,Sort::NameAsc);
    require(alt.entries[0].cover.empty(),"unused cover was eagerly materialised");
    auto bytes=lib.loadCover(root,gen,album,Sort::NameAsc);
    auto cached=lib.page(root.id,L"nested",{},12,50,Sort::NameAsc);
    require(!bytes.empty() && cached.entries[0].cover==bytes && cached.entries[0].coverPath.filename()==L"1.png" &&
            SourceCounters::originals==opens+3 && countRows(lib,"SELECT count(*) FROM ImageEntry")==2,"lazy fallback or retained non-covers");
    auto beforeCacheHit=SourceCounters::directories.load();
    require(lib.loadCover(root,gen,album,Sort::NameAsc)==bytes && SourceCounters::directories==beforeCacheHit,
            "reading a materialised cover enumerated the source again");
    std::stop_source canceled; canceled.request_stop();
    bool aborted=false;
    try { lib.page(root.id,album,{},12,10,Sort::DateAsc,canceled.get_token()); } catch(winrt::hresult_canceled const&) { aborted=true; }
    require(aborted && SourceCounters::originals==opens+3,"canceled album navigation opened an image");
    lib.setSort(Sort::NameAsc);
    lib.rebuild(root);
    auto afterRefresh=SourceCounters::directories.load();
    require(lib.page(root.id,L"nested",{},12,50,Sort::NameAsc).entries.front().coverPath.filename()==L"1.png" &&
            countRows(lib,"SELECT count(*) FROM ImageEntry")==1 && countRows(lib,"SELECT count(*) FROM Cover")==1 &&
            lib.loadCover(root,gen,album,Sort::DateAsc).empty() && SourceCounters::directories==afterRefresh,
            "refresh retained obsolete covers or allowed a stale thumbnail request to read the source");
    std::cout<<"PASS cover-only import, subtree count, one album listing, cold sort, corrupt first cover and cancellation\n";
}

static void reviewLazyReads(fs::path const& fixture)
{
    auto source=fixture/L"review-source", book=source/L"book", other=source/L"other";
    auto covers=fs::path(L"covers")/L"set";
    auto coverDir=source/covers, picture=fixture/L"F-VIEW/Alpha.png";
    fs::create_directories(book);
    fs::create_directories(other);
    fs::create_directories(coverDir);
    for (auto name : {L"1.png",L"2.png",L"3.png"}) fs::copy_file(picture,book/name);
    fs::copy_file(picture,other/L"only.png");
    fs::copy_file(picture,coverDir/L"1.png");
    fs::copy_file(picture,coverDir/L"2.png");
    auto referenceTime=fs::last_write_time(coverDir/L"1.png");
    Catalog lib(fixture/L"review-data");
    lib.initialize();
    auto root=lib.add(source);
    auto gen=lib.rebuild(root);
    bool passed=true;
    auto observe=[&](bool ok,char const* label) {
        std::cout<<"  "<<(ok ? "ok " : "FAIL ")<<label<<"\n";
        passed=passed && ok;
    };

    auto first=lib.page(root.id,L"book",{},12,1);
    require(first.next && first.entries.at(0).name==L"3.png","review fixture first page");
    lib.page(root.id,L"other");
    fs::copy_file(picture,book/L"4.png");
    auto dirs=SourceCounters::directories.load();
    auto next=lib.page(root.id,L"book",first.next,12,1);
    observe(next.entries.at(0).name==L"2.png" && next.total==3 && SourceCounters::directories==dirs,
            "resume the same album page after another album evicted the cache");
    auto wrongAlbum=lib.page(root.id,L"other",first.next,12,1);
    observe(wrongAlbum.restarted && wrongAlbum.entries.size()==1,"restart an offset from a different album");
    auto ascending=lib.page(root.id,L"book",first.next,12,1,Sort::NameAsc);
    observe(ascending.restarted && ascending.entries.at(0).name==L"1.png","restart an offset from a different sort");
    std::stop_source canceled;
    canceled.request_stop();
    bool stopped=false;
    try { lib.page(root.id,L"book",{},12,1,Sort::NameAsc,canceled.get_token()); }
    catch (winrt::hresult_canceled const&) { stopped=true; }
    observe(stopped,"cancel a cached album read");

    auto cover=[&](Sort mode) { return lib.page(root.id,L"covers",{},12,50,mode).entries.at(0); };
    auto original=cover(Sort::NameDesc);
    auto sameCoverOpens=SourceCounters::originals.load();
    auto reused=lib.loadCover(root,gen,L"other",Sort::NameAsc);
    observe(!reused.empty() && SourceCounters::originals==sameCoverOpens,"reuse an unchanged cover across sorts without reopening it");
    fs::copy_file(fixture/L"F-LIB/甲/行程/卷1/Only.png",coverDir/L"2.png",fs::copy_options::overwrite_existing);
    fs::last_write_time(coverDir/L"2.png",referenceTime-std::chrono::hours(1));
    auto opens=SourceCounters::originals.load();
    auto replacement=lib.loadCover(root,gen,covers,Sort::DateAsc);
    observe(!replacement.empty() && replacement!=original.cover && cover(Sort::DateAsc).cover==replacement &&
            cover(Sort::NameDesc).cover==replacement &&
            cover(Sort::DateAsc).coverPath==original.coverPath && SourceCounters::originals==opens+1,
            "decode and persist a changed cover file when a new sort selects it");
    std::ofstream(coverDir/L"2.png",std::ios::binary|std::ios::trunc)<<"broken";
    fs::last_write_time(coverDir/L"2.png",referenceTime+std::chrono::hours(1));
    lib.loadCover(root,gen,covers,Sort::DateDesc);
    observe(cover(Sort::DateDesc).coverPath==covers/L"1.png","skip a formerly valid cover that is now corrupt");

    auto moved=fixture/L"review-moved";
    fs::rename(source,moved);
    auto relocated=lib.add(moved);
    require(relocated.id==root.id,"review root identity changed on rename");
    fs::create_directories(book);
    fs::copy_file(picture,book/L"old-location.png");
    dirs=SourceCounters::directories.load();
    bool stale=false;
    try { lib.loadCover(root,gen,L"book",Sort::NameAsc); }
    catch (winrt::hresult_canceled const&) { stale=true; }
    observe(stale && SourceCounters::directories==dirs,"discard a cold cover request for a relocated root before source I/O");
    auto movedPage=lib.page(relocated.id,L"book",first.next,12,1);
    observe(movedPage.restarted && movedPage.entries.at(0).name==L"4.png","restart a retained page after its root changes location");
    require(passed,"lazy catalog review regression");
    std::cout<<"PASS album page snapshots, changed and corrupt covers, and relocated roots\n";
}

void catalogTests(fs::path const& input)
{
    auto run = winrt::Windows::Foundation::GuidHelper::CreateNewGuid();
    auto fixture = input / (L"catalog-test-" + std::wstring(winrt::to_hstring(run)));
    require(fs::create_directory(fixture),"unique test directory");
    fs::copy(input/L"F-LIB",fixture/L"F-LIB",fs::copy_options::recursive | fs::copy_options::skip_symlinks);
    fs::create_directory(fixture/L"F-VIEW");
    fs::copy_file(input/L"F-VIEW/Alpha.png",fixture/L"F-VIEW/Alpha.png");
    Catalog lib(fixture/L"catalog");
    require(lib.initialize().roots.empty(),"initial roots");
    auto a=lib.add(fixture/L"F-LIB/甲"), b=lib.add(fixture/L"F-LIB/乙");
    require(lib.add(a.path/L".").id==a.id,"duplicate root");
    lib.rebuild(a); auto gb=lib.rebuild(b);
    auto config=Catalog(fixture/L"catalog").initialize();
    require(config.roots.size()==2 && config.roots[0].id==a.id && config.roots[1].id==b.id,"root persistence/order");
    std::cout<<"PASS T2-01 two persisted roots, stable identity\n";

    auto top=lib.page(a.id,{}), groups=lib.page(a.id,L"行程"), images=lib.page(a.id,L"行程\\卷3");
    require(top.entries.size()==1 && top.entries[0].kind==Kind::Group && top.entries[0].cover.empty(),"pruning");
    require(groups.entries.size()==5 && images.entries.size()==5 && lib.page(b.id,L"行程").entries.size()==1,"album count");
    Id count{}; for (auto const& row:groups.entries) count+=row.count;
    require(count==9 && lib.page(b.id,L"行程\\卷3").entries.size()==1,"image count");
    auto emptyDir=fixture/L"empty"; fs::create_directory(emptyDir);
    auto empty=lib.add(emptyDir); lib.rebuild(empty);
    require(lib.page(empty.id,{}).found && lib.page(empty.id,{}).entries.empty(),"empty root");
    auto deep=a.path/L"外拍/冬/第二日/卷3";
    fs::create_directories(deep); fs::copy_file(fixture/L"F-VIEW/Alpha.png",deep/L"Only.png"); lib.rebuild(a);
    require(lib.page(a.id,L"外拍\\冬\\第二日\\卷3").entries.size()==1,"deep branch");
    std::cout<<"PASS T2-02 original tree, empty root and deep names; A=5/9 B=1/1\n";

    auto folder=a.path/L"行程/卷3";
    auto nested=lib.add(folder); lib.rebuild(nested);
    require(nested.name==L"卷3" && lib.page(nested.id,{}).entries.size()==5,"root itself is album");
    require(images.entries[2].relative==lib.page(b.id,L"行程\\卷3").entries.front().relative,"same indexed name across roots");
    lib.remove(nested.id);
    require(lib.generation(b.id)==gb && lib.page(a.id,L"行程\\卷3").entries.size()==5,"remove overlap");
    std::cout<<"PASS T2-03 independent overlapping roots and album lookup\n";

    std::vector<std::wstring> expected{L"P10.jpg",L"P4.jpg",L"P3.jpg",L"P2.jpg",L"P1.jpg"};
    std::vector<std::wstring> groupNames{L"卷10",L"卷4",L"卷3",L"卷2",L"卷1"};
    for (size_t i=0;i<expected.size();++i) require(images.entries[i].name==expected[i]&&groups.entries[i].name==groupNames[i],"natural order");
    require(groups.entries[2].coverPath==images.entries.front().relative&&!groups.entries[2].cover.empty(),"cached cover");
    require(nameLess(L"P02.jpg",L"P2.jpg") && nameLess(L"A2",L"A1000000000000000000000000000000"),"numeric tie/large digit run");
    fs::copy_file(folder/L"P2.jpg",folder/L"P02.jpg");
    auto inner=a.path/L"行程/卷5/冬"; fs::create_directories(inner); fs::copy_file(fixture/L"F-VIEW/Alpha.png",inner/L"Only.png"); lib.rebuild(a);
    auto changed=lib.page(a.id,L"行程"), tied=lib.page(a.id,L"行程\\卷3");
    require(changed.entries[1].name==L"卷5" && changed.entries[1].kind==Kind::Group && tied.entries[3].name==L"P2.jpg" && tied.entries[4].name==L"P02.jpg","mixed siblings and ties");
    fs::remove(folder/L"P02.jpg");
    std::cout<<"PASS T2-04 default descending natural rank and cache-only cover\n";

    auto first=lib.page(a.id,L"行程\\卷3",{},12,2), second=lib.page(a.id,L"行程\\卷3",first.next,12,2);
    require(first.next && second.entries.size()==2 && second.entries.front().name==L"P3.jpg","keyset page");
    fs::copy_file(folder/L"P1.jpg",folder/L"P20.jpg"); fs::remove(folder/L"P10.jpg"); fs::rename(folder/L"P2.jpg",folder/L"P12.jpg");
    auto previous=lib.generation(a.id);
    bool injected=false;
    try { lib.rebuild(a,{},[&]{
        require(lib.page(a.id,L"行程\\卷3").entries.front().name==L"P10.jpg","partial generation visible");
        injected=true; throw std::runtime_error("abort at publish");
    }); } catch(std::runtime_error const& e) { if(std::string(e.what())!="abort at publish") throw; }
    require(injected && lib.generation(a.id)==previous && lib.generation(b.id)==gb,"failed generation published");
    lib.rebuild(a);
    auto updated=lib.page(a.id,L"行程\\卷3",first.next,12,2);
    require(updated.restarted && updated.entries[0].name==L"P20.jpg" && updated.entries[1].name==L"P12.jpg","refresh and restart stale cursor");
    auto after=lib.page(a.id,L"行程"); auto album=std::find_if(after.entries.begin(),after.entries.end(),[](auto const& r){return r.name==L"卷3";});
    require(album!=after.entries.end() && album->coverPath==updated.entries[0].relative,"updated cover");
    for(auto const& item:fs::directory_iterator(folder)) if(item.is_regular_file()) fs::remove(item.path());
    lib.rebuild(a); require(!lib.page(a.id,L"行程\\卷3").found,"empty album not pruned");
    std::cout<<"PASS T2-06 rename/add/remove, cover replacement and empty album pruning\n";

    auto offline=fixture/L"offline-source"; previous=lib.generation(a.id); fs::rename(a.path,offline);
    bool failed=false; try { lib.rebuild(a); } catch(winrt::hresult_error const&) {failed=true;}
    fs::rename(offline,a.path);
    require(failed && lib.generation(a.id)==previous && lib.generation(b.id)==gb,"offline recovery");
    std::stop_source stop; stop.request_stop();
    try {lib.rebuild(a,stop.get_token());} catch(winrt::hresult_canceled const&){}
    require(lib.generation(a.id)==previous,"cancel");
    std::cout<<"PASS T2-07 staged abort, offline root and cancellation preserve previous generation\n";

    auto stale=lib.add(folder); lib.rebuild(stale); Root replacement;
    try { lib.rebuild(stale,{},[&]{lib.remove(stale.id);replacement=lib.add(folder);}); } catch(winrt::hresult_canceled const&){}
    require(!replacement.id.empty() && replacement.id!=stale.id && lib.generation(stale.id)==0,"stale registration published");
    lib.rebuild(replacement);
    std::cout<<"PASS T2-08 stale writer discarded after remove/re-add\n";
    recoveryTests(lib,fixture/L"catalog",a,b);

    auto settings=lib.settings();
    { std::ofstream corrupt(lib.database(),std::ios::binary|std::ios::trunc); corrupt<<"damaged test database"; }
    require(lib.initialize().roots.size()==settings.roots.size() && lib.generation(b.id)>0 && lib.page(b.id,L"行程\\卷3").entries.size()==1,"corrupt database recovery");
    std::cout<<"PASS T2-09 corrupt database reconstructed from saved roots\n";
    lazyCoverTests(fixture);
    reviewLazyReads(fixture);
}

int buildPerformanceCatalog(fs::path const& data,fs::path const& source,int version)
{
    Catalog lib(data); lib.initialize(version); auto root=lib.add(source);
    auto start=std::chrono::steady_clock::now();
    auto gen=lib.rebuild(root);
    std::cout<<"Published gen="<<gen<<" in "<<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()
             <<" s; original opens="<<SourceCounters::originals<<" directories="<<SourceCounters::directories<<" db bytes="<<fs::file_size(lib.database())<<"\n";
    return 0;
}

int reportPlans(fs::path const& path)
{
    sql::Connection db(path,false);
    sql::Statement schema(db,"PRAGMA user_version"); schema.next();
    std::cout << "SQLite " << sqlite3_libversion() << "\n";
    for (auto query : {
        "SELECT n.relative_path,t.data FROM Node n LEFT JOIN Cover c ON (c.root_id,c.gen,c.album_id,c.sort_mode)=(n.root_id,n.gen,n.node_id,0) LEFT JOIN Thumbnail t ON (t.root_id,t.gen,t.image_id)=(c.root_id,c.gen,c.image_id) WHERE n.root_id=? AND n.gen=? AND n.parent_id=? AND n.name_rank<? ORDER BY n.name_rank DESC LIMIT 13",
        schema.number(0)>=3 ? "SELECT node_id,kind,album_count FROM Node WHERE root_id=? AND gen=? AND relative_path=?"
                            : "SELECT relative_path FROM ImageEntry WHERE root_id=? AND gen=? AND album_id=? AND name_rank<? ORDER BY name_rank DESC LIMIT 51",
        "SELECT data FROM Thumbnail WHERE root_id=? AND gen=? AND image_id=?" })
    {
        std::string explain = std::string("EXPLAIN QUERY PLAN ") + query;
        sql::Statement stmt(db,explain.c_str());
        std::cout << query << '\n';
        while (stmt.next()) std::cout << "  " << winrt::to_string(stmt.wide(3)) << '\n';
    }
    return 0;
}
