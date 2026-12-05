// hourVR - copies a CPU bitmap into an OpenXR swapchain image (Direct3D 11 or 12).
#pragma once

#include "render.h"

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D12
#include <windows.h>

#include <d3d11.h>
#include <d3d12.h>

#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <memory>
#include <vector>

namespace hourvr {

class Gfx {
  public:
    virtual ~Gfx() = default;
    virtual const char* name() const = 0;
    // Native textures of a swapchain, in image-index order.
    virtual bool enumerateImages(PFN_xrEnumerateSwapchainImages enumerate, XrSwapchain swapchain, std::vector<void*>& out) = 0;
    // False while the GPU is still busy with earlier uploads: try again next frame.
    virtual bool ready() = 0;
    virtual bool upload(void* texture, const Bitmap& bitmap) = 0;
};

std::unique_ptr<Gfx> createGfxD3D11(ID3D11Device* device);
std::unique_ptr<Gfx> createGfxD3D12(ID3D12Device* device, ID3D12CommandQueue* queue);

// Picks an 8-bit RGBA/BGRA format among those the runtime offers. Returns 0 when none fits.
int64_t pickSwapchainFormat(const std::vector<int64_t>& offered, PixelFormat& fmt);

} // namespace hourvr
