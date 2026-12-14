#include "pch.h"
#include "MainWindow.xaml.h"
#include <shellapi.h>
#include <shlobj.h>
#include <future>
#include <format>
#pragma comment(lib,"uuid.lib")

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
namespace fs=std::filesystem;

namespace
{
    struct AlbumInfo
    {
        uint64_t files{},photos{},bytes{},folders{};
    };

    AlbumInfo measure(fs::path const& path)
    {
        AlbumInfo info;
        for (auto i=fs::recursive_directory_iterator(path);i!=fs::recursive_directory_iterator{};++i)
        {
            auto attrs=GetFileAttributesW(i->path().c_str());
            if (attrs==INVALID_FILE_ATTRIBUTES) throw_last_error();
            if (attrs & FILE_ATTRIBUTE_DIRECTORY)
            {
                ++info.folders;
                if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) i.disable_recursion_pending();
            }
            else
            {
                ++info.files;
                if (album::supportedExtension(i->path()) &&
                    !(attrs & (FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_SYSTEM))) ++info.photos;
                if (!(attrs & FILE_ATTRIBUTE_REPARSE_POINT)) info.bytes+=i->file_size();
            }
        }
        return info;
    }

    hstring readableSize(uint64_t bytes)
    {
        if (bytes<1024) return to_hstring(bytes)+L" B";
        constexpr wchar_t const* units[]{L"KiB",L"MiB",L"GiB",L"TiB"};
        double value=double(bytes)/1024;
        size_t n=0;
        while (value>=1024 && n+1<std::size(units)) { value/=1024; ++n; }
        return hstring(std::format(L"{:.2f} {} ({} B)",value,units[n],bytes));
    }

    void validatePath(album::Root const& root,fs::path const& relative,bool restoring)
    {
        if (relative.empty() || relative.has_root_path() || !relative.has_filename())
            throw hresult_invalid_argument();
        if (!root.fileId.empty() && album::identifyRoot(root.path).fileId!=root.fileId)
            throw hresult_changed_state(L"相冊位置已變更，請重新整理。");
        auto current=root.path;
        for (auto const& part:relative)
        {
            if (part==L".." || part==L"." || part.native().find(L':')!=std::wstring::npos)
                throw hresult_invalid_argument();
            current/=part;
            bool destination=restoring && current==root.path/relative;
            auto attrs=GetFileAttributesW(current.c_str());
            if (destination)
            {
                if (attrs!=INVALID_FILE_ATTRIBUTES) throw hresult_error(HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS),
                    L"原位置已有同名項目，無法復原。");
                if (GetLastError()!=ERROR_FILE_NOT_FOUND) throw_last_error();
            }
            else
            {
                if (attrs==INVALID_FILE_ATTRIBUTES) throw_last_error();
                if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
                    throw hresult_changed_state(L"相冊位置已變更，請重新整理。");
            }
        }
    }

    com_ptr<IShellItem> shellItem(fs::path const& path)
    {
        com_ptr<IShellItem> item;
        check_hresult(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(item.put())));
        return item;
    }

    // Use the recycle-only Shell API. Never fall back to a filesystem delete.
    album::Bytes recycle(fs::path const& path)
    {
        auto parent=shellItem(path.parent_path());
        auto source=shellItem(path);
        com_ptr<IShellItem> bin,recycled;
        check_hresult(SHGetKnownFolderItem(FOLDERID_RecycleBinFolder,KF_FLAG_DEFAULT,nullptr,IID_PPV_ARGS(bin.put())));
        com_ptr<ITransferSource> transfer;
        check_hresult(parent->BindToHandler(nullptr,BHID_Transfer,IID_PPV_ARGS(transfer.put())));
        check_hresult(transfer->RecycleItem(source.get(),bin.get(),TSF_DELETE_RECYCLE_IF_POSSIBLE,recycled.put()));
        if (!recycled) throw hresult_error(E_FAIL,L"無法將相冊移至回收站。");
        PIDLIST_ABSOLUTE raw{};
        check_hresult(SHGetIDListFromObject(recycled.get(),&raw));
        std::unique_ptr<std::remove_pointer_t<PIDLIST_ABSOLUTE>,decltype(&ILFree)> id(raw,ILFree);
        auto first=reinterpret_cast<uint8_t const*>(raw);
        return {first,first+ILGetSize(raw)};
    }

    // Resolve the exact Shell item returned by RecycleItem, never a name search.
    void restore(fs::path const& path,album::Bytes const& id,std::string const& fileId)
    {
        com_ptr<IShellItem> item;
        check_hresult(SHCreateItemFromIDList(reinterpret_cast<PCIDLIST_ABSOLUTE>(id.data()),IID_PPV_ARGS(item.put())));
        PWSTR raw{};
        check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH,&raw));
        std::unique_ptr<wchar_t,decltype(&CoTaskMemFree)> recycledPath(raw,CoTaskMemFree);
        if (album::identifyRoot(raw).fileId!=fileId) throw hresult_changed_state(L"回收站中的相冊已變更。");
        auto parent=shellItem(path.parent_path());
        com_ptr<IFileOperation> operation;
        check_hresult(CoCreateInstance(CLSID_FileOperation,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(operation.put())));
        check_hresult(operation->SetOperationFlags(FOF_NOERRORUI|FOF_SILENT|FOFX_EARLYFAILURE));
        check_hresult(operation->MoveItem(item.get(),parent.get(),path.filename().c_str(),nullptr));
        check_hresult(operation->PerformOperations());
        BOOL aborted{};
        check_hresult(operation->GetAnyOperationsAborted(&aborted));
        if (aborted || album::identifyRoot(path).fileId!=fileId) throw hresult_error(E_FAIL,L"無法復原相冊。");
    }

    hstring failure()
    {
        try { throw; }
        catch (hresult_error const& e) { return e.message(); }
        catch (fs::filesystem_error const& e) { return hresult_error(HRESULT_FROM_WIN32(e.code().value())).message(); }
        catch (...) { return L"無法完成相冊操作。"; }
    }
}

namespace winrt::HandsFreeAlbum::implementation
{
    void MainWindow::AttachAlbumMenu(StackPanel const& tile,std::size_t index)
    {
        MenuFlyout menu;
        auto add=[&](AlbumCommand command,hstring const& label,wchar_t const* glyph,hstring const& id) {
            MenuFlyoutItem item;
            item.Text(Local(label));
            FontIcon icon; icon.Glyph(glyph); item.Icon(icon);
            Automation::AutomationProperties::SetAutomationId(item,id);
            item.Click([weak=get_weak(),revision=m_navigation,index,command](auto&&,auto&&) {
                auto self=weak.get();
                if (!self || revision!=self->m_navigation || !self->m_root ||
                    index>=self->m_page.entries.size()) return;
                auto const& row=self->m_page.entries[index];
                if (row.kind==album::Kind::Album)
                    self->RunAlbumCommand(command,AlbumEdit{*self->m_root,row.relative,{},{},{}});
            });
            menu.Items().Append(item);
        };
        add(AlbumCommand::Properties,L"屬性",L"\uE946",L"AlbumProperties");
        if (!m_legacyIndex) add(AlbumCommand::Delete,L"刪除",L"\uE74D",L"DeleteAlbum");
        tile.ContextFlyout(menu);
    }

    fire_and_forget MainWindow::RunAlbumCommand(AlbumCommand command,AlbumEdit edit)
    {
        auto life=get_strong();
        if (m_closed || !m_inLibrary || m_inSettings || m_changingRoots || m_savingSort || m_albumBusy) co_return;
        bool undo=command==AlbumCommand::Undo,redo=command==AlbumCommand::Redo;
        bool properties=command==AlbumCommand::Properties;
        auto& from=undo ? m_undoAlbums : m_redoAlbums;
        if (undo || redo)
        {
            if (from.empty()) co_return;
            edit=from.back();
        }
        auto path=edit.root.path/edit.relative;
        auto revision=m_navigation;
        struct Busy { bool& flag; ~Busy(){flag=false;} } busy{m_albumBusy};
        m_albumBusy=true;
        ErrorBar().IsOpen(false);
        apartment_context ui;
        hstring error;
        if (!undo && !redo)
        {
            AlbumInfo info;
            co_await resume_background();
            try
            {
                validatePath(edit.root,edit.relative,false);
                edit.fileId=album::identifyRoot(path).fileId;
                edit.parentId=album::identifyRoot(path.parent_path()).fileId;
                info=measure(path);
            }
            catch (...) { error=failure(); }
            co_await ui;
            if (m_closed || !m_inLibrary || m_inSettings || revision!=m_navigation) co_return;
            if (!error.empty()) { ShowError(L"無法完成相冊操作。",error); co_return; }
            try
            {
                ContentDialog dialog;
                dialog.XamlRoot(Shell().XamlRoot());
                dialog.RequestedTheme(Shell().RequestedTheme());
                dialog.Title(box_value(Local(properties ? L"相冊屬性" : L"移至回收站？")));
                dialog.CloseButtonText(Local(properties ? L"關閉" : L"取消"));
                StackPanel body;
                body.Spacing(8);
                auto line=[&](hstring const& value,bool strong=false) {
                    TextBlock text; text.Text(value); text.TextWrapping(TextWrapping::Wrap);
                    text.IsTextSelectionEnabled(true);
                    if (strong) text.FontSize(18);
                    body.Children().Append(text);
                };
                line(hstring(path.filename().native()),true);
                line(hstring(path.native()));
                line(Local(L"大小　")+readableSize(info.bytes));
                line(Local(L"圖片　")+to_hstring(info.photos)+L"     "+Local(L"檔案　")+to_hstring(info.files)+
                     L"     "+Local(L"子資料夾　")+to_hstring(info.folders));
                if (!properties)
                {
                    line(Local(L"整個資料夾及其所有檔案都會移至 Windows 回收站。可按 Ctrl+Z 復原。"));
                    dialog.PrimaryButtonText(Local(L"移至回收站"));
                }
                dialog.Content(body);
                dialog.DefaultButton(ContentDialogButton::Close);
                auto result=co_await dialog.ShowAsync();
                if (properties || result!=ContentDialogResult::Primary || m_closed) co_return;
            }
            catch (...) { ShowError(L"無法完成相冊操作。",failure()); co_return; }
        }

        AlbumNotice().IsOpen(false);
        std::vector<album::Root> interrupted,affected;
        // Undo can arrive while the previous edit's rescan is still running.
        for (auto const& root:m_settings.roots)
        {
            auto job=m_scans.find(root.id);
            if (job!=m_scans.end() && album::includesPath(root.path,path))
            {
                interrupted.push_back(root);
                job->second.cancel.request_stop();
                m_scans.erase(job);
            }
        }
        auto stop=m_albumEditStop.get_token();
        co_await resume_background();
        try
        {
            // The Shell transfer objects live only on this STA. Only the PIDL bytes cross apartments.
            auto validate=[&] {
                validatePath(edit.root,edit.relative,undo);
                if (edit.fileId.empty() || edit.parentId.empty() ||
                    album::identifyRoot(path.parent_path()).fileId!=edit.parentId ||
                    (!undo && album::identifyRoot(path).fileId!=edit.fileId))
                    throw hresult_changed_state(L"相冊位置已變更，請重新整理。");
            };
            validate();
            affected=std::async(std::launch::async,[&] {
                init_apartment(apartment_type::single_threaded);
                struct Apartment { ~Apartment(){uninit_apartment();} } sta;
                return m_catalog->editAlbum(edit.root,path,edit.fileId,undo,stop,[&] {
                    validate();
                    if (undo) restore(path,edit.binItem,edit.fileId);
                    else edit.binItem=recycle(path);
                });
            }).get();
        }
        catch (...) { error=failure(); }
        co_await ui;
        if (m_closed) co_return;
        if (!error.empty())
        {
            for (auto const& root:interrupted) Scan(root);
            ShowError(undo ? L"無法復原相冊。" : L"無法將相冊移至回收站。",error);
            co_return;
        }
        if (undo || redo) from.pop_back();
        else m_redoAlbums.clear();
        auto& to=undo ? m_redoAlbums : m_undoAlbums;
        if (to.size()>=128) to.erase(to.begin());
        if (undo) edit.binItem.clear();
        to.push_back(std::move(edit));
        AlbumNotice().Title(Local(undo ? L"已復原相冊　Ctrl+Y 重做" : L"已移至回收站　Ctrl+Z 復原"));
        AlbumNotice().Message(path.filename().native());
        AlbumNotice().IsOpen(true);
        RefreshAfterEdit(to.back(),affected);
    }

    void MainWindow::RefreshAfterEdit(AlbumEdit const& edit,std::vector<album::Root> const& affected)
    {
        auto path=edit.root.path/edit.relative;
        if (!m_path.empty() && album::includesPath(path,m_path)) ClosePhoto();
        for (auto const& root:affected)
        {
            if (auto job=m_scans.find(root.id);job!=m_scans.end())
            {
                job->second.cancel.request_stop();
                m_scans.erase(job);
            }
            Scan(root);
        }
    }
}
