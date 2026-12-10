#include "internal.hpp"
#include <wincodec.h>
#include <limits>

namespace bgs::scene {
using namespace render_detail;
void write_png_rgba(const std::filesystem::path& path, const RenderResult& frame) {
    ErrorMode error_mode;
    auto size=rgba_size(frame.width,frame.height);
    if (frame.rgba.size()!=size) throw Error("invalid_arguments", "PNG requires tightly packed width*height*4 RGBA bytes");
    if (path.empty() || !path.is_absolute()) throw Error("unsafe_path", "PNG destination must be an explicit absolute path");
    std::error_code ec;
    if (std::filesystem::exists(path,ec)) throw Error("output_exists", "PNG destination already exists");
    if (ec) throw Error("io_error", "Cannot inspect PNG destination");
    ComApartment apartment;
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory)), "WIC factory");
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&stream), "PNG memory stream");
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder), "PNG encoder");
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache), "PNG encoder Initialize(memory)");
    ComPtr<IWICBitmapFrameEncode> output;
    ComPtr<IPropertyBag2> properties;
    check(encoder->CreateNewFrame(&output,&properties), "PNG CreateNewFrame");
    check(output->Initialize(properties.Get()), "PNG frame Initialize");
    check(output->SetSize(frame.width,frame.height), "PNG frame SetSize");
    // Windows' PNG encoder natively accepts BGRA (it negotiates RGBA away).
    // Explicitly swizzle storage only; do not transform or premultiply colors.
    auto format=GUID_WICPixelFormat32bppBGRA;
    check(output->SetPixelFormat(&format), "PNG SetPixelFormat");
    if (format!=GUID_WICPixelFormat32bppBGRA) throw Error("renderer_error", "WIC did not accept lossless BGRA8");
    // Describe the renderer's explicit sRGB output, independently of input DDS tags.
    ComPtr<IWICMetadataQueryWriter> metadata;
    check(output->GetMetadataQueryWriter(&metadata), "PNG metadata writer");
    PROPVARIANT intent{}; intent.vt=VT_UI1; intent.bVal=0;
    check(metadata->SetMetadataByName(L"/sRGB/RenderingIntent",&intent), "PNG sRGB policy");
    auto bgra=frame.rgba;
    for (size_t i=0;i<bgra.size();i+=4) std::swap(bgra[i],bgra[i+2]);
    check(output->WritePixels(frame.height,frame.width*4,static_cast<UINT>(size),bgra.data()), "PNG WritePixels(BGRA rows from exact RGBA)");
    check(output->Commit(), "PNG frame Commit"); check(encoder->Commit(), "PNG encoder Commit");
    STATSTG stat{}; check(stream->Stat(&stat,STATFLAG_NONAME), "PNG stream Stat");
    if (stat.cbSize.QuadPart>std::numeric_limits<DWORD>::max()) throw Error("resource_limit", "Encoded PNG exceeds write budget");
    HGLOBAL memory{}; check(GetHGlobalFromStream(stream.Get(),&memory), "PNG GetHGlobalFromStream");
    auto* data=GlobalLock(memory);
    if (!data) check(HRESULT_FROM_WIN32(GetLastError()), "PNG GlobalLock");
    struct Unlock { HGLOBAL memory; ~Unlock(){GlobalUnlock(memory);} } unlock{memory};
    // No InitializeFromFilename, OPEN_ALWAYS, or truncating stream: never overwrite.
    HANDLE handle=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (handle==INVALID_HANDLE_VALUE) {
        auto error=GetLastError();
        if (error==ERROR_FILE_EXISTS || error==ERROR_ALREADY_EXISTS) throw Error("output_exists", "PNG destination won the publication race");
        throw Error("io_error", "Cannot exclusively create PNG destination",Json::Object{{"win32",error}});
    }
    struct Close { HANDLE handle; ~Close(){CloseHandle(handle);} } close{handle};
    DWORD written{}; auto requested=static_cast<DWORD>(stat.cbSize.QuadPart);
    if (!WriteFile(handle,data,requested,&written,nullptr) || written!=requested || !FlushFileBuffers(handle))
        throw Error("io_error", "PNG write/flush failed; owned staging output may be incomplete",
            Json::Object{{"win32",GetLastError()},{"written_bytes",written},{"requested_bytes",requested}});
}
} // namespace bgs::scene
