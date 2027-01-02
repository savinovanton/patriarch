#include "pat/engine/image_file.hpp"

#ifdef _WIN32
#include <wincodec.h>
#include <windows.h>
#include <wrl/client.h>
#endif

#include <utility>

namespace pat::engine {

bool decode_image_file(const std::filesystem::path& path,
                       std::vector<std::uint8_t>& pixels,
                       PixelSize& size) {
#ifdef _WIN32
    using Microsoft::WRL::ComPtr;
    struct ComScope {
        HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ~ComScope() {
            if (SUCCEEDED(result)) {
                CoUninitialize();
            }
        }
    } com;
    if (FAILED(com.result) && com.result != RPC_E_CHANGED_MODE) {
        return false;
    }
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(
            path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) {
        return false;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) {
        return false;
    }
    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(frame.Get(),
                                     GUID_WICPixelFormat32bppPRGBA,
                                     WICBitmapDitherTypeNone,
                                     nullptr,
                                     0.0,
                                     WICBitmapPaletteTypeCustom))) {
        return false;
    }
    UINT width = 0;
    UINT height = 0;
    if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0 || width > 16384 ||
        height > 16384) {
        return false;
    }
    std::vector<std::uint8_t> decoded(static_cast<std::size_t>(width) * height * 4);
    if (FAILED(
            converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(decoded.size()), decoded.data()))) {
        return false;
    }
    pixels = std::move(decoded);
    size = {static_cast<int>(width), static_cast<int>(height)};
    return true;
#else
    (void)path;
    (void)pixels;
    (void)size;
    return false;
#endif
}

}  // namespace pat::engine
