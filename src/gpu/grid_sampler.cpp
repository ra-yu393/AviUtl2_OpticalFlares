#include "grid_sampler.h"
#include "flare_renderer.h"
#include "shaders.h"
#include "../core/log.h"

#include <algorithm>
#include <cstring>

namespace flare {

namespace {
struct GridCB {
	int size[4];
	int opt[4];
	float val[4];
};
} // namespace

bool GridSampler::init(ID3D11Device* device) {
	if (device_.Get() == device) return !failed_;
	*this = GridSampler{};
	device_ = device;
	failed_ = true;
	const auto code = compile_shader(shaders::kGridHlsl, sizeof(shaders::kGridHlsl) - 1, "cs_grid", "cs_5_0");
	D3D11_BUFFER_DESC bd = {};
	bd.ByteWidth = sizeof(GridCB);
	bd.Usage = D3D11_USAGE_DEFAULT;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (!code || FAILED(device->CreateComputeShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &cs_)) || FAILED(device->CreateBuffer(&bd, nullptr, &cb_))) {
		FERR(L"絵を調べるためのシェーダーを用意できません");
		return false;
	}
	failed_ = false;
	return true;
}

bool GridSampler::plan(int w, int h) {
	if (w_ == w && h_ == h) return true;
	w_ = h_ = 0;
	D3D11_TEXTURE2D_DESC td = {};
	td.Width = static_cast<UINT>(w);
	td.Height = static_cast<UINT>(h);
	td.MipLevels = td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
	td.SampleDesc.Count = 1;
	td.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, grid_.ReleaseAndGetAddressOf())) || FAILED(device_->CreateUnorderedAccessView(grid_.Get(), nullptr, uav_.ReleaseAndGetAddressOf()))) return false;
	td.BindFlags = 0;
	td.Usage = D3D11_USAGE_STAGING;
	td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	if (FAILED(device_->CreateTexture2D(&td, nullptr, staging_.ReleaseAndGetAddressOf()))) return false;
	w_ = w;
	h_ = h;
	return true;
}

bool GridSampler::give_up(const wchar_t* why) {
	if (!warned_) FERR(L"絵を調べられません: %ls(%ux%u %ls)", why, asked_.Width, asked_.Height, dxgi_format_name(asked_.Format));
	warned_ = true; // 毎フレーム同じログを出さない
	return false;
}

bool GridSampler::start(ID3D11DeviceContext* ctx, ID3D11Texture2D* image, const GridRequest& request) {
	ComPtr<ID3D11Device> device;
	image->GetDevice(&device);
	if (!init(device.Get())) return false;
	D3D11_TEXTURE2D_DESC desc;
	image->GetDesc(&desc);
	asked_ = desc;
	if (desc.SampleDesc.Count != 1) return give_up(L"マルチサンプルの画像は読めません");
	int gw, gh;
	grid_size(static_cast<int>(desc.Width), static_cast<int>(desc.Height), request.short_side, &gw, &gh);
	if (!plan(gw, gh)) return give_up(L"作業用の画像を確保できません");

	// 本体の画像は描き込み先として使われていることがあるので、いつも写しから読む
	if (!copy_ || copy_desc_.Width != desc.Width || copy_desc_.Height != desc.Height || copy_desc_.Format != desc.Format) {
		D3D11_TEXTURE2D_DESC td = desc;
		td.MipLevels = td.ArraySize = 1;
		td.Usage = D3D11_USAGE_DEFAULT;
		td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		td.CPUAccessFlags = td.MiscFlags = 0;
		D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
		sd.Format = view_format(desc.Format);
		sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		sd.Texture2D.MipLevels = 1;
		copy_srv_.Reset();
		if (FAILED(device_->CreateTexture2D(&td, nullptr, copy_.ReleaseAndGetAddressOf())) || FAILED(device_->CreateShaderResourceView(copy_.Get(), &sd, &copy_srv_))) {
			copy_.Reset();
			return give_up(L"画像の写しを作れません");
		}
		copy_desc_ = desc;
	}
	ctx->CopySubresourceRegion(copy_.Get(), 0, 0, 0, 0, image, 0, nullptr);

	const float half = std::max(request.soft, 0.01f) * 0.5f;
	const GridCB cb = { { gw, gh, static_cast<int>(desc.Width), static_cast<int>(desc.Height) }, { static_cast<int>(request.value), request.opaque ? 1 : 0, 0, 0 }, { request.threshold - half, request.threshold + half, 0, 0 } };
	ctx->UpdateSubresource(cb_.Get(), 0, nullptr, &cb, 0, 0);
	ctx->CSSetShader(cs_.Get(), nullptr, 0);
	ctx->CSSetConstantBuffers(0, 1, cb_.GetAddressOf());
	ctx->CSSetShaderResources(0, 1, copy_srv_.GetAddressOf());
	ctx->CSSetUnorderedAccessViews(0, 1, uav_.GetAddressOf(), nullptr);
	ctx->Dispatch(static_cast<UINT>(gw + 7) / 8, static_cast<UINT>(gh + 7) / 8, 1);
	ID3D11UnorderedAccessView* no_uav = nullptr;
	ID3D11ShaderResourceView* no_srv = nullptr;
	ctx->CSSetUnorderedAccessViews(0, 1, &no_uav, nullptr);
	ctx->CSSetShaderResources(0, 1, &no_srv);

	ctx->CopyResource(staging_.Get(), grid_.Get());
	return true;
}

bool GridSampler::read(ID3D11DeviceContext* ctx, SampleGrid* out) {
	*out = SampleGrid{};
	D3D11_MAPPED_SUBRESOURCE m = {};
	if (FAILED(ctx->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &m))) return give_up(L"結果を読み取れません");
	out->w = w_;
	out->h = h_;
	out->cells.resize(static_cast<size_t>(w_) * static_cast<size_t>(h_) * 4);
	for (int y = 0; y < h_; y++) {
		std::memcpy(&out->cells[static_cast<size_t>(y) * static_cast<size_t>(w_) * 4], static_cast<const uint8_t*>(m.pData) + static_cast<size_t>(m.RowPitch) * static_cast<size_t>(y), static_cast<size_t>(w_) * 16);
	}
	ctx->Unmap(staging_.Get(), 0);
	return true;
}

} // namespace flare
