#include "drag_source.h"
#include "../core/log.h"

#include <ole2.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

namespace flare::ui {

namespace {

class DropSource : public IDropSource {
public:
	virtual ~DropSource() = default;
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
		if (riid == IID_IUnknown || riid == IID_IDropSource) {
			*ppv = static_cast<IDropSource*>(this);
			AddRef();
			return S_OK;
		}
		*ppv = nullptr;
		return E_NOINTERFACE;
	}
	ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }
	ULONG STDMETHODCALLTYPE Release() override {
		const ULONG r = InterlockedDecrement(&ref_);
		if (r == 0) delete this;
		return r;
	}
	HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
		if (escape) return DRAGDROP_S_CANCEL;
		if (!(keys & MK_LBUTTON)) return DRAGDROP_S_DROP;
		return S_OK;
	}
	HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

private:
	LONG ref_ = 1;
};

} // namespace

HRESULT drag_file(const std::wstring& path, DWORD* effect) {
	*effect = DROPEFFECT_NONE;
	// 本体のメインスレッドは OLE 初期化済みのはず。違えばここで分かる
	const HRESULT init = OleInitialize(nullptr);
	if (FAILED(init)) {
		FERR(L"OleInitialize に失敗 hr=0x%08X(スレッドがMTAの可能性)", static_cast<unsigned>(init));
		return init;
	}
	Microsoft::WRL::ComPtr<IShellItem> item;
	HRESULT hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
	Microsoft::WRL::ComPtr<IDataObject> data;
	if (SUCCEEDED(hr)) hr = item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data));
	if (FAILED(hr)) {
		FERR(L"ドラッグ用のデータオブジェクトを作れません hr=0x%08X", static_cast<unsigned>(hr));
		OleUninitialize();
		return hr;
	}
	auto* source = new DropSource();
	hr = DoDragDrop(data.Get(), source, DROPEFFECT_COPY | DROPEFFECT_LINK, effect);
	source->Release();
	OleUninitialize();
	return hr;
}

} // namespace flare::ui
