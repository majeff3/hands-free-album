#include "ImageLoader.h"
#include "SvgValidation.h"
#include <winerror.h>
#include <lunasvg.h>
#include <plutovg.h>
#include <webp/decode.h>
#include <webp/demux.h>
#include <cstring>
#include <memory>
#include <mutex>
#include <span>
#include <string_view>

// ImageCodecs.targets redirects LunaSVG's file loader here. An SVG from a photo
// folder must never cause a second file or a network share to be opened.
extern "C" plutovg_surface_t* album_block_external_image(const char*) { return nullptr; }

namespace album
{
    using namespace winrt;
    using namespace Windows::Graphics::Imaging;
    using namespace Windows::Storage::Streams;
    namespace
    {
        [[noreturn]] void badImage() { throw hresult_error(WINCODEC_ERR_BADIMAGE); }

        // Only IFD0's inline SHORT orientation is relevant. Broken optional EXIF
        // must not hide an otherwise decodable image or lead to unchecked offsets.
        unsigned webpOrientation(WebPDemuxer const* demux)
        {
            WebPChunkIterator chunk{};
            if (!WebPDemuxGetChunk(demux,"EXIF",1,&chunk)) return 1;
            std::unique_ptr<WebPChunkIterator,decltype(&WebPDemuxReleaseChunkIterator)> release(&chunk,WebPDemuxReleaseChunkIterator);
            std::span<uint8_t const> bytes(chunk.chunk.bytes,chunk.chunk.size);
            if (bytes.size()>=6 && std::memcmp(bytes.data(),"Exif\0\0",6)==0) bytes=bytes.subspan(6);
            if (bytes.size()<8 || bytes[0]!=bytes[1] || (bytes[0]!='I' && bytes[0]!='M')) return 1;
            bool little=bytes[0]=='I';
            auto word=[&](size_t i)->uint32_t {
                return little ? bytes[i] | (bytes[i+1]<<8) : (bytes[i]<<8) | bytes[i+1];
            };
            auto number=[&](size_t i) {
                return little ? word(i) | (word(i+2)<<16) : (word(i)<<16) | word(i+2);
            };
            size_t offset=number(4);
            if (word(2)!=42 || offset<8 || offset>bytes.size()-2) return 1;
            auto count=word(offset);
            offset+=2;
            if (count>(bytes.size()-offset)/12) return 1;
            for (uint32_t i=0;i<count;++i,offset+=12)
                if (word(offset)==0x112 && word(offset+2)==3 && number(offset+4)==1)
                {
                    auto orientation=word(offset+8);
                    return orientation>=1 && orientation<=8 ? orientation : 1;
                }
            return 1;
        }

        struct Surface
        {
            int width, height;
            Buffer pixels{nullptr};

            Surface(Size original, Size target, bool vectorImage)
            {
                if (!std::isfinite(original.width) || !std::isfinite(original.height) ||
                    original.width <= 0 || original.height <= 0 ||
                    original.width > 1e7 || original.height > 1e7) badImage();
                auto scale = decodeScale(original,target,vectorImage);
                width = std::max(1L,std::lround(original.width * scale));
                height = std::max(1L,std::lround(original.height * scale));
                if (width > 32768 || height > 32768) badImage();
                if (int64_t(width) * height > 32 * 1024 * 1024)
                    height = 32 * 1024 * 1024 / width;
                auto bytes = static_cast<uint32_t>(width * height * 4);
                pixels = Buffer(bytes);
                pixels.Length(bytes);
                std::fill_n(pixels.data(),bytes,uint8_t{});
            }

            void orient(unsigned orientation, std::stop_token stop)
            {
                if (orientation==1) return;
                bool transpose=orientation>=5;
                bool flipX=orientation==2 || orientation==3 || orientation==6 || orientation==7;
                bool flipY=orientation==3 || orientation==4 || orientation==7 || orientation==8;
                int w=transpose ? height : width, h=transpose ? width : height;
                Buffer rotated(pixels.Length());
                rotated.Length(pixels.Length());
                auto src=pixels.data(), dest=rotated.data();
                for (int y=0;y<height;++y)
                {
                    if (stop.stop_requested()) throw hresult_canceled();
                    for (int x=0;x<width;++x)
                    {
                        int dx=transpose ? y : x, dy=transpose ? x : y;
                        if (flipX) dx=w-1-dx;
                        if (flipY) dy=h-1-dy;
                        std::memcpy(dest+4*(dy*w+dx),src+4*(y*width+x),4);
                    }
                }
                pixels=std::move(rotated);
                width=w;
                height=h;
            }

            DecodedPhoto finish(Size original, std::stop_token stop) const
            {
                if (stop.stop_requested()) throw hresult_canceled();
                return {SoftwareBitmap::CreateCopyFromBuffer(pixels,BitmapPixelFormat::Bgra8,width,height,
                                                             BitmapAlphaMode::Premultiplied),original};
            }
        };

        DecodedPhoto svg(IBuffer const& data, Size target, std::stop_token stop)
        {
            std::string_view xml(reinterpret_cast<char const*>(data.data()),data.Length());
            if (xml.starts_with("\xef\xbb\xbf")) xml.remove_prefix(3);
            if (xml.empty() || xml.find('\0') != xml.npos) badImage();
            validateSvg(xml,stop);
            // LunaSVG shares a mutable font cache between documents.
            static std::mutex renderMutex;
            std::lock_guard lock(renderMutex);
            if (stop.stop_requested()) throw hresult_canceled();
            auto document = lunasvg::Document::loadFromData(xml.data(),xml.size());
            if (!document) badImage();
            Size original{document->width(),document->height()};
            Surface output(original,target,true);
            lunasvg::Bitmap bitmap(output.pixels.data(),output.width,output.height,4*output.width);
            if (!bitmap.data()) badImage();
            if (stop.stop_requested()) throw hresult_canceled();
            document->render(bitmap,lunasvg::Matrix(float(output.width/original.width),0,0,
                                                     float(output.height/original.height),0,0));
            return output.finish(original,stop);
        }

        void decodeFrame(WebPData frame, Surface& output, int x, int y, int w, int h)
        {
            WebPDecoderConfig config{};
            if (!WebPInitDecoderConfig(&config)) badImage();
            config.options.use_scaling = 1;
            config.options.scaled_width = w;
            config.options.scaled_height = h;
            config.output.colorspace = MODE_bgrA; // premultiplied BGRA
            config.output.is_external_memory = 1;
            auto& rgba = config.output.u.RGBA;
            auto offset = 4 * (y * output.width + x);
            rgba.rgba = output.pixels.data() + offset;
            rgba.size = output.pixels.Length() - offset;
            rgba.stride = output.width * 4;
            auto result = WebPDecode(frame.bytes,frame.size,&config);
            WebPFreeDecBuffer(&config.output);
            if (result != VP8_STATUS_OK) badImage();
        }

        DecodedPhoto webp(IBuffer const& data, Size target, std::stop_token stop)
        {
            WebPData bytes{data.data(),data.Length()};
            std::unique_ptr<WebPDemuxer,decltype(&WebPDemuxDelete)> demux(WebPDemux(&bytes),WebPDemuxDelete);
            if (!demux) badImage();
            int width=WebPDemuxGetI(demux.get(),WEBP_FF_CANVAS_WIDTH);
            int height=WebPDemuxGetI(demux.get(),WEBP_FF_CANVAS_HEIGHT);
            auto orientation=webpOrientation(demux.get());
            Size original{double(width),double(height)};
            if (orientation>=5) std::swap(target.width,target.height);
            Surface output(original,target,false);
            if (!(WebPDemuxGetI(demux.get(),WEBP_FF_FORMAT_FLAGS)&ANIMATION_FLAG))
                decodeFrame(bytes,output,0,0,output.width,output.height);
            else
            {
                // Decode only the first rectangle, at its position on the scaled canvas.
                WebPIterator frame{};
                if (!WebPDemuxGetFrame(demux.get(),1,&frame)) badImage();
                std::unique_ptr<WebPIterator,decltype(&WebPDemuxReleaseIterator)> release(&frame,WebPDemuxReleaseIterator);
                auto [x,w] = scaledInterval(frame.x_offset,frame.width,width,output.width);
                auto [y,h] = scaledInterval(frame.y_offset,frame.height,height,output.height);
                decodeFrame(frame.fragment,output,x,y,w,h);
            }
            output.orient(orientation,stop);
            if (orientation>=5) std::swap(original.width,original.height);
            return output.finish(original,stop);
        }
    }

    DecodedPhoto decodeCustom(ImageFormat format, IBuffer const& data, Size target, std::stop_token stop)
    {
        if (stop.stop_requested()) throw hresult_canceled();
        return format == ImageFormat::Svg ? svg(data,target,stop) : webp(data,target,stop);
    }
}
