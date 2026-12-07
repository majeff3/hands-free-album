#include "ImageLoader.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include <windows.h>
#include <sddl.h>
#include <future>
#include <iostream>
#include <stdexcept>

using namespace album;
namespace fs = std::filesystem;
using namespace winrt::Windows::Storage::Streams;
void catalogTests(fs::path const& fixture);
void playbackTests(fs::path const& fixture);
int buildPerformanceCatalog(fs::path const& data,fs::path const& source,int version);
int reportPlans(fs::path const& path);
int crashBeforePublish(fs::path const& data,std::wstring_view id);
#pragma comment(lib, "advapi32.lib")

void require(bool condition, char const* message)
{
    if (!condition) throw std::runtime_error(message);
}

template<class Action> winrt::hresult_error requireFailure(Action action, char const* message)
{
    try { action(); }
    catch (winrt::hresult_error const& error)
    {
        std::cout << "  expected error 0x" << std::hex << static_cast<unsigned>(error.code())
                  << std::dec << " (" << message << ")\n";
        return error;
    }
    throw std::runtime_error(message);
}

void testReadPermission(fs::path const& fixture)
{
    // The ACL belongs solely to this new disposable file. Only its owner can access it.
    auto path = fixture / (L"read-denied-" + std::to_wstring(GetCurrentProcessId()) + L".jpg");
    PSECURITY_DESCRIPTOR descriptor{};
    winrt::check_bool(ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:P(D;;0x1;;;OW)(A;;FA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr));
    SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    auto file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, &attributes, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(descriptor);
    if (file == INVALID_HANDLE_VALUE) winrt::throw_last_error();
    CloseHandle(file);
    auto error = requireFailure([&]{ decodePhoto(path, {800,600}); }, "access denied file accepted");
    fs::remove(path);
    require(error.code() == E_ACCESSDENIED && !describeImageError(error).empty(), "access denied diagnosis");
}

void testPhotoEdges()
{
    const Size viewport{800,600};
    auto press=[&](double x,double y) {
        return PhotoGesture{x,y,PhotoGesture::edgeAt(viewport,x,y)};
    };
    require(press(0,0).release(viewport,0,0)==-1 && press(799,599).release(viewport,799,599)==1,
            "viewer corners did not navigate");
    require(press(79,300).edge==-1 && press(80,300).edge==0 && press(719,300).edge==0 && press(720,300).edge==1,
            "edge zones must leave the centre inactive");
    require(PhotoGesture::edgeAt({400,600},43,300)==-1 && PhotoGesture::edgeAt({400,600},44,300)==0 &&
            PhotoGesture::edgeAt({2400,900},2304,300)==1 && PhotoGesture::edgeAt({2400,900},2303,300)==0 &&
            PhotoGesture::edgeAt({80,20},20,5)==0 && PhotoGesture::edgeAt({80,20},60,5)==1,
            "minimum, maximum or narrow-window edge width");
    require(press(2,300).release(viewport,-1,300)==0 && press(740,1).release(viewport,740,-1)==0 &&
            press(79,300).release(viewport,81,300)==0 && press(81,300).release(viewport,79,300)==0 &&
            press(400,300).release(viewport,400,300)==0,"release must be inside the same edge");
    require(press(34,100).release(viewport,37,103)==-1 && press(750,100).release(viewport,746,100)==0,
            "click tolerance or release-only drag");
    auto drag=press(775,400);
    drag.move(775,404);
    drag.move(775,400);
    require(!drag.edge && !drag.release(viewport,775,400),"drag back to origin became a click");
    std::cout << "PASS T1-08 viewport edges, narrow and wide windows, pointer jitter and drag cancellation\n";
}

int wmain(int argc, wchar_t** argv)
{
    try
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        if (argc==3 && std::wstring_view(argv[1])==L"--plans") return reportPlans(argv[2]);
        if (argc==4 && std::wstring_view(argv[1])==L"--crash-at-publish") return crashBeforePublish(argv[2],argv[3]);
        if (argc==4 && (std::wstring_view(argv[1])==L"--build-perf" || std::wstring_view(argv[1])==L"--build-v1-perf"))
            return buildPerformanceCatalog(fs::absolute(argv[2]),fs::absolute(argv[3]),std::wstring_view(argv[1])==L"--build-v1-perf"?1:3);
        if (argc != 2) throw std::runtime_error("Pass the small test fixture directory.");
        auto root = fs::absolute(argv[1]);
        auto view = root / L"F-VIEW";
        auto wide = decodePhoto(view / L"Wide.JPG", {800,600});
        auto portrait = decodePhoto(view / L"Portrait.jpeg", {800,600});
        auto alpha = decodePhoto(view / L"Alpha.png", {600,600});
        auto bmp = decodePhoto(view / L"Grid.bmp", {800,600});
        require(wide.bitmap.PixelWidth()==800 && wide.bitmap.PixelHeight()==450 && bmp.original.width==800, "JPEG/BMP sizes");
        std::cout << "PASS T1-01 four image extensions through the production decoder\n";

        ViewerState state;
        require(state.commit(state.begin(), wide.original), "initial open");
        state.step(1); state.step(1);
        auto broken = requireFailure([&]{ decodePhoto(root / L"F-LIB/甲/損壞/Broken.jpg", {800,600}); }, "corrupt file accepted");
        require(std::wstring_view(describeImageError(broken)).find(L"損壞") != std::wstring_view::npos, "corrupt file diagnosis");
        auto vanished = root / L"Moved-before-open.jpg";
        fs::copy_file(view / L"Wide.JPG", vanished);
        fs::remove(vanished);
        auto missing = requireFailure([&]{ decodePhoto(vanished, {800,600}); }, "missing file accepted");
        require(std::wstring_view(describeImageError(missing)).find(L"找不到") != std::wstring_view::npos, "missing file diagnosis");
        testReadPermission(root);
        auto unsupported = requireFailure([&]{ decodePhoto(root / L"Disguised.jpg", {800,600}); }, "GIF with JPEG name accepted");
        require(std::wstring_view(describeImageError(unsupported)).find(L"不受支援") != std::wstring_view::npos, "unsupported content diagnosis");
        requireFailure([&]{ decodePhoto(root / L"F-LIB/甲/旁檔/說明.txt", {800,600}); }, "unsupported file accepted");
        require(state.percent()==150 && state.original().width==1600, "failed open changed previous view");
        std::cout << "PASS T1-02 corrupt, removed, denied, unsupported extension and disguised GIF preserve 150%\n";

        require(portrait.original.width==900 && portrait.original.height==1600, "EXIF dimensions");
        require(std::abs(portrait.bitmap.PixelWidth()-338)<=1 && portrait.bitmap.PixelHeight()==600, "EXIF decoded size");
        Buffer pixels(portrait.bitmap.PixelWidth()*portrait.bitmap.PixelHeight()*4);
        portrait.bitmap.CopyToBuffer(pixels);
        require(pixels.data()[2]>200 && pixels.data()[0]<45, "EXIF top-left corner was not red");
        Buffer rgba(600*600*4);
        alpha.bitmap.CopyToBuffer(rgba);
        require(rgba.data()[(60*600+60)*4+3]==0, "PNG transparency");
        require(fit(wide.original,{0,0}).width==0 && fit(wide.original,{600,800}).width==600, "resize");
        std::cout << "PASS T1-03 EXIF pixels, alpha, fit and resize\n";

        state.reset();
        for (auto percent : {125,150,200,300,400,400}) { state.step(1); require(state.percent()==percent,"zoom in"); }
        while (state.percent()>200) state.step(-1);
        auto size=state.display({800,600});
        require(size.width==1600 && size.height==900,"200 percent size");
        for(int n=0;n<12;++n) state.step(-1);
        require(state.percent()==25,"zoom out");
        state.reset();
        require(state.percent()==100,"fit resets zoom");
        std::cout << "PASS T1-04 zoom levels, endpoints and reset\n";

        auto old=state.begin();
        auto older = std::async(std::launch::async, [&] {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
            auto decoded = decodePhoto(view / L"Large.jpg", {800,600});
            return decoded.original;
        });
        auto latest=state.begin();
        auto lastFile=decodePhoto(view / L"Grid.bmp",{800,600});
        auto accepted = state.commit(latest,lastFile.original);
        require(accepted && !state.commit(old,older.get()),"late completion");
        require(state.original().width==800 && state.percent()==100,"last selection");
        old=state.begin(); state.clear();
        require(!state.current(old) && state.original().width==0 && state.percent()==100,"closed photo survived Esc");
        require(state.commit(state.begin(),{50,40}),"could not open another photo after Esc");
        old=state.begin(); state.close();
        require(!state.commit(old,wide.original),"closed completion");
        std::stop_source canceled;
        canceled.request_stop();
        requireFailure([&]{ decodePhoto(view / L"Grid.bmp", {800,600}, canceled.get_token()); }, "canceled read accepted");
        std::cout << "PASS T1-05 Large requested, BMP committed, late Large ignored, close invalidated pending request\n";
        testPhotoEdges();
        catalogTests(root);
        playbackTests(root);
        return 0;
    }
    catch (winrt::hresult_error const& e) { std::wcerr << e.message().c_str() << L"\n"; }
    catch (std::exception const& e) { std::cerr << e.what() << "\n"; }
    return 1;
}
