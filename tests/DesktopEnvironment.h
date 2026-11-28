#pragma once
#include <windows.h>
#include <stdexcept>
#include <string>
inline std::wstring testVariable(wchar_t const* name)
{
    auto length=GetEnvironmentVariableW(name,nullptr,0);
    if (!length) return {};
    std::wstring value(length,L'\0');
    auto copied=GetEnvironmentVariableW(name,value.data(),length);
    value.resize(copied);
    return value;
}

inline HWND testInputWindow()
{
    static thread_local HWND input{};
    auto belongsToTest=[](HWND window) {
        DWORD owner{};
        return window && GetWindowThreadProcessId(window,&owner) && owner==GetCurrentProcessId();
    };
    if (auto focus=GetFocus(); belongsToTest(focus)) input=focus;
    // The desktop may change foreground windows during a timing run. Keep targeting the same input site.
    if (!belongsToTest(input)) throw std::runtime_error("could not locate this test window's WinUI input site");
    return input;
}

inline void postTestKey(UINT key,bool repeat=false)
{
    auto focus=testInputWindow();
    LPARAM down=1 | (MapVirtualKeyW(key,MAPVK_VK_TO_VSC)<<16);
    if (key==VK_LEFT || key==VK_RIGHT) down|=1u<<24;
    if (!PostMessageW(focus,WM_KEYDOWN,key,down) ||
        (repeat && !PostMessageW(focus,WM_KEYDOWN,key,down | (1u<<30))) ||
        !PostMessageW(focus,WM_KEYUP,key,down | 0xc0000000u))
        throw std::runtime_error("could not post key to the WinUI test window");
}
