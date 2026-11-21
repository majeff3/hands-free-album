#pragma once
#include <windows.h>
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
