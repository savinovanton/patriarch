#include "d3d11_ui_renderer.hpp"

#include "pat/core/log.hpp"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Vertex.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <optional>
#include <vector>

#include "../ui_render_pass.hpp"
#include "d3d11_common.hpp"

// Defined in the generated embedded_shaders.cpp (the contents of shaders/ui.hlsl).
namespace pat::engine::embedded {
extern const char* const kUiHlsl;
}

namespace pat::engine {

namespace {

using namespace d3d11;

// Must match UiConstants in ui.hlsl.
struct UiCB {
    float transform[16];
    float translation[2];
    float viewport[2];
};
static_assert(sizeof(UiCB) % 16 == 0, "constant buffers are 16-byte aligned");

// RmlUi keeps both spans immutable until ReleaseGeometry. Only a submitted draw's copy
// has to survive if the client releases a handle before the end of the render pass.
struct CompiledGeometry {
    Rml::Span<const Rml::Vertex> vertices;
    Rml::Span<const int> indices;
};

struct Draw {
    ComPtr<ID3D11ShaderResourceView> texture;
    std::optional<Rml::Rectanglei> clip;
    UINT first;
    UINT count;
};

struct Stream {
    ComPtr<ID3D11Buffer> buffer;
    UINT capacity = 0;
};

// Flush large documents in bounded chunks. A single larger mesh may still draw on its own.
constexpr std::size_t kStreamChunkBytes = 1024 * 1024;
constexpr auto kMaxBytes = (std::numeric_limits<UINT>::max)();

struct Texture {
    ComPtr<ID3D11ShaderResourceView> view;
};

/// Decodes an image file (PNG, JPEG, ...) with the Windows Imaging Component into premultiplied RGBA8,
/// the format the UI shader expects. Returns false and leaves the outputs untouched on any failure.
bool decode_image_file(const std::string& utf8_path, std::vector<Rml::byte>& pixels, Rml::Vector2i& size) {
    // WIC needs COM on the calling thread; a mode mismatch (S_FALSE, RPC_E_CHANGED_MODE) is fine here.
    (void)CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(
            CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) {
        return false;
    }
    const std::wstring wide = utf8_to_wide(utf8_path);
    if (wide.empty()) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromFilename(
            wide.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) {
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
    UINT w = 0;
    UINT h = 0;
    if (FAILED(converter->GetSize(&w, &h)) || w == 0 || h == 0 || w > 16384 || h > 16384) {
        return false;
    }
    std::vector<Rml::byte> out(static_cast<std::size_t>(w) * h * 4);
    if (FAILED(converter->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.size()), out.data()))) {
        return false;
    }
    pixels = std::move(out);
    size = {static_cast<int>(w), static_cast<int>(h)};
    return true;
}

class D3D11UiRenderer final : public Rml::RenderInterface, public UiRenderPass {
public:
    explicit D3D11UiRenderer(const D3D11Shared& shared) : shared_(shared) {}

    [[nodiscard]] core::Result<void> init() {
        ShaderSource source({}, "ui.hlsl", embedded::kUiHlsl);
        auto text = source.load();
        if (!text) {
            return core::Result<void>::err(text.error());
        }
        auto vs_blob = compile_hlsl(text.value(), "ui.hlsl", "vs_main", "vs_5_0");
        if (!vs_blob) {
            return core::Result<void>::err(vs_blob.error());
        }
        auto ps_blob = compile_hlsl(text.value(), "ui.hlsl", "ps_main", "ps_5_0");
        if (!ps_blob) {
            return core::Result<void>::err(ps_blob.error());
        }
        auto* device = shared_.device.Get();
        HRESULT hr = device->CreateVertexShader(
            vs_blob.value()->GetBufferPointer(), vs_blob.value()->GetBufferSize(), nullptr, &vs_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(70, "UI vertex shader creation failed", hr));
        }
        hr = device->CreatePixelShader(
            ps_blob.value()->GetBufferPointer(), ps_blob.value()->GetBufferSize(), nullptr, &ps_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(71, "UI pixel shader creation failed", hr));
        }
        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            {"POSITION",
             0,
             DXGI_FORMAT_R32G32_FLOAT,
             0,
             offsetof(Rml::Vertex, position),
             D3D11_INPUT_PER_VERTEX_DATA,
             0},
            {"COLOR",
             0,
             DXGI_FORMAT_R8G8B8A8_UNORM,
             0,
             offsetof(Rml::Vertex, colour),
             D3D11_INPUT_PER_VERTEX_DATA,
             0},
            {"TEXCOORD",
             0,
             DXGI_FORMAT_R32G32_FLOAT,
             0,
             offsetof(Rml::Vertex, tex_coord),
             D3D11_INPUT_PER_VERTEX_DATA,
             0},
        };
        hr = device->CreateInputLayout(
            elements, 3, vs_blob.value()->GetBufferPointer(), vs_blob.value()->GetBufferSize(), &layout_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(72, "UI input layout creation failed", hr));
        }

        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth = sizeof(UiCB);
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = device->CreateBuffer(&bd, nullptr, &constants_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(73, "UI constant buffer creation failed", hr));
        }

        D3D11_BLEND_DESC bld{};
        bld.RenderTarget[0].BlendEnable = TRUE;
        bld.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;  // premultiplied alpha
        bld.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bld.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bld.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bld.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        bld.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bld.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = device->CreateBlendState(&bld, &blend_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(74, "UI blend state creation failed", hr));
        }

        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID;
        rd.CullMode = D3D11_CULL_NONE;
        rd.DepthClipEnable = FALSE;
        rd.ScissorEnable = TRUE;
        hr = device->CreateRasterizerState(&rd, &raster_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(75, "UI rasterizer state creation failed", hr));
        }

        D3D11_DEPTH_STENCIL_DESC dd{};
        dd.DepthEnable = FALSE;
        hr = device->CreateDepthStencilState(&dd, &depth_off_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(76, "UI depth state creation failed", hr));
        }

        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        hr = device->CreateSamplerState(&sd, &sampler_);
        if (FAILED(hr)) {
            return core::Result<void>::err(make_error(77, "UI sampler creation failed", hr));
        }

        // 1x1 white texture for untextured geometry.
        const std::uint32_t white = 0xFFFFFFFFU;
        auto tex = make_texture(reinterpret_cast<const Rml::byte*>(&white), {1, 1});
        if (tex == 0) {
            return core::Result<void>::err(core::Error{78, "UI white texture creation failed"});
        }
        white_ = reinterpret_cast<Texture*>(tex);
        return core::Result<void>::ok();
    }

    ~D3D11UiRenderer() override { delete white_; }

    void render_context(Rml::Context& context) override {
        // Only this pass owns the immediate context. The map or quads may change it between passes.
        in_pass_ = true;
        context.Render();
        flush();
        in_pass_ = false;
    }

    // ---------------------------------------------------------------- Rml::RenderInterface

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices,
                                                Rml::Span<const int> indices) override {
        // TRIANGLELIST ignores an incomplete tail. Do not join it to the next mesh.
        indices = {indices.data(), indices.size() / 3 * 3};
        if (vertices.size() == 0 || indices.size() == 0 ||
            vertices.size() > kMaxBytes / sizeof(Rml::Vertex) || indices.size() > kMaxBytes / sizeof(UINT))
            return 0;
        return reinterpret_cast<Rml::CompiledGeometryHandle>(new CompiledGeometry{vertices, indices});
    }

    void RenderGeometry(Rml::CompiledGeometryHandle handle,
                        Rml::Vector2f translation,
                        Rml::TextureHandle texture) override {
        auto* geometry = reinterpret_cast<CompiledGeometry*>(handle);
        auto* tex = texture != 0 ? reinterpret_cast<Texture*>(texture) : white_;
        if (geometry == nullptr || tex == nullptr || shared_.target_size == nullptr) {
            return;
        }
        if (vertices_.size() + geometry->vertices.size() > kStreamChunkBytes / sizeof(Rml::Vertex) ||
            indices_.size() + geometry->indices.size() > kStreamChunkBytes / sizeof(UINT))
            flush();

        const auto first = static_cast<UINT>(indices_.size());
        const auto base = static_cast<UINT>(vertices_.size());
        for (auto vertex : geometry->vertices) {
            // The shader adds translation before applying the optional 4x4 transformation.
            vertex.position += translation;
            vertices_.push_back(vertex);
        }
        for (const int index : geometry->indices)
            indices_.push_back(base + static_cast<UINT>(index));

        // Preserve painter order. Only adjacent primitives with identical bindings may coalesce.
        const auto clip = scissor_enabled_ ? std::optional{scissor_} : std::nullopt;
        if (draws_.empty() || draws_.back().texture.Get() != tex->view.Get() || draws_.back().clip != clip)
            draws_.push_back({tex->view, clip, first, 0});
        draws_.back().count += static_cast<UINT>(geometry->indices.size());
        if (!in_pass_)
            flush();
    }

    void ReleaseGeometry(Rml::CompiledGeometryHandle handle) override {
        delete reinterpret_cast<CompiledGeometry*>(handle);
    }

    Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source) override {
        std::vector<Rml::byte> pixels;
        Rml::Vector2i size{};
        if (!decode_image_file(source, pixels, size)) {
            PAT_LOG_WARN(kLogCat, "cannot load UI image '{}'", source);
            return 0;
        }
        const Rml::TextureHandle handle = make_texture(pixels.data(), size);
        if (handle != 0) {
            texture_dimensions = size;
        }
        return handle;
    }

    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) override {
        if (source.size() <
            static_cast<std::size_t>(dimensions.x) * static_cast<std::size_t>(dimensions.y) * 4) {
            return 0;
        }
        return make_texture(source.data(), dimensions);
    }

    void ReleaseTexture(Rml::TextureHandle texture) override { delete reinterpret_cast<Texture*>(texture); }

    void EnableScissorRegion(bool enable) override { scissor_enabled_ = enable; }

    void SetScissorRegion(Rml::Rectanglei region) override { scissor_ = region; }

    void SetTransform(const Rml::Matrix4f* transform) override {
        const auto next = transform ? *transform : Rml::Matrix4f::Identity();
        if (next != transform_) {
            flush();
            transform_ = next;
        }
    }

private:
    bool upload(Stream& stream, UINT flags, const auto& data) {
        const auto bytes = static_cast<UINT>(data.size() * sizeof(data.front()));
        if (stream.capacity < bytes) {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth =
                std::max(bytes, stream.capacity <= kStreamChunkBytes / 2 ? stream.capacity * 2 : bytes);
            desc.Usage = D3D11_USAGE_DYNAMIC;
            desc.BindFlags = flags;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            ComPtr<ID3D11Buffer> buffer;
            if (FAILED(shared_.device->CreateBuffer(&desc, nullptr, &buffer))) {
                if (desc.ByteWidth == bytes)
                    return false;
                desc.ByteWidth = bytes;
                if (FAILED(shared_.device->CreateBuffer(&desc, nullptr, &buffer)))
                    return false;
            }
            stream.buffer = std::move(buffer);
            stream.capacity = desc.ByteWidth;
        }
        auto* ctx = shared_.context.Get();
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(stream.buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
            return false;
        std::memcpy(mapped.pData, data.data(), bytes);
        ctx->Unmap(stream.buffer.Get(), 0);
        return true;
    }

    void flush() {
        if (draws_.empty())
            return;
        submit();
        vertices_.clear();
        indices_.clear();
        draws_.clear();
    }

    void submit() {
        if (!upload(vertex_stream_, D3D11_BIND_VERTEX_BUFFER, vertices_) ||
            !upload(index_stream_, D3D11_BIND_INDEX_BUFFER, indices_))
            return;

        auto* ctx = shared_.context.Get();
        UiCB cb{};
        std::memcpy(cb.transform, transform_.data(), sizeof(cb.transform));
        cb.viewport[0] = static_cast<float>(std::max(shared_.target_size->w, 1));
        cb.viewport[1] = static_cast<float>(std::max(shared_.target_size->h, 1));
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(ctx->Map(constants_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
            return;
        std::memcpy(mapped.pData, &cb, sizeof(cb));
        ctx->Unmap(constants_.Get(), 0);

        bind_state();
        if (shared_.invalidate_pipeline != nullptr)
            *shared_.invalidate_pipeline = true;
        const UINT stride = sizeof(Rml::Vertex);
        const UINT offset = 0;
        ID3D11Buffer* vb = vertex_stream_.buffer.Get();
        ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
        ctx->IASetIndexBuffer(index_stream_.buffer.Get(), DXGI_FORMAT_R32_UINT, 0);
        const Draw* previous = nullptr;
        for (const auto& draw : draws_) {
            if (!previous || draw.clip != previous->clip) {
                if (draw.clip)
                    apply_scissor(*draw.clip);
                else
                    apply_scissor_full();
            }
            if (!previous || draw.texture.Get() != previous->texture.Get()) {
                auto* srv = draw.texture.Get();
                ctx->PSSetShaderResources(0, 1, &srv);
            }
            ctx->DrawIndexed(draw.count, draw.first, 0);
            previous = &draw;
        }
    }

    Rml::TextureHandle make_texture(const Rml::byte* data, Rml::Vector2i dimensions) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(dimensions.x);
        td.Height = static_cast<UINT>(dimensions.y);
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = data;
        init.SysMemPitch = static_cast<UINT>(dimensions.x) * 4U;
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(shared_.device->CreateTexture2D(&td, &init, &tex))) {
            return 0;
        }
        auto texture = std::make_unique<Texture>();
        if (FAILED(shared_.device->CreateShaderResourceView(tex.Get(), nullptr, &texture->view))) {
            return 0;
        }
        return reinterpret_cast<Rml::TextureHandle>(texture.release());
    }

    void bind_state() {
        auto* ctx = shared_.context.Get();
        ctx->IASetInputLayout(layout_.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs_.Get(), nullptr, 0);
        ctx->PSSetShader(ps_.Get(), nullptr, 0);
        ID3D11Buffer* cb = constants_.Get();
        ctx->VSSetConstantBuffers(0, 1, &cb);
        ID3D11SamplerState* sampler = sampler_.Get();
        ctx->PSSetSamplers(0, 1, &sampler);
        const float blend_factor[4] = {0, 0, 0, 0};
        ctx->OMSetBlendState(blend_.Get(), blend_factor, 0xFFFFFFFFu);
        ctx->OMSetDepthStencilState(depth_off_.Get(), 0);
        ctx->RSSetState(raster_.Get());
    }

    void apply_scissor(Rml::Rectanglei r) {
        const D3D11_RECT rect{r.Left(), r.Top(), r.Right(), r.Bottom()};
        shared_.context->RSSetScissorRects(1, &rect);
    }

    void apply_scissor_full() {
        if (shared_.target_size == nullptr) {
            return;
        }
        const D3D11_RECT rect{0, 0, std::max(shared_.target_size->w, 0), std::max(shared_.target_size->h, 0)};
        shared_.context->RSSetScissorRects(1, &rect);
    }

    D3D11Shared shared_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11Buffer> constants_;
    ComPtr<ID3D11BlendState> blend_;
    ComPtr<ID3D11RasterizerState> raster_;
    ComPtr<ID3D11DepthStencilState> depth_off_;
    ComPtr<ID3D11SamplerState> sampler_;
    Texture* white_ = nullptr;

    bool in_pass_ = false;
    Stream vertex_stream_;
    Stream index_stream_;
    std::vector<Rml::Vertex> vertices_;
    std::vector<UINT> indices_;
    std::vector<Draw> draws_;
    bool scissor_enabled_ = false;
    Rml::Rectanglei scissor_;
    Rml::Matrix4f transform_ = Rml::Matrix4f::Identity();
};

}  // namespace

core::Result<std::unique_ptr<Rml::RenderInterface>> create_d3d11_ui_renderer(const D3D11Shared& shared) {
    auto renderer = std::make_unique<D3D11UiRenderer>(shared);
    if (auto r = renderer->init(); !r) {
        return core::Result<std::unique_ptr<Rml::RenderInterface>>::err(r.error());
    }
    return core::Result<std::unique_ptr<Rml::RenderInterface>>::ok(std::move(renderer));
}

}  // namespace pat::engine
