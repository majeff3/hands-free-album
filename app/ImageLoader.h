#pragma once
#include "ViewerState.h"
#include <filesystem>
#include <stop_token>
#include <winrt/Windows.Graphics.Imaging.h>

namespace album
{
    struct DecodedPhoto
    {
        winrt::Windows::Graphics::Imaging::SoftwareBitmap bitmap{nullptr};
        Size original{};
    };
    bool supportedExtension(std::filesystem::path const& path);
    double decodeScale(Size original, Size targetPixels);
    // Blocking WinRT I/O and codec work. Call from a background MTA.
    DecodedPhoto decodePhoto(std::filesystem::path const& path, Size targetPixels, std::stop_token stop = {});
    DecodedPhoto decodeThumbnail(std::filesystem::path const& path, std::stop_token stop = {});
    winrt::hstring describeImageError(winrt::hresult_error const& error);
}
