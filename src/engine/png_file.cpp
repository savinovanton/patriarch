#include "pat/engine/png_file.hpp"

#include "pat/core/path_utf8.hpp"
#include "pat/core/png_writer.hpp"

#include <vector>

#ifdef _WIN32
#include <wincodec.h>
#include <windows.h>
#include <wrl/client.h>
#endif

namespace pat::engine {

namespace {

#ifdef _WIN32
bool write_with_wic(const std::filesystem::path& path,
                    std::uint32_t width,
                    std::uint32_t height,
                    const std::vector<std::uint8_t>& bgr) {
    using Microsoft::WRL::ComPtr;
    // WIC needs COM on the calling thread; a mode mismatch (S_FALSE, RPC_E_CHANGED_MODE) is fine here.
    (void)CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
        return false;
    }
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> options;
    if (FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
        FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&frame, &options)) || FAILED(frame->Initialize(options.Get())) ||
        FAILED(frame->SetSize(width, height))) {
        return false;
    }
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&format)) || format != GUID_WICPixelFormat24bppBGR) {
        return false;
    }
    if (FAILED(frame->WritePixels(
            height, width * 3, static_cast<UINT>(bgr.size()), const_cast<BYTE*>(bgr.data()))) ||
        FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return false;
    }
    return true;
}
#endif

}  // namespace

bool write_png_file(const std::filesystem::path& path,
                    std::uint32_t width,
                    std::uint32_t height,
                    std::span<const std::uint8_t> rgba) {
    const std::size_t pixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (width == 0 || height == 0 || rgba.size() != pixels * 4) {
        return false;
    }
#ifdef _WIN32
    std::vector<std::uint8_t> bgr(pixels * 3);
    for (std::size_t i = 0; i < pixels; ++i) {
        bgr[i * 3] = rgba[i * 4 + 2];
        bgr[i * 3 + 1] = rgba[i * 4 + 1];
        bgr[i * 3 + 2] = rgba[i * 4];
    }
    if (write_with_wic(path, width, height, bgr)) {
        return true;
    }
#endif
    std::vector<std::uint8_t> rgb(pixels * 3);
    for (std::size_t i = 0; i < pixels; ++i) {
        rgb[i * 3] = rgba[i * 4];
        rgb[i * 3 + 1] = rgba[i * 4 + 1];
        rgb[i * 3 + 2] = rgba[i * 4 + 2];
    }
    return core::write_png_rgb(core::path_to_utf8(path), width, height, rgb);
}

}  // namespace pat::engine
