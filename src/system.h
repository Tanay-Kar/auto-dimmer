#pragma once
#include "app.h"

void SaveInt(const wchar_t* key, int v);
struct Backlight {
    ComPtr<IWbemServices> svc;
    ComPtr<IWbemClassObject> args;
    _variant_t path;

    bool Init() {
        ComPtr<IWbemLocator> loc;
        if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&loc)))) return false;
        if (FAILED(loc->ConnectServer(_bstr_t(L"ROOT\\WMI"), nullptr, nullptr, nullptr,
                                      0, nullptr, nullptr, &svc))) return false;
        return SUCCEEDED(CoSetProxyBlanket(svc.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE,
            nullptr, RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE));
    }
    ComPtr<IWbemClassObject> First(const wchar_t* query) {
        ComPtr<IEnumWbemClassObject> e;
        ComPtr<IWbemClassObject> obj;
        ULONG n = 0;
        if (SUCCEEDED(svc->ExecQuery(_bstr_t(L"WQL"), _bstr_t(query),
                                     WBEM_FLAG_FORWARD_ONLY, nullptr, &e)))
            e->Next(2000, 1, &obj, &n);
        return obj;
    }
    int Get() {
        auto o = First(L"SELECT * FROM WmiMonitorBrightness WHERE Active=TRUE");
        _variant_t v;
        if (!o || FAILED(o->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr))) return -1;
        return v.vt == VT_UI1 ? v.bVal : -1;
    }
    bool Prepare() {
        auto o = First(L"SELECT * FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
        ComPtr<IWbemClassObject> cls, sig;
        return o && SUCCEEDED(o->Get(L"__PATH", 0, &path, nullptr, nullptr)) &&
            SUCCEEDED(svc->GetObject(_bstr_t(L"WmiMonitorBrightnessMethods"), 0, nullptr,
                                     &cls, nullptr)) &&
            SUCCEEDED(cls->GetMethod(L"WmiSetBrightness", 0, &sig, nullptr)) &&
            SUCCEEDED(sig->SpawnInstance(0, &args));
    }
    bool Set(int level) {
        if (!args && !Prepare()) return false;
        _variant_t timeout(0L), value((BYTE)level);
        args->Put(L"Timeout", 0, &timeout, 0);
        args->Put(L"Brightness", 0, &value, 0);
        bool ok = SUCCEEDED(svc->ExecMethod(path.bstrVal, _bstr_t(L"WmiSetBrightness"), 0,
                                            nullptr, args.Get(), nullptr, nullptr));
        if (!ok) args.Reset();
        return ok;
    }
};
std::wstring InternalDisplayName();
struct Capture {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dup;
    ComPtr<ID3D11Texture2D> mips, staging;
    ComPtr<ID3D11ShaderResourceView> srv;
    UINT level = 0;
    bool fresh = true;

    void Reset() { *this = Capture(); }

    Status Init() {
        Reset();
        std::wstring name = InternalDisplayName();
        ComPtr<IDXGIFactory1> factory;
        if (name.empty() || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return NO_CAPTURE;
        ComPtr<IDXGIAdapter1> ad;
        for (UINT a = 0; factory->EnumAdapters1(a, &ad) == S_OK; a++) {
            ComPtr<IDXGIOutput> out;
            for (UINT o = 0; ad->EnumOutputs(o, &out) == S_OK; o++) {
                DXGI_OUTPUT_DESC d;
                out->GetDesc(&d);
                if (name != d.DeviceName) continue;
                ComPtr<IDXGIOutput6> o6;
                DXGI_OUTPUT_DESC1 d1;
                if (SUCCEEDED(out.As(&o6)) && SUCCEEDED(o6->GetDesc1(&d1)) &&
                    d1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) return HDR;
                ComPtr<IDXGIOutput1> o1;
                if (FAILED(out.As(&o1)) ||
                    FAILED(D3D11CreateDevice(ad.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                        nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, &ctx)) ||
                    FAILED(o1->DuplicateOutput(dev.Get(), &dup))) return NO_CAPTURE;
                return ACTIVE;
            }
        }
        return NO_CAPTURE;
    }

    bool MakeTextures(const D3D11_TEXTURE2D_DESC& src) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = src.Width; d.Height = src.Height; d.Format = src.Format;
        d.ArraySize = 1; d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (FAILED(dev->CreateTexture2D(&d, nullptr, &mips)) ||
            FAILED(dev->CreateShaderResourceView(mips.Get(), nullptr, &srv))) return false;
        for (level = 0; (src.Width >> level) > 64; level++) {}
        d.Width = std::max(1u, src.Width >> level);
        d.Height = std::max(1u, src.Height >> level);
        d.MipLevels = 1; d.BindFlags = 0; d.MiscFlags = 0;
        d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        return SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &staging));
    }

    // 1 = new sample, 0 = nothing changed, -1 = capture lost
    int Sample(UINT timeout, float& mean, float& peak) {
        DXGI_OUTDUPL_FRAME_INFO info;
        ComPtr<IDXGIResource> res;
        HRESULT hr = dup->AcquireNextFrame(timeout, &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return 0;
        if (FAILED(hr)) return -1;
        bool changed = fresh || info.LastPresentTime.QuadPart != 0;
        bool ok = true;
        if (changed) {
            ComPtr<ID3D11Texture2D> tex;
            D3D11_TEXTURE2D_DESC d{};
            ok = SUCCEEDED(res.As(&tex));
            if (ok) tex->GetDesc(&d);
            ok = ok && d.Format == DXGI_FORMAT_B8G8R8A8_UNORM && (mips || MakeTextures(d));
            if (ok) ctx->CopySubresourceRegion(mips.Get(), 0, 0, 0, 0, tex.Get(), 0, nullptr);
        }
        dup->ReleaseFrame();
        if (!ok) return -1;
        if (!changed) return 0;
        ctx->GenerateMips(srv.Get());
        ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, mips.Get(), level, nullptr);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &m))) return -1;
        D3D11_TEXTURE2D_DESC d;
        staging->GetDesc(&d);
        float sum = 0; peak = 0;
        for (UINT y = 0; y < d.Height; y++) {
            const BYTE* p = (const BYTE*)m.pData + y * m.RowPitch;
            for (UINT x = 0; x < d.Width; x++, p += 4) {
                float l = (0.0722f * p[0] + 0.7152f * p[1] + 0.2126f * p[2]) / 255.0f;
                sum += l; peak = std::max(peak, l);
            }
        }
        ctx->Unmap(staging.Get(), 0);
        mean = sum / (d.Width * d.Height);
        fresh = false;
        return 1;
    }
};
