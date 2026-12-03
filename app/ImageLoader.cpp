#include "ImageLoader.h"
#include "Catalog.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.Streams.h>
#include <winerror.h>

using namespace winrt;
using namespace Windows::Graphics::Imaging;
using namespace Windows::Storage;

namespace album
{
    template<typename Operation>
    static auto readResult(Operation operation, std::stop_token stop)
    {
        std::stop_callback cancel(stop, [&operation]() noexcept {
            try { operation.Cancel(); } catch (hresult_error const&) {}
        });
        if (stop.stop_requested()) throw hresult_canceled();
        return operation.get();
    }

    hstring describeImageError(hresult_error const& error)
    {
        switch (error.code())
        {
        case WINCODEC_ERR_COMPONENTNOTFOUND:
        case WINCODEC_ERR_UNKNOWNIMAGEFORMAT:
        case WINCODEC_ERR_BADIMAGE:
        case WINCODEC_ERR_BADHEADER:
        case WINCODEC_ERR_BADSTREAMDATA:
            return L"無法辨識或解碼圖片，檔案可能已損壞。";
        case HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND):
        case HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND):
            return L"找不到檔案，圖片可能已移動。";
        case E_ACCESSDENIED:
            return L"沒有讀取這張圖片的權限。";
        default:
            return error.message();
        }
    }
    bool supportedExtension(std::filesystem::path const& path)
    {
        auto ext = path.extension().wstring();
        for (auto& c : ext)
            if (c >= L'A' && c <= L'Z') c = wchar_t(c - L'A' + L'a');
        return ext == L".jpg" || ext == L".jpeg" || ext == L".png" || ext == L".bmp";
    }

    double decodeScale(Size original, Size targetPixels)
    {
        // Keep the BGRA surface within the decoder's 128 MiB budget.
        return std::min({1.0, std::max(1.0, targetPixels.width) / original.width,
                              std::max(1.0, targetPixels.height) / original.height,
                              std::sqrt((32.0 * 1024 * 1024) / (original.width * original.height))});
    }

    static DecodedPhoto decode(std::filesystem::path const& path, Size targetPixels, std::stop_token stop, bool fullImage)
    {
        if (!supportedExtension(path)) throw hresult_invalid_argument(L"僅支援 JPEG、PNG 與 BMP 圖片。");
        if (stop.stop_requested()) throw hresult_canceled();
        ++SourceCounters::originals;
        if (fullImage) ++SourceCounters::fullImages;
        auto file = readResult(StorageFile::GetFileFromPathAsync(path.lexically_normal().make_preferred().native()), stop);
        auto stream = readResult(file.OpenAsync(FileAccessMode::Read), stop);
        auto decoder = readResult(BitmapDecoder::CreateAsync(stream), stop);
        auto codec = decoder.DecoderInformation().CodecId();
        if (codec != BitmapDecoder::JpegDecoderId() && codec != BitmapDecoder::PngDecoderId() &&
            codec != BitmapDecoder::BmpDecoderId()) throw hresult_invalid_argument(L"圖片內容的格式不受支援。");

        Size original{double(decoder.OrientedPixelWidth()), double(decoder.OrientedPixelHeight())};
        if (original.width <= 0 || original.height <= 0) throw hresult_invalid_argument(L"無效的圖片尺寸。");
        auto scale = decodeScale(original,targetPixels);
        BitmapTransform transform;
        transform.ScaledWidth(std::max(1u, static_cast<unsigned>(std::lround(decoder.PixelWidth() * scale))));
        transform.ScaledHeight(std::max(1u, static_cast<unsigned>(std::lround(decoder.PixelHeight() * scale))));
        auto bitmap = readResult(decoder.GetSoftwareBitmapAsync(BitmapPixelFormat::Bgra8, BitmapAlphaMode::Premultiplied,
            transform, ExifOrientationMode::RespectExifOrientation, ColorManagementMode::ColorManageToSRgb), stop);
        return {std::move(bitmap), original};
    }

    DecodedPhoto decodePhoto(std::filesystem::path const& path, Size targetPixels, std::stop_token stop)
    {
        return decode(path,targetPixels,stop,true);
    }

    DecodedPhoto decodeThumbnail(std::filesystem::path const& path, std::stop_token stop)
    {
        return decode(path,{256,256},stop,false);
    }
}
