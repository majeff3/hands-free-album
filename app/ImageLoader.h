#pragma once
#include "ViewerState.h"
#include <filesystem>
#include <stop_token>
#include <utility>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Storage.Streams.h>

namespace album
{
    enum class ImageFormat { Unknown, Jpeg, Png, Bmp, WebP, Gif, Svg };
    struct ImageType { wchar_t const* extension; ImageFormat format; };
    inline constexpr ImageType imageTypes[] = {
        {L".jpg",ImageFormat::Jpeg}, {L".jpeg",ImageFormat::Jpeg}, {L".png",ImageFormat::Png},
        {L".webp",ImageFormat::WebP}, {L".gif",ImageFormat::Gif}, {L".svg",ImageFormat::Svg},
        {L".bmp",ImageFormat::Bmp}
    };
    struct DecodedPhoto
    {
        winrt::Windows::Graphics::Imaging::SoftwareBitmap bitmap{nullptr};
        Size original{};
        winrt::Windows::Storage::Streams::IRandomAccessStream animatedGif{nullptr};
    };
    ImageFormat imageFormat(std::filesystem::path const& path);
    bool supportedExtension(std::filesystem::path const& path);
    double decodeScale(Size original, Size targetPixels, bool vectorImage = false);
    std::pair<uint32_t,uint32_t> scaledInterval(uint32_t origin,uint32_t extent,uint32_t source,uint32_t dest);
    DecodedPhoto decodeCustom(ImageFormat format, winrt::Windows::Storage::Streams::IBuffer const& data,
                              Size target, std::stop_token stop);
    // Blocking WinRT I/O and codec work. Call from a background MTA.
    DecodedPhoto decodePhoto(std::filesystem::path const& path, Size targetPixels, std::stop_token stop = {});
    DecodedPhoto decodeThumbnail(std::filesystem::path const& path, std::stop_token stop = {});
    winrt::hstring describeImageError(winrt::hresult_error const& error);
}
