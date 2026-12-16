#include "d3d11_instanced_models.hpp"

#include <algorithm>
#include <cstring>
#include <string>

namespace pat::engine::d3d11 {

core::Result<void> InstancedModels::create(ID3D11Device* device, const Desc& desc) {
    using R = core::Result<void>;
    const std::size_t meshes = desc.meshes.size();
    const bool cpu_placed = desc.cpu_instance_capacity > 0;
    if (meshes == 0 || (!cpu_placed && desc.capacities.size() != meshes) || desc.vertices.empty() ||
        desc.indices.empty() || desc.instance_bytes == 0) {
        return R::err(core::Error{desc.error_base, std::string(desc.name) + ": no models to create"});
    }
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = static_cast<UINT>(desc.vertices.size_bytes());
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = desc.vertices.data();
    HRESULT hr = device->CreateBuffer(&bd, &init, &vb_);
    if (FAILED(hr)) {
        return R::err(make_error(desc.error_base, "model vertex buffer creation failed", hr));
    }
    bd.ByteWidth = static_cast<UINT>(desc.indices.size_bytes());
    bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
    init.pSysMem = desc.indices.data();
    hr = device->CreateBuffer(&bd, &init, &ib_);
    if (FAILED(hr)) {
        return R::err(make_error(desc.error_base + 1, "model index buffer creation failed", hr));
    }

    // Regions of the instance buffer and the initial draw arguments (instance counts 0).
    args_init_.assign(meshes * kArgsPerDraw, 0U);
    offsets_.assign(meshes, 0U);
    UINT total = 0;
    for (std::size_t m = 0; m < meshes; ++m) {
        const ModelMeshRange& range = desc.meshes[m];
        UINT* args = &args_init_[m * kArgsPerDraw];
        args[0] = range.index_count;
        args[1] = 0;  // instance count: counted by the placement pass
        args[2] = range.first_index;
        args[3] = static_cast<UINT>(range.base_vertex);
        args[4] = 0;
        offsets_[m] = total;
        if (!cpu_placed) {
            total += std::max<UINT>(desc.capacities[m], 1U);
        }
    }

    if (cpu_placed) {
        bd = {};
        bd.ByteWidth = desc.instance_bytes * desc.cpu_instance_capacity;
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        hr = device->CreateBuffer(&bd, nullptr, &instances_);
        if (FAILED(hr)) {
            return R::err(make_error(desc.error_base + 2, "model instance buffer creation failed", hr));
        }
        cpu_capacity_ = desc.cpu_instance_capacity;
        cpu_stride_ = desc.instance_bytes;
        bytes_ = bd.ByteWidth + desc.vertices.size_bytes() + desc.indices.size_bytes();
        return R::ok();
    }

    bd = {};
    bd.ByteWidth = desc.instance_bytes * total;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
    bd.StructureByteStride = desc.instance_bytes;
    hr = device->CreateBuffer(&bd, nullptr, &instances_);
    if (FAILED(hr)) {
        return R::err(make_error(desc.error_base + 2, "model instance buffer creation failed", hr));
    }
    D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};
    ud.Format = DXGI_FORMAT_UNKNOWN;
    ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = total;
    hr = device->CreateUnorderedAccessView(instances_.Get(), &ud, &instance_uav_);
    if (FAILED(hr)) {
        return R::err(make_error(desc.error_base + 3, "model instance view creation failed", hr));
    }
    srvs_.assign(meshes, nullptr);
    for (std::size_t m = 0; m < meshes; ++m) {
        D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
        sd.Format = DXGI_FORMAT_UNKNOWN;
        sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        sd.Buffer.FirstElement = offsets_[m];
        sd.Buffer.NumElements = std::max<UINT>(desc.capacities[m], 1U);
        hr = device->CreateShaderResourceView(instances_.Get(), &sd, &srvs_[m]);
        if (FAILED(hr)) {
            return R::err(make_error(desc.error_base + 3, "model instance view creation failed", hr));
        }
    }

    const auto args_bytes = static_cast<UINT>(args_init_.size() * sizeof(UINT));
    bd = {};
    bd.ByteWidth = args_bytes;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    bd.MiscFlags = D3D11_RESOURCE_MISC_DRAWINDIRECT_ARGS | D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
    hr = device->CreateBuffer(&bd, nullptr, &args_);
    if (FAILED(hr)) {
        return R::err(make_error(desc.error_base + 4, "model argument buffer creation failed", hr));
    }
    ud = {};
    ud.Format = DXGI_FORMAT_R32_TYPELESS;
    ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    ud.Buffer.NumElements = args_bytes / 4U;
    ud.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
    hr = device->CreateUnorderedAccessView(args_.Get(), &ud, &args_uav_);
    if (FAILED(hr)) {
        args_.Reset();
        return R::err(make_error(desc.error_base + 4, "model argument view creation failed", hr));
    }
    bd = {};
    bd.ByteWidth = args_bytes;
    bd.Usage = D3D11_USAGE_STAGING;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (desc.keep_statistics) {
        for (ComPtr<ID3D11Buffer>& staging : stats_) {
            hr = device->CreateBuffer(&bd, nullptr, &staging);
            if (FAILED(hr)) {
                args_.Reset();
                return R::err(make_error(desc.error_base + 4, "model statistics buffer creation failed", hr));
            }
        }
    }
    bytes_ = static_cast<std::size_t>(desc.instance_bytes) * total + desc.vertices.size_bytes() +
             desc.indices.size_bytes();
    return R::ok();
}

void InstancedModels::reset(ID3D11DeviceContext* ctx) {
    ctx->UpdateSubresource(args_.Get(), 0, nullptr, args_init_.data(), 0, 0);
}

void InstancedModels::bind_mesh(ID3D11DeviceContext* ctx,
                                ID3D11InputLayout* layout,
                                ID3D11VertexShader* vs,
                                ID3D11PixelShader* ps) {
    const UINT stride = sizeof(ModelVertex);
    const UINT offset = 0;
    ID3D11Buffer* vb = vb_.Get();
    ctx->IASetInputLayout(layout);
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
    ctx->IASetIndexBuffer(ib_.Get(), DXGI_FORMAT_R16_UINT, 0);
    ctx->VSSetShader(vs, nullptr, 0);
    ctx->PSSetShader(ps, nullptr, 0);
}

void InstancedModels::draw(ID3D11DeviceContext* ctx,
                           ID3D11InputLayout* layout,
                           ID3D11VertexShader* vs,
                           ID3D11PixelShader* ps,
                           UINT srv_slot) {
    bind_mesh(ctx, layout, vs, ps);
    for (std::size_t m = 0; m < srvs_.size(); ++m) {
        ID3D11ShaderResourceView* srv = srvs_[m].Get();
        ctx->VSSetShaderResources(srv_slot, 1, &srv);
        ctx->DrawIndexedInstancedIndirect(args_.Get(), static_cast<UINT>(m) * kArgsPerDraw * 4U);
    }
    ID3D11ShaderResourceView* none = nullptr;
    ctx->VSSetShaderResources(srv_slot, 1, &none);

    if (stats_[0]) {
        const std::size_t slot = stats_frame_ % kStatsLag;
        ctx->CopyResource(stats_[slot].Get(), args_.Get());
        stats_filled_[slot] = true;
        stats_age_[slot] = stats_frame_;
        ++stats_frame_;
    }
}

void InstancedModels::draw_quads(ID3D11DeviceContext* ctx,
                                 ID3D11Buffer* scratch,
                                 UINT srv_slot,
                                 std::size_t first_mesh) {
    for (std::size_t m = first_mesh; m < srvs_.size(); ++m) {
        const UINT offset = (static_cast<UINT>(m) * kArgsPerDraw + 1U) * 4U;
        const D3D11_BOX count{offset, 0, 0, offset + 4U, 1, 1};
        ctx->CopySubresourceRegion(scratch, 0, 4, 0, 0, args_.Get(), 0, &count);
        ID3D11ShaderResourceView* srv = srvs_[m].Get();
        ctx->VSSetShaderResources(srv_slot, 1, &srv);
        ctx->DrawInstancedIndirect(scratch, 0);
    }
    ID3D11ShaderResourceView* none = nullptr;
    ctx->VSSetShaderResources(srv_slot, 1, &none);
}

UINT InstancedModels::upload_cpu(ID3D11DeviceContext* ctx, std::span<const std::byte> instances) {
    if (cpu_capacity_ == 0 || instances.empty() || instances.size_bytes() % cpu_stride_ != 0 ||
        instances.size_bytes() / cpu_stride_ > cpu_capacity_) {
        return 0;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(instances_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
        return 0;
    }
    std::memcpy(mapped.pData, instances.data(), instances.size_bytes());
    ctx->Unmap(instances_.Get(), 0);
    return static_cast<UINT>(instances.size_bytes() / cpu_stride_);
}

void InstancedModels::draw_cpu(ID3D11DeviceContext* ctx,
                               ID3D11InputLayout* layout,
                               ID3D11VertexShader* vs,
                               ID3D11PixelShader* ps,
                               std::size_t mesh,
                               UINT count) {
    if (count == 0 || count > cpu_capacity_ || mesh >= mesh_count()) {
        return;
    }
    bind_mesh(ctx, layout, vs, ps);
    const UINT offset = 0;
    ID3D11Buffer* vb = instances_.Get();
    ctx->IASetVertexBuffers(1, 1, &vb, &cpu_stride_, &offset);
    const UINT* args = &args_init_[mesh * kArgsPerDraw];
    ctx->DrawIndexedInstanced(args[0], count, args[2], static_cast<INT>(args[3]), 0);
}

std::size_t InstancedModels::instance_count(ID3D11DeviceContext* ctx) const {
    std::size_t best = kStatsLag;
    for (std::size_t i = 0; i < kStatsLag; ++i) {
        if (stats_filled_[i] && (best == kStatsLag || stats_age_[i] > stats_age_[best])) {
            best = i;
        }
    }
    for (std::size_t tries = 0; tries < kStatsLag && best != kStatsLag; ++tries) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(ctx->Map(stats_[best].Get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped))) {
            const auto* args = static_cast<const UINT*>(mapped.pData);
            std::size_t count = 0;
            for (std::size_t m = 0; m < mesh_count(); ++m) {
                count += args[m * kArgsPerDraw + 1];
            }
            ctx->Unmap(stats_[best].Get(), 0);
            last_count_ = count;
            return last_count_;
        }
        // Still drawing: try the next older copy.
        std::size_t older = kStatsLag;
        for (std::size_t i = 0; i < kStatsLag; ++i) {
            if (stats_filled_[i] && stats_age_[i] < stats_age_[best] &&
                (older == kStatsLag || stats_age_[i] > stats_age_[older])) {
                older = i;
            }
        }
        best = older;
    }
    return last_count_;
}

std::span<const D3D11_INPUT_ELEMENT_DESC> InstancedModels::input_layout() {
    static const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    return elements;
}

}  // namespace pat::engine::d3d11
