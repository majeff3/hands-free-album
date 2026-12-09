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
    // One viewer per test process. The first shortcut verifies this site via PreviewKeyUp.
    // A transient native child can own focus without routing key messages to XAML.
    static thread_local HWND const input=GetFocus();
    if (!input || GetWindowThreadProcessId(input,nullptr)!=GetCurrentThreadId())
        throw std::runtime_error("the test viewer's WinUI input site is unavailable");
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
