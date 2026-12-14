#include "ImageLoader.h"
#include "Catalog.h"
#include <cstring>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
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
    ImageFormat imageFormat(std::filesystem::path const& path)
    {
        auto ext = path.extension().wstring();
        for (auto& c : ext)
            if (c >= L'A' && c <= L'Z') c = wchar_t(c - L'A' + L'a');
        for (auto const& type : imageTypes) if (ext == type.extension) return type.format;
        return ImageFormat::Unknown;
    }

    bool supportedExtension(std::filesystem::path const& path)
    {
        return imageFormat(path) != ImageFormat::Unknown;
    }

    double decodeScale(Size original, Size targetPixels, bool vectorImage)
    {
        // Keep the BGRA surface within the decoder's 128 MiB budget.
        auto scale = std::min({std::max(1.0, targetPixels.width) / original.width,
                              std::max(1.0, targetPixels.height) / original.height,
                              std::sqrt((32.0 * 1024 * 1024) / (original.width * original.height))});
        return vectorImage ? scale : std::min(1.,scale);
    }

    // Round the two edges outwards so even a one-pixel fragment stays visible.
    std::pair<uint32_t,uint32_t> scaledInterval(uint32_t origin,uint32_t extent,uint32_t source,uint32_t dest)
    {
        if (!extent || origin>=source || extent>source-origin || !dest) throw hresult_error(WINCODEC_ERR_BADIMAGE);
        auto start=uint32_t(uint64_t(origin)*dest/source);
        auto end=uint32_t((uint64_t(origin+extent)*dest+source-1)/source);
        return {start,end-start};
    }

    static DecodedPhoto decodeGif(BitmapDecoder const& decoder, Streams::IRandomAccessStream const& stream,
                                  Size target, std::stop_token stop, bool fullImage)
    {
        // WIC describes the first frame's rectangle separately from the GIF canvas.
        auto props=readResult(decoder.BitmapContainerProperties().GetPropertiesAsync(
            {L"/logscrdesc/Width",L"/logscrdesc/Height"}),stop);
        auto value=[](auto const& properties, hstring const& name)->uint32_t {
            if (!properties.HasKey(name)) throw hresult_error(WINCODEC_ERR_BADHEADER);
            return unbox_value<uint16_t>(properties.Lookup(name).Value());
        };
        auto width=value(props,L"/logscrdesc/Width"), height=value(props,L"/logscrdesc/Height");
        if (!width || !height) throw hresult_error(WINCODEC_ERR_BADHEADER);
        Size original{double(width),double(height)};
        auto scale=decodeScale(original,target);
        auto w=std::max(1u,uint32_t(std::lround(width*scale))), h=std::max(1u,uint32_t(std::lround(height*scale)));
        if (uint64_t(w)*h>32*1024*1024) h=32*1024*1024/w;
        BitmapBounds frame{0,0,w,h};
        if (decoder.PixelWidth()!=width || decoder.PixelHeight()!=height)
        {
            auto offsets=readResult(decoder.BitmapProperties().GetPropertiesAsync(
                {L"/imgdesc/Left",L"/imgdesc/Top"}),stop);
            auto [x,fw]=scaledInterval(value(offsets,L"/imgdesc/Left"),decoder.PixelWidth(),width,w);
            auto [y,fh]=scaledInterval(value(offsets,L"/imgdesc/Top"),decoder.PixelHeight(),height,h);
            frame={x,y,fw,fh};
        }
        BitmapTransform transform;
        transform.InterpolationMode(BitmapInterpolationMode::Fant);
        transform.ScaledWidth(frame.Width);
        transform.ScaledHeight(frame.Height);
        auto bitmap=readResult(decoder.GetSoftwareBitmapAsync(BitmapPixelFormat::Bgra8,BitmapAlphaMode::Premultiplied,
            transform,ExifOrientationMode::IgnoreExifOrientation,ColorManagementMode::ColorManageToSRgb),stop);
        if (frame.Width!=w || frame.Height!=h)
        {
            if (bitmap.PixelWidth()!=int(frame.Width) || bitmap.PixelHeight()!=int(frame.Height))
                throw hresult_error(WINCODEC_ERR_BADIMAGE);
            Streams::Buffer pixels(4*frame.Width*frame.Height), canvas(4*w*h);
            bitmap.CopyToBuffer(pixels);
            canvas.Length(canvas.Capacity());
            auto src=pixels.data(), dest=canvas.data();
            std::fill_n(dest,canvas.Length(),uint8_t{});
            for (uint32_t row=0;row<frame.Height;++row)
                std::memcpy(dest+4*((frame.Y+row)*w+frame.X),src+4*row*frame.Width,4*frame.Width);
            bitmap=SoftwareBitmap::CreateCopyFromBuffer(canvas,BitmapPixelFormat::Bgra8,w,h,BitmapAlphaMode::Premultiplied);
        }
        DecodedPhoto photo{std::move(bitmap),original};
        if (fullImage && decoder.FrameCount()>1 && original.width*original.height<=32.*1024*1024)
            photo.animatedGif=stream;
        return photo;
    }

    static DecodedPhoto decodeWindows(Streams::IRandomAccessStream const& stream, ImageFormat format,
                                      Size targetPixels, std::stop_token stop, bool fullImage)
    {
        auto decoder = readResult(BitmapDecoder::CreateAsync(stream), stop);
        auto codec = decoder.DecoderInformation().CodecId();
        if ((format == ImageFormat::Jpeg && codec != BitmapDecoder::JpegDecoderId()) ||
            (format == ImageFormat::Png && codec != BitmapDecoder::PngDecoderId()) ||
            (format == ImageFormat::Bmp && codec != BitmapDecoder::BmpDecoderId()) ||
            (format == ImageFormat::Gif && codec != BitmapDecoder::GifDecoderId()))
            throw hresult_invalid_argument(L"圖片內容的格式不受支援。");
        if (format==ImageFormat::Gif) return decodeGif(decoder,stream,targetPixels,stop,fullImage);

        Size original{double(decoder.OrientedPixelWidth()), double(decoder.OrientedPixelHeight())};
        if (original.width <= 0 || original.height <= 0) throw hresult_invalid_argument(L"無效的圖片尺寸。");
        auto scale = decodeScale(original,targetPixels);
        BitmapTransform transform;
        // Average the source footprint of each output pixel when fitting large photos.
        transform.InterpolationMode(BitmapInterpolationMode::Fant);
        transform.ScaledWidth(std::max(1u, static_cast<unsigned>(std::lround(decoder.PixelWidth() * scale))));
        transform.ScaledHeight(std::max(1u, static_cast<unsigned>(std::lround(decoder.PixelHeight() * scale))));
        auto bitmap = readResult(decoder.GetSoftwareBitmapAsync(BitmapPixelFormat::Bgra8, BitmapAlphaMode::Premultiplied,
            transform, ExifOrientationMode::RespectExifOrientation, ColorManagementMode::ColorManageToSRgb), stop);
        return {std::move(bitmap), original};
    }

    static DecodedPhoto decode(std::filesystem::path const& path, Size targetPixels, std::stop_token stop, bool fullImage)
    {
        auto format = imageFormat(path);
        if (format == ImageFormat::Unknown) throw hresult_invalid_argument(L"僅支援 JPG、JPEG、PNG、WebP、GIF、SVG 與 BMP 圖片。");
        if (stop.stop_requested()) throw hresult_canceled();
        ++SourceCounters::originals;
        if (fullImage) ++SourceCounters::fullImages;
        auto file = readResult(StorageFile::GetFileFromPathAsync(path.lexically_normal().make_preferred().native()), stop);
        auto stream = readResult(file.OpenAsync(FileAccessMode::Read), stop);
        if (format == ImageFormat::WebP || format == ImageFormat::Svg)
        {
            auto size = stream.Size();
            auto limit = (format == ImageFormat::Svg ? 32u : 128u) * 1024 * 1024;
            if (!size || size > limit) throw hresult_error(WINCODEC_ERR_BADIMAGE);
            Streams::DataReader reader(stream.GetInputStreamAt(0));
            auto length = static_cast<uint32_t>(size);
            if (readResult(reader.LoadAsync(length),stop) != length) throw hresult_error(WINCODEC_ERR_BADSTREAMDATA);
            return decodeCustom(format, reader.ReadBuffer(length), targetPixels, stop);
        }
        try { return decodeWindows(stream,format,targetPixels,stop,fullImage); }
        catch (hresult_error const& e)
        {
            if (e.code()!=WINCODEC_ERR_STREAMREAD) throw;
            // WIC reports premature EOF and real I/O failures with the same code.
            // Only skip this candidate if the underlying file can still be read.
            auto input=stream.GetInputStreamAt(0);
            Streams::Buffer chunk(64*1024);
            for (auto remaining=stream.Size(); remaining;)
            {
                auto count=uint32_t(std::min<uint64_t>(chunk.Capacity(),remaining));
                auto bytes=readResult(input.ReadAsync(chunk,count,Streams::InputStreamOptions::None),stop);
                if (bytes.Length()!=count) throw;
                remaining-=count;
            }
            throw hresult_error(WINCODEC_ERR_BADSTREAMDATA);
        }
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
