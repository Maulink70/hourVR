#include "gfx.h"

#include "platform.h"

namespace hourvr {

int64_t pickSwapchainFormat(const std::vector<int64_t>& offered, PixelFormat& fmt) {
    struct Candidate {
        DXGI_FORMAT format;
        bool bgra, srgb;
    };
    const Candidate preferred[] = {
        {DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, false, true},
        {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, true, true},
        {DXGI_FORMAT_R8G8B8A8_UNORM, false, false},
        {DXGI_FORMAT_B8G8R8A8_UNORM, true, false},
    };
    for (const auto& c : preferred) {
        for (int64_t f : offered) {
            if (f == static_cast<int64_t>(c.format)) {
                fmt.bgra = c.bgra;
                fmt.srgb = c.srgb;
                return f;
            }
        }
    }
    return 0;
}

namespace {

class GfxD3D11 final : public Gfx {
  public:
    explicit GfxD3D11(ID3D11Device* device) {
        m_device.attachAddRef(device);
        device->GetImmediateContext(m_context.put());
    }

    const char* name() const override { return "Direct3D 11"; }

    bool enumerateImages(PFN_xrEnumerateSwapchainImages enumerate, XrSwapchain swapchain, std::vector<void*>& out) override {
        uint32_t count = 0;
        if (XR_FAILED(enumerate(swapchain, 0, &count, nullptr)) || count == 0) return false;
        std::vector<XrSwapchainImageD3D11KHR> images(count);
        for (auto& i : images) {
            i.type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
            i.next = nullptr;
            i.texture = nullptr;
        }
        if (XR_FAILED(enumerate(swapchain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())))) return false;
        out.clear();
        for (uint32_t i = 0; i < count; i++) {
            if (!images[i].texture) return false;
            out.push_back(images[i].texture);
        }
        return true;
    }

    bool ready() override { return true; }

    bool upload(void* texture, const Bitmap& bitmap) override {
        auto* tex = static_cast<ID3D11Texture2D*>(texture);
        D3D11_TEXTURE2D_DESC desc{};
        tex->GetDesc(&desc);
        if (static_cast<int>(desc.Width) != bitmap.width || static_cast<int>(desc.Height) != bitmap.height) return false;
        // Touches no pipeline state, so the game's rendering is left exactly as it was.
        m_context->UpdateSubresource(tex, 0, nullptr, bitmap.px.data(), static_cast<UINT>(bitmap.width) * 4, 0);
        return true;
    }

  private:
    ComPtr<ID3D11Device> m_device;
    ComPtr<ID3D11DeviceContext> m_context;
};

} // namespace

std::unique_ptr<Gfx> createGfxD3D11(ID3D11Device* device) {
    if (!device) return nullptr;
    return std::unique_ptr<Gfx>(new GfxD3D11(device));
}

} // namespace hourvr
