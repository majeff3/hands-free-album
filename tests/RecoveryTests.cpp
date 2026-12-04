#include "Catalog.h"
#include "Database.h"
#include "FileLock.h"
#include "ImageLoader.h"
#include <windows.h>
#include <sddl.h>
#include <winioctl.h>
#include <winrt/Windows.Foundation.h>
#include <iostream>
#include <future>

using namespace album;
void require(bool,char const*);

int crashBeforePublish(fs::path const& data,std::wstring_view id)
{
    Catalog lib(data);
    for (auto const& root:lib.settings().roots)
        if (winrt::to_hstring(root.id)==id)
            lib.rebuild(root,{},[]{ ExitProcess(86); });
    return 2;
}

namespace
{
    void verifyConcurrentOpen(Catalog const& lib,fs::path const& data,Root const& root)
    {
        auto published=lib.generation(root.id);
        std::future<Id> reader;
        std::future_status status;
        {
            FileLock scan(data/L"scan.lock");
            sql::Connection writer(lib.database(),true);
            sql::Transaction batch(writer,true);
            reader=std::async(std::launch::async,[&] {
                winrt::init_apartment();
                struct LeaveApartment { ~LeaveApartment() { winrt::uninit_apartment(); } } apartment;
                Catalog reopened(data);
                reopened.initialize();
                auto page=reopened.page(root.id,{});
                return page.found && !page.entries.empty() ? page.generation : 0;
            });
            status=reader.wait_for(std::chrono::seconds(3));
        }
        auto observed=reader.get();
        require(status==std::future_status::ready && observed==published,
                "opening an indexed catalog waited for the scanner writer");
    }

    void verifyCancelledSettingsRead(Catalog const& lib,fs::path const& data,Root const& root)
    {
        std::stop_source canceled;
        std::promise<void> started;
        std::future<bool> reader;
        std::future_status status;
        auto dirs=SourceCounters::directories.load();
        {
            FileLock held(data/L"settings.lock");
            reader=std::async(std::launch::async,[&] {
                winrt::init_apartment();
                struct LeaveApartment { ~LeaveApartment() { winrt::uninit_apartment(); } } apartment;
                started.set_value();
                try { lib.page(root.id,fs::path(L"行程")/L"卷3",{},12,50,Sort::NameDesc,canceled.get_token()); }
                catch (winrt::hresult_canceled const&) { return true; }
                return false;
            });
            started.get_future().wait();
            require(reader.wait_for(std::chrono::milliseconds(60))==std::future_status::timeout,"settings lock fixture did not block the reader");
            canceled.request_stop();
            status=reader.wait_for(std::chrono::seconds(2));
        }
        require(reader.get() && status==std::future_status::ready && SourceCounters::directories==dirs,
                "cancelled album page waited for settings or enumerated the source");
    }

    void verifyMovedRoot(Catalog const& lib,fs::path const& data)
    {
        auto oldPath=data/L"original-name", newPath=data/L"new-name";
        fs::create_directory(oldPath);
        fs::copy_file(data.parent_path()/L"F-VIEW/Alpha.png",oldPath/L"photo.png");
        auto original=lib.add(oldPath);
        auto published=lib.rebuild(original);
        auto count=lib.settings().roots.size();
        {
            FileLock lock(data/L"settings.lock");
            auto legacy=readSettings(data);
            legacy.roots.back().fileId.clear();
            saveSettings(data,legacy);
        }
        require(!original.fileId.empty() && lib.add(oldPath).fileId==original.fileId,
                "existing registration did not learn its NTFS identity");
        bool rejected=false;
        try {
            lib.rebuild(original,{},[&] {
                fs::rename(oldPath,newPath);
                require(lib.add(newPath).id==original.id,"renamed root received a new identity");
            });
        } catch (winrt::hresult_canceled const&) { rejected=true; }
        auto settings=Catalog(data).initialize();
        auto const& moved=settings.roots.back();
        require(rejected && settings.roots.size()==count && moved.id==original.id &&
                moved.path==newPath && moved.name==newPath.filename(),"renamed root registration or stale scan");
        auto page=lib.page(moved.id,{});
        require(page.generation==published && page.entries.size()==1 &&
                decodePhoto(moved.path/page.entries.front().relative,{32,32}).bitmap,"cached photo at new root");
        require(lib.rebuild(moved)>published,"refresh after root rename");
        lib.remove(moved.id);
    }

    void interruptWorker(fs::path const& data,Root const& root)
    {
        std::wstring exe(32768,L'\0');
        DWORD count=GetModuleFileNameW(nullptr,exe.data(),DWORD(exe.size()));
        winrt::check_bool(count && count<exe.size());
        exe.resize(count);
        std::wstring args=L"\""+exe+L"\" --crash-at-publish \""+data.native()+L"\" "+std::wstring(winrt::to_hstring(root.id));
        STARTUPINFOW info{sizeof(info)}; PROCESS_INFORMATION proc{};
        winrt::check_bool(CreateProcessW(exe.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&info,&proc));
        winrt::handle process(proc.hProcess),thread(proc.hThread);
        require(WaitForSingleObject(process.get(),45000)==WAIT_OBJECT_0,"child timed out");
        DWORD code{}; winrt::check_bool(GetExitCodeProcess(process.get(),&code));
        require(code==86,"worker did not reach staged publish");
    }

    void makeJunction(fs::path const& emptyDirectory,fs::path const& target)
    {
        require(fs::create_directory(emptyDirectory),"fresh junction");
        auto raw=CreateFileW(emptyDirectory.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if (raw==INVALID_HANDLE_VALUE) winrt::throw_last_error();
        winrt::handle handle(raw);
        auto substitute=L"\\??\\"+target.native();
        auto const& display=target.native();
        const auto first=static_cast<WORD>(substitute.size()*sizeof(wchar_t));
        const auto second=static_cast<WORD>(display.size()*sizeof(wchar_t));
        struct Header { DWORD tag; WORD length,reserved,subOffset,subLength,nameOffset,nameLength; };
        Header header{IO_REPARSE_TAG_MOUNT_POINT,static_cast<WORD>(12+first+second),0,0,first,static_cast<WORD>(first+2),second};
        std::vector<BYTE> buffer(sizeof(header)+first+second+4,0);
        memcpy(buffer.data(),&header,sizeof(header));
        memcpy(buffer.data()+sizeof(header),substitute.data(),first);
        memcpy(buffer.data()+sizeof(header)+first+2,display.data(),second);
        DWORD returned{};
        winrt::check_bool(DeviceIoControl(raw,FSCTL_SET_REPARSE_POINT,buffer.data(),DWORD(buffer.size()),nullptr,0,&returned,nullptr));
    }
}

void recoveryTests(Catalog const& lib,fs::path const& data,Root const& a,Root const& b)
{
    auto previous=lib.generation(a.id);
    verifyConcurrentOpen(lib,data,a);
    verifyCancelledSettingsRead(lib,data,b);
    verifyMovedRoot(lib,data);
    std::cout<<"PASS review: hot reopen during an active write and renamed root during publish\n";
    interruptWorker(data,a);
    require(lib.generation(a.id)==previous && lib.generation(b.id)>0,"crashed worker changed published state");
    lib.initialize();
    {
        sql::Connection db(lib.database(),false);
        sql::Statement orphans(db,"SELECT count(*) FROM Generation g JOIN RootState r USING(root_id) WHERE g.gen IS NOT r.active_gen");
        orphans.next(); require(orphans.number(0)==0,"abandoned staged rows");
    }
    bool full=false;
    try {lib.rebuild(a,{},[]{throw sql::Error(SQLITE_FULL,"injected disk full");});}
    catch(sql::Error const& error){full=error.code==SQLITE_FULL;}
    require(full && previous==lib.generation(a.id),"disk full published incomplete root");

    auto denied=a.path/L"deny-list-test";
    PSECURITY_DESCRIPTOR descriptor{};
    winrt::check_bool(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(D;;0x1;;;OW)(A;;FA;;;OW)",SDDL_REVISION_1,&descriptor,nullptr));
    SECURITY_ATTRIBUTES attributes{sizeof(attributes),descriptor,FALSE};
    bool created=CreateDirectoryW(denied.c_str(),&attributes);
    LocalFree(descriptor); winrt::check_bool(created);
    bool failed=false;
    try {lib.rebuild(a);} catch(winrt::hresult_error const& e){failed=e.code()==E_ACCESSDENIED;}
    winrt::check_bool(RemoveDirectoryW(denied.c_str()));
    require(failed && lib.generation(a.id)==previous,"denied subdirectory published partial index");
    auto fresh=data/L"first-scan";
    require(fs::create_directory(fresh),"new first-scan test directory");
    auto unknown=lib.add(fresh);
    fs::rename(unknown.path,data/L"first-scan-offline");
    try {lib.rebuild(unknown);} catch(winrt::hresult_error const&){}
    require(lib.generation(unknown.id)==0,"failed first build");
    fs::rename(data/L"first-scan-offline",unknown.path); lib.rebuild(unknown); lib.remove(unknown.id);

    auto link=a.path/L"loop"; makeJunction(link,a.path);
    auto before=lib.page(a.id,L"行程").entries.size();
    lib.rebuild(a);
    require(lib.page(a.id,L"行程").entries.size()==before && !lib.page(a.id,L"loop").found,"junction traversal");
    winrt::check_bool(RemoveDirectoryW(link.c_str()));
    std::cout<<"PASS T2-07/08 crashed child, scratch cleanup, injected SQLITE_FULL, NTFS denied enumeration, first scan retry and junction\n";
}
