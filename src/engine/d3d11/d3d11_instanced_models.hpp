#pragma once

// Instanced procedural models of the map drawn by indirect draws (E5-A8 trees, E5-A11 buildings): the model
// meshes in one vertex and one index buffer, an instance buffer with one region per mesh that a placement
// compute pass appends to, and the DrawIndexedInstancedIndirect arguments it counts into (one draw per
// mesh). Staging copies of the arguments give the instance count back a few frames late, never waiting.
// Small CPU-placed groups share the meshes and use a dynamic vertex stream and direct instanced draws.
// Internal to the Direct3D 11 backend.

#include "pat/core/result.hpp"
#include "pat/engine/model_mesh.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "d3d11_common.hpp"

namespace pat::engine::d3d11 {

inline constexpr UINT kArgsPerDraw = 5;  // D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS

class InstancedModels {
public:
    struct Desc {
        std::span<const ModelVertex> vertices;
        std::span<const std::uint16_t> indices;
        std::span<const ModelMeshRange> meshes;
        /// Most instances of each GPU-placed mesh (the size of its region); one value per mesh.
        std::span<const std::uint32_t> capacities;
        std::uint32_t instance_bytes = 32;
        /// With CPU placement, all meshes share this capacity instead of per-mesh GPU regions.
        std::uint32_t cpu_instance_capacity = 0;
        /// Error codes: vertex buffer, index buffer, instances, views, arguments = error_base + 0..4.
        int error_base = 0;
        const char* name = "model";
        bool keep_statistics = true;
    };

    [[nodiscard]] core::Result<void> create(ID3D11Device* device, const Desc& desc);
    [[nodiscard]] bool ready() const noexcept { return args_ != nullptr || cpu_capacity_ != 0; }
    [[nodiscard]] std::size_t mesh_count() const noexcept { return args_init_.size() / kArgsPerDraw; }
    /// First instance of each mesh's region in the instance buffer.
    [[nodiscard]] std::span<const std::uint32_t> offsets() const noexcept { return offsets_; }
    [[nodiscard]] std::size_t byte_size() const noexcept { return bytes_; }

    /// Zeroes the instance counts before the placement pass.
    void reset(ID3D11DeviceContext* ctx);
    /// u0 = the instances, u1 = the draw arguments (raw).
    [[nodiscard]] ID3D11UnorderedAccessView* instance_uav() const noexcept { return instance_uav_.Get(); }
    [[nodiscard]] ID3D11UnorderedAccessView* args_uav() const noexcept { return args_uav_.Get(); }

    /// One indirect draw per mesh with its region bound to the vertex shader at `srv_slot`; then keeps a
    /// copy of the arguments for instance_count().
    void draw(ID3D11DeviceContext* ctx,
              ID3D11InputLayout* layout,
              ID3D11VertexShader* vs,
              ID3D11PixelShader* ps,
              UINT srv_slot);

    /// One six-vertex quad for every placed instance from first_mesh onward. Only the GPU count is copied
    /// to the caller's {6, count, 0, 0} scratch arguments; the placement buffer stays shared.
    void draw_quads(ID3D11DeviceContext* ctx, ID3D11Buffer* scratch, UINT srv_slot, std::size_t first_mesh);

    /// Uploads packed instances before the render passes. Returns the uploaded instance count.
    [[nodiscard]] UINT upload_cpu(ID3D11DeviceContext* ctx, std::span<const std::byte> instances);

    /// Draws one mesh from the uploaded CPU instance stream, bound at vertex slot 1.
    void draw_cpu(ID3D11DeviceContext* ctx,
                  ID3D11InputLayout* layout,
                  ID3D11VertexShader* vs,
                  ID3D11PixelShader* ps,
                  std::size_t mesh,
                  UINT count);

    /// Instances of the newest finished GPU-placed frame (0 before any).
    [[nodiscard]] std::size_t instance_count(ID3D11DeviceContext* ctx) const;

    /// The input layout of ModelVertex (ModelVertexIn in terrain.hlsl).
    [[nodiscard]] static std::span<const D3D11_INPUT_ELEMENT_DESC> input_layout();

private:
    void bind_mesh(ID3D11DeviceContext* ctx,
                   ID3D11InputLayout* layout,
                   ID3D11VertexShader* vs,
                   ID3D11PixelShader* ps);

    static constexpr std::size_t kStatsLag = 3;  // staging copies of the draw arguments in flight

    ComPtr<ID3D11Buffer> vb_;
    ComPtr<ID3D11Buffer> ib_;
    ComPtr<ID3D11Buffer> instances_;
    UINT cpu_capacity_ = 0;
    UINT cpu_stride_ = 0;
    ComPtr<ID3D11UnorderedAccessView> instance_uav_;
    std::vector<ComPtr<ID3D11ShaderResourceView>> srvs_;
    ComPtr<ID3D11Buffer> args_;
    ComPtr<ID3D11UnorderedAccessView> args_uav_;
    std::vector<UINT> args_init_;
    std::vector<std::uint32_t> offsets_;
    std::size_t bytes_ = 0;
    std::array<ComPtr<ID3D11Buffer>, kStatsLag> stats_;
    std::array<bool, kStatsLag> stats_filled_{};
    std::array<std::uint64_t, kStatsLag> stats_age_{};
    std::uint64_t stats_frame_ = 0;
    mutable std::size_t last_count_ = 0;
};

}  // namespace pat::engine::d3d11
