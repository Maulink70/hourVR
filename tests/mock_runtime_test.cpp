// End-to-end test of the layer DLL against a fake OpenXR runtime (Windows only).
//
// The test plays both the game and the runtime: it loads the layer exactly like the OpenXR
// loader does, creates a session on a software Direct3D 11 / 12 device, submits frames, and
// checks what the layer adds to them. The textures the layer fills are saved as PNG files so
// the result can be looked at.
//
// Usage: mock_runtime_test <path to the layer DLL> <output directory>

#include "../layer/core.h"
#include "../layer/platform.h"

#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_GRAPHICS_API_D3D12
#include <windows.h>

#include <d3d11.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#include <openxr/openxr.h>
#include <openxr/openxr_loader_negotiation.h>
#include <openxr/openxr_platform.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using hourvr::ComPtr;

// ---------------------------------------------------------------------------------------------
// Checks
// ---------------------------------------------------------------------------------------------
static int g_failed = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("  FAILED line %d: %s\n", __LINE__, #cond);            \
            g_failed++;                                                          \
        }                                                                        \
    } while (0)
#define REQUIRE(cond)                                                            \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::printf("  FAILED line %d: %s (stopping this scenario)\n", __LINE__, #cond); \
            g_failed++;                                                          \
            return;                                                              \
        }                                                                        \
    } while (0)

// ---------------------------------------------------------------------------------------------
// PNG output (no compression, no dependency)
// ---------------------------------------------------------------------------------------------
static uint32_t crc32(const uint8_t* data, size_t len, uint32_t crc = 0) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < len; i++) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static void pngChunk(FILE* f, const char* type, const std::vector<uint8_t>& data) {
    const uint32_t len = static_cast<uint32_t>(data.size());
    const uint8_t lenBytes[4] = {uint8_t(len >> 24), uint8_t(len >> 16), uint8_t(len >> 8), uint8_t(len)};
    std::fwrite(lenBytes, 1, 4, f);
    std::vector<uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    std::fwrite(body.data(), 1, body.size(), f);
    const uint32_t crc = crc32(body.data(), body.size());
    const uint8_t crcBytes[4] = {uint8_t(crc >> 24), uint8_t(crc >> 16), uint8_t(crc >> 8), uint8_t(crc)};
    std::fwrite(crcBytes, 1, 4, f);
}

static bool writePng(const std::wstring& path, int w, int h, const std::vector<uint8_t>& rgb) {
    FILE* f = _wfopen(path.c_str(), L"wb");
    if (!f) return false;
    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::fwrite(sig, 1, 8, f);
    std::vector<uint8_t> ihdr = {uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w),
                                 uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h), 8, 2, 0, 0, 0};
    pngChunk(f, "IHDR", ihdr);
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (w * 3 + 1));
    for (int y = 0; y < h; y++) {
        raw.push_back(0);
        raw.insert(raw.end(), rgb.begin() + static_cast<size_t>(y) * w * 3, rgb.begin() + static_cast<size_t>(y + 1) * w * 3);
    }
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t v : raw) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t pos = 0; pos < raw.size();) {
        const size_t n = std::min<size_t>(65535, raw.size() - pos);
        z.push_back(pos + n == raw.size() ? 1 : 0);
        z.push_back(uint8_t(n));
        z.push_back(uint8_t(n >> 8));
        z.push_back(uint8_t(~n));
        z.push_back(uint8_t((~n) >> 8));
        z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
        pos += n;
    }
    const uint32_t adler = (b << 16) | a;
    z.push_back(uint8_t(adler >> 24));
    z.push_back(uint8_t(adler >> 16));
    z.push_back(uint8_t(adler >> 8));
    z.push_back(uint8_t(adler));
    pngChunk(f, "IDAT", z);
    pngChunk(f, "IEND", {});
    std::fclose(f);
    return true;
}

// ---------------------------------------------------------------------------------------------
// Fake runtime
// ---------------------------------------------------------------------------------------------
enum class Api { D3D11, D3D12 };

struct MockSwapchain {
    int width = 0, height = 0;
    int64_t format = 0;
    std::vector<ComPtr<ID3D11Texture2D>> tex11;
    std::vector<ComPtr<ID3D12Resource>> tex12;
    uint32_t next = 0;
    int acquired = -1;
    int lastReleased = -1;
    int releases = 0;
    bool destroyed = false;
};

struct Mock {
    Api api = Api::D3D11;
    ComPtr<ID3D11Device> dev11;
    ComPtr<ID3D11DeviceContext> ctx11;
    ComPtr<ID3D12Device> dev12;
    ComPtr<ID3D12CommandQueue> queue12;

    const XrInstance instance = reinterpret_cast<XrInstance>(static_cast<uintptr_t>(0x1001));
    const XrSession session = reinterpret_cast<XrSession>(static_cast<uintptr_t>(0x2001));
    const XrSpace spaceLocal = reinterpret_cast<XrSpace>(static_cast<uintptr_t>(0x3001));
    const XrSpace spaceView = reinterpret_cast<XrSpace>(static_cast<uintptr_t>(0x3002));

    std::vector<MockSwapchain*> swapchains;
    int spacesAlive = 0;
    bool sessionAlive = false;
    bool instanceAlive = false;
    XrPosef head{{0, 0, 0, 1}, {0, 0, 0}};
    bool refuseQuads = false; // simulate a runtime that rejects our layers
    int endFrameCalls = 0;
    int stateErrors = 0;

    // Last frame seen by the "runtime".
    uint32_t lastLayerCount = 0;
    const XrCompositionLayerBaseHeader* lastFirstLayer = nullptr;
    std::vector<XrCompositionLayerQuad> lastQuads;
};
static Mock* g_mock = nullptr;

static XrResult XRAPI_CALL mock_DestroyInstance(XrInstance) {
    g_mock->instanceAlive = false;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_CreateSession(XrInstance, const XrSessionCreateInfo*, XrSession* session) {
    *session = g_mock->session;
    g_mock->sessionAlive = true;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_DestroySession(XrSession) {
    g_mock->sessionAlive = false;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_CreateReferenceSpace(XrSession, const XrReferenceSpaceCreateInfo* info, XrSpace* space) {
    if (info->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL)
        *space = g_mock->spaceLocal;
    else if (info->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW)
        *space = g_mock->spaceView;
    else
        return XR_ERROR_REFERENCE_SPACE_UNSUPPORTED;
    g_mock->spacesAlive++;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_DestroySpace(XrSpace) {
    g_mock->spacesAlive--;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_LocateSpace(XrSpace space, XrSpace base, XrTime, XrSpaceLocation* location) {
    if (space != g_mock->spaceView || base != g_mock->spaceLocal) return XR_ERROR_HANDLE_INVALID;
    location->locationFlags = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                              XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    location->pose = g_mock->head;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_EnumerateSwapchainFormats(XrSession, uint32_t capacity, uint32_t* count, int64_t* formats) {
    // The D3D12 scenario only offers BGRA so that both byte orders are exercised.
    std::vector<int64_t> offered;
    offered.push_back(DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (g_mock->api == Api::D3D11) offered.push_back(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
    offered.push_back(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
    offered.push_back(DXGI_FORMAT_D32_FLOAT);
    *count = static_cast<uint32_t>(offered.size());
    if (capacity == 0) return XR_SUCCESS;
    if (capacity < offered.size()) return XR_ERROR_SIZE_INSUFFICIENT;
    for (size_t i = 0; i < offered.size(); i++) formats[i] = offered[i];
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_CreateSwapchain(XrSession, const XrSwapchainCreateInfo* info, XrSwapchain* swapchain) {
    auto* sc = new MockSwapchain();
    sc->width = static_cast<int>(info->width);
    sc->height = static_cast<int>(info->height);
    sc->format = info->format;
    for (int i = 0; i < 3; i++) {
        if (g_mock->api == Api::D3D11) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = info->width;
            desc.Height = info->height;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = static_cast<DXGI_FORMAT>(info->format);
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            ComPtr<ID3D11Texture2D> tex;
            if (FAILED(g_mock->dev11->CreateTexture2D(&desc, nullptr, tex.put()))) return XR_ERROR_RUNTIME_FAILURE;
            sc->tex11.push_back(tex);
        } else {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_DEFAULT;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = info->width;
            desc.Height = info->height;
            desc.DepthOrArraySize = 1;
            desc.MipLevels = 1;
            desc.Format = static_cast<DXGI_FORMAT>(info->format);
            desc.SampleDesc.Count = 1;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            ComPtr<ID3D12Resource> tex;
            // As the OpenXR specification says: colour images are handed out in the RENDER_TARGET state.
            if (FAILED(g_mock->dev12->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_RENDER_TARGET,
                                                              nullptr, __uuidof(ID3D12Resource), reinterpret_cast<void**>(tex.put()))))
                return XR_ERROR_RUNTIME_FAILURE;
            sc->tex12.push_back(tex);
        }
    }
    g_mock->swapchains.push_back(sc);
    *swapchain = reinterpret_cast<XrSwapchain>(sc);
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_DestroySwapchain(XrSwapchain swapchain) {
    reinterpret_cast<MockSwapchain*>(swapchain)->destroyed = true;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_EnumerateSwapchainImages(XrSwapchain swapchain, uint32_t capacity, uint32_t* count,
                                                         XrSwapchainImageBaseHeader* images) {
    auto* sc = reinterpret_cast<MockSwapchain*>(swapchain);
    *count = 3;
    if (capacity == 0) return XR_SUCCESS;
    if (capacity < 3) return XR_ERROR_SIZE_INSUFFICIENT;
    for (uint32_t i = 0; i < 3; i++) {
        if (g_mock->api == Api::D3D11) {
            auto* out = reinterpret_cast<XrSwapchainImageD3D11KHR*>(images) + i;
            if (out->type != XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR) return XR_ERROR_VALIDATION_FAILURE;
            out->texture = sc->tex11[i].get();
        } else {
            auto* out = reinterpret_cast<XrSwapchainImageD3D12KHR*>(images) + i;
            if (out->type != XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR) return XR_ERROR_VALIDATION_FAILURE;
            out->texture = sc->tex12[i].get();
        }
    }
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_AcquireSwapchainImage(XrSwapchain swapchain, const XrSwapchainImageAcquireInfo*, uint32_t* index) {
    auto* sc = reinterpret_cast<MockSwapchain*>(swapchain);
    if (sc->acquired >= 0) {
        g_mock->stateErrors++;
        return XR_ERROR_CALL_ORDER_INVALID;
    }
    sc->acquired = static_cast<int>(sc->next);
    *index = sc->next;
    sc->next = (sc->next + 1) % 3;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_WaitSwapchainImage(XrSwapchain swapchain, const XrSwapchainImageWaitInfo*) {
    if (reinterpret_cast<MockSwapchain*>(swapchain)->acquired < 0) {
        g_mock->stateErrors++;
        return XR_ERROR_CALL_ORDER_INVALID;
    }
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_ReleaseSwapchainImage(XrSwapchain swapchain, const XrSwapchainImageReleaseInfo*) {
    auto* sc = reinterpret_cast<MockSwapchain*>(swapchain);
    if (sc->acquired < 0) {
        g_mock->stateErrors++;
        return XR_ERROR_CALL_ORDER_INVALID;
    }
    sc->lastReleased = sc->acquired;
    sc->acquired = -1;
    sc->releases++;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_EndFrame(XrSession, const XrFrameEndInfo* info) {
    g_mock->endFrameCalls++;
    std::vector<XrCompositionLayerQuad> quads;
    for (uint32_t i = 0; i < info->layerCount; i++) {
        if (info->layers[i]->type == XR_TYPE_COMPOSITION_LAYER_QUAD)
            quads.push_back(*reinterpret_cast<const XrCompositionLayerQuad*>(info->layers[i]));
    }
    if (g_mock->refuseQuads && !quads.empty()) return XR_ERROR_LAYER_INVALID;
    g_mock->lastLayerCount = info->layerCount;
    g_mock->lastFirstLayer = info->layerCount ? info->layers[0] : nullptr;
    g_mock->lastQuads = quads;
    return XR_SUCCESS;
}
static XrResult XRAPI_CALL mock_GetInstanceProcAddr(XrInstance, const char* name, PFN_xrVoidFunction* function) {
    struct Entry {
        const char* name;
        PFN_xrVoidFunction fn;
    };
#define ENTRY(n) {"xr" #n, reinterpret_cast<PFN_xrVoidFunction>(mock_##n)}
    static const Entry entries[] = {
        ENTRY(DestroyInstance),       ENTRY(CreateSession),         ENTRY(DestroySession),        ENTRY(CreateReferenceSpace),
        ENTRY(DestroySpace),          ENTRY(LocateSpace),           ENTRY(EnumerateSwapchainFormats), ENTRY(CreateSwapchain),
        ENTRY(DestroySwapchain),      ENTRY(EnumerateSwapchainImages), ENTRY(AcquireSwapchainImage), ENTRY(WaitSwapchainImage),
        ENTRY(ReleaseSwapchainImage), ENTRY(EndFrame),
    };
#undef ENTRY
    for (const auto& e : entries) {
        if (std::strcmp(e.name, name) == 0) {
            *function = e.fn;
            return XR_SUCCESS;
        }
    }
    *function = nullptr;
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}
static XrResult XRAPI_CALL mock_CreateApiLayerInstance(const XrInstanceCreateInfo*, const XrApiLayerCreateInfo*, XrInstance* instance) {
    *instance = g_mock->instance;
    g_mock->instanceAlive = true;
    return XR_SUCCESS;
}

// ---------------------------------------------------------------------------------------------
// Reading a texture back
// ---------------------------------------------------------------------------------------------
static bool readTexture(Mock& mock, MockSwapchain* sc, int index, std::vector<uint8_t>& rgba) {
    const bool bgra = sc->format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || sc->format == DXGI_FORMAT_B8G8R8A8_UNORM;
    rgba.assign(static_cast<size_t>(sc->width) * sc->height * 4, 0);
    auto copyRows = [&](const uint8_t* src, size_t pitch) {
        for (int y = 0; y < sc->height; y++) {
            for (int x = 0; x < sc->width; x++) {
                const uint8_t* p = src + y * pitch + x * 4;
                uint8_t* o = &rgba[(static_cast<size_t>(y) * sc->width + x) * 4];
                o[0] = bgra ? p[2] : p[0];
                o[1] = p[1];
                o[2] = bgra ? p[0] : p[2];
                o[3] = p[3];
            }
        }
    };
    if (mock.api == Api::D3D11) {
        D3D11_TEXTURE2D_DESC desc{};
        sc->tex11[index]->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        if (FAILED(mock.dev11->CreateTexture2D(&desc, nullptr, staging.put()))) return false;
        mock.ctx11->CopyResource(staging.get(), sc->tex11[index].get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(mock.ctx11->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
        copyRows(static_cast<const uint8_t*>(mapped.pData), mapped.RowPitch);
        mock.ctx11->Unmap(staging.get(), 0);
        return true;
    }

    ID3D12Resource* tex = sc->tex12[index].get();
    const D3D12_RESOURCE_DESC desc = tex->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    mock.dev12->GetCopyableFootprints(&desc, 0, 1, 0, &fp, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buf{};
    buf.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buf.Width = total;
    buf.Height = 1;
    buf.DepthOrArraySize = 1;
    buf.MipLevels = 1;
    buf.SampleDesc.Count = 1;
    buf.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> readback;
    ComPtr<ID3D12CommandAllocator> alloc;
    ComPtr<ID3D12GraphicsCommandList> list;
    ComPtr<ID3D12Fence> fence;
    if (FAILED(mock.dev12->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   __uuidof(ID3D12Resource), reinterpret_cast<void**>(readback.put()))))
        return false;
    if (FAILED(mock.dev12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator),
                                                  reinterpret_cast<void**>(alloc.put()))))
        return false;
    if (FAILED(mock.dev12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.get(), nullptr, __uuidof(ID3D12GraphicsCommandList),
                                             reinterpret_cast<void**>(list.put()))))
        return false;
    if (FAILED(mock.dev12->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(fence.put())))) return false;
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = tex;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = tex;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = readback.get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = fp;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    list->ResourceBarrier(1, &barrier);
    list->Close();
    ID3D12CommandList* lists[] = {list.get()};
    mock.queue12->ExecuteCommandLists(1, lists);
    mock.queue12->Signal(fence.get(), 1);
    const HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    fence->SetEventOnCompletion(1, event);
    const bool done = WaitForSingleObject(event, 10000) == WAIT_OBJECT_0;
    CloseHandle(event);
    if (!done) return false;
    void* mapped = nullptr;
    if (FAILED(readback->Map(0, nullptr, &mapped))) return false;
    copyRows(static_cast<const uint8_t*>(mapped) + fp.Offset, fp.Footprint.RowPitch);
    readback->Unmap(0, nullptr);
    return true;
}

struct Shot {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba; // the part of the texture shown by the quad
    int opaqueText = 0;        // fully covered pixels
    int redText = 0;           // fully covered, clearly red pixels
    int background = 0;        // translucent pixels
};

// Reads what a quad shows and saves it as a PNG, blended over a scenery-like gradient.
static bool capture(Mock& mock, const XrCompositionLayerQuad& quad, const std::wstring& path, Shot& shot) {
    auto* sc = reinterpret_cast<MockSwapchain*>(quad.subImage.swapchain);
    if (sc->lastReleased < 0) return false;
    std::vector<uint8_t> full;
    if (!readTexture(mock, sc, sc->lastReleased, full)) return false;
    const XrRect2Di r = quad.subImage.imageRect;
    if (r.offset.x < 0 || r.offset.y < 0 || r.extent.width <= 0 || r.extent.height <= 0 || r.offset.x + r.extent.width > sc->width ||
        r.offset.y + r.extent.height > sc->height)
        return false;
    shot = Shot();
    shot.w = r.extent.width;
    shot.h = r.extent.height;
    shot.rgba.resize(static_cast<size_t>(shot.w) * shot.h * 4);
    const int margin = 24;
    const int outW = shot.w + 2 * margin, outH = shot.h + 2 * margin;
    std::vector<uint8_t> rgb(static_cast<size_t>(outW) * outH * 3);
    for (int y = 0; y < outH; y++) {
        for (int x = 0; x < outW; x++) {
            // Sky-to-dashboard gradient, to judge legibility over bright and dark scenery.
            const double t = static_cast<double>(y) / outH;
            double back[3] = {150 - 120 * t, 185 - 150 * t, 215 - 170 * t};
            const int sx = x - margin, sy = y - margin;
            if (sx >= 0 && sy >= 0 && sx < shot.w && sy < shot.h) {
                const uint8_t* p = &full[(static_cast<size_t>(r.offset.y + sy) * sc->width + r.offset.x + sx) * 4];
                std::memcpy(&shot.rgba[(static_cast<size_t>(sy) * shot.w + sx) * 4], p, 4);
                const double a = p[3] / 255.0;
                for (int c = 0; c < 3; c++) back[c] = p[c] + back[c] * (1.0 - a); // premultiplied source
                if (p[3] >= 250) {
                    shot.opaqueText++;
                    if (p[0] > 200 && p[1] < 90 && p[2] < 90) shot.redText++;
                } else if (p[3] > 20) {
                    shot.background++;
                }
            }
            for (int c = 0; c < 3; c++)
                rgb[(static_cast<size_t>(y) * outW + x) * 3 + c] = static_cast<uint8_t>(std::max(0.0, std::min(255.0, back[c])));
        }
    }
    return writePng(path, outW, outH, rgb);
}

// ---------------------------------------------------------------------------------------------
// The scenario
// ---------------------------------------------------------------------------------------------
typedef void (*SetTimeFn)(const char*);
typedef void (*SetKeysFn)(const int*, int);
typedef void (*SetPadFn)(const char*, const char*, int);
typedef int (*PadsBeginFn)();
typedef int (*PadsPollFn)(char*, int, char*, int, int*);
typedef void (*PadsStopFn)();

struct LayerApi {
    PFN_xrGetInstanceProcAddr gipa = nullptr;
    PFN_xrCreateApiLayerInstance createInstance = nullptr;
    PFN_xrCreateSession CreateSession = nullptr;
    PFN_xrDestroySession DestroySession = nullptr;
    PFN_xrEndFrame EndFrame = nullptr;
    PFN_xrDestroyInstance DestroyInstance = nullptr;
    SetTimeFn setTime = nullptr;
    SetKeysFn setKeys = nullptr;
    SetPadFn setPad = nullptr;
    PadsBeginFn padsBegin = nullptr;
    PadsPollFn padsPoll = nullptr;
    PadsStopFn padsStop = nullptr;
};

static std::wstring g_dllDir, g_outDir;

static void writeIni(const std::string& text) {
    FILE* f = _wfopen((g_dllDir + L"hourVR.ini").c_str(), L"wb");
    if (f) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
}
static hourvr::Ini readIni() {
    hourvr::Ini ini;
    std::string text;
    FILE* f = _wfopen((g_dllDir + L"hourVR.ini").c_str(), L"rb");
    if (f) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) text.append(buf, n);
        std::fclose(f);
    }
    ini.parse(text);
    return ini;
}

static XrResult submitFrame(const LayerApi& api, Mock& mock, bool withLayer = true) {
    static XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    const XrCompositionLayerBaseHeader* layers[] = {reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection)};
    XrFrameEndInfo info{XR_TYPE_FRAME_END_INFO};
    info.displayTime = 1000;
    info.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    info.layerCount = withLayer ? 1 : 0;
    info.layers = withLayer ? layers : nullptr;
    const XrResult r = api.EndFrame(mock.session, &info);
    if (withLayer && XR_SUCCEEDED(r) && mock.lastFirstLayer != layers[0]) {
        std::printf("  FAILED: the game's own layer is no longer first\n");
        g_failed++;
    }
    return r;
}

// Submits frames (like a game at ~200 fps) until the condition holds.
static bool pump(const LayerApi& api, Mock& mock, const std::function<bool()>& cond, int timeoutMs = 8000) {
    const DWORD start = GetTickCount();
    for (;;) {
        if (XR_FAILED(submitFrame(api, mock))) return false;
        if (cond()) return true;
        if (GetTickCount() - start > static_cast<DWORD>(timeoutMs)) return false;
        Sleep(5);
    }
}

static const XrCompositionLayerQuad* findQuad(const Mock& mock, XrSpace space) {
    for (const auto& q : mock.lastQuads)
        if (q.space == space) return &q;
    return nullptr;
}

static void runScenario(HMODULE dll, Api apiKind, const wchar_t* tag) {
    std::printf("=== scenario %ls ===\n", tag);
    Mock mock;
    mock.api = apiKind;
    g_mock = &mock;

    // Software (WARP) devices: no graphics card needed.
    if (apiKind == Api::D3D11) {
        const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        REQUIRE(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, mock.dev11.put(),
                                            nullptr, mock.ctx11.put())));
    } else {
        ComPtr<IDXGIFactory4> factory;
        REQUIRE(SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(factory.put()))));
        ComPtr<IDXGIAdapter> warp;
        REQUIRE(SUCCEEDED(factory->EnumWarpAdapter(__uuidof(IDXGIAdapter), reinterpret_cast<void**>(warp.put()))));
        REQUIRE(SUCCEEDED(D3D12CreateDevice(warp.get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device),
                                            reinterpret_cast<void**>(mock.dev12.put()))));
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        REQUIRE(SUCCEEDED(mock.dev12->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(mock.queue12.put()))));
    }

    LayerApi api;
    api.setTime = reinterpret_cast<SetTimeFn>(reinterpret_cast<void*>(GetProcAddress(dll, "hourvr_test_set_time")));
    api.setKeys = reinterpret_cast<SetKeysFn>(reinterpret_cast<void*>(GetProcAddress(dll, "hourvr_test_set_keys")));
    auto negotiate = reinterpret_cast<XrResult(XRAPI_CALL*)(const XrNegotiateLoaderInfo*, const char*, XrNegotiateApiLayerRequest*)>(
        reinterpret_cast<void*>(GetProcAddress(dll, "xrNegotiateLoaderApiLayerInterface")));
    api.setPad = reinterpret_cast<SetPadFn>(reinterpret_cast<void*>(GetProcAddress(dll, "hourvr_test_set_pad")));
    api.padsBegin = reinterpret_cast<PadsBeginFn>(reinterpret_cast<void*>(GetProcAddress(dll, "hourvr_pads_learn_begin")));
    api.padsPoll = reinterpret_cast<PadsPollFn>(reinterpret_cast<void*>(GetProcAddress(dll, "hourvr_pads_learn_poll")));
    api.padsStop = reinterpret_cast<PadsStopFn>(reinterpret_cast<void*>(GetProcAddress(dll, "hourvr_pads_stop")));
    REQUIRE(api.setTime && api.setKeys && api.setPad && api.padsBegin && api.padsPoll && api.padsStop && negotiate);

    // The player: the head somewhere in the runtime's space, looking 40 degrees to the left and a little up.
    // The runtime's origin is NOT where the player sits; the panel must be counted from the player.
    const double kDeg = 3.14159265358979323846 / 180.0;
    hourvr::Position startLook;
    startLook.yawDeg = 40;
    startLook.pitchDeg = 15;
    const hourvr::Quat startQ = hourvr::poseFromPosition(startLook).q;
    mock.head.orientation = {static_cast<float>(startQ.x), static_cast<float>(startQ.y), static_cast<float>(startQ.z),
                             static_cast<float>(startQ.w)};
    mock.head.position = {0.30f, 1.20f, -0.40f};
    // Direct3D 11 scenario: first session ever, the player's place is taken from the head.
    // Direct3D 12 scenario: a place kept from an earlier session, close to the head: it is used again.
    const bool keptPlace = apiKind == Api::D3D12;
    const double anchorHeading = keptPlace ? 10.0 : 40.0;
    hourvr::Pose anchor0;
    anchor0.q = {0, std::sin(anchorHeading * kDeg / 2), 0, std::cos(anchorHeading * kDeg / 2)};
    anchor0.p = keptPlace ? hourvr::Vec3{0.35, 1.15, -0.30} : hourvr::Vec3{0.30, 1.20, -0.40};
    // The position in use at the start. Direct3D 11: an own position left by an older version (no kept
    // place) is dropped and the setting for all games applies. Direct3D 12: the game's own last position.
    const std::string gameSec = "position:mock_runtime_test.exe";
    const std::string posSec = keptPlace ? gameSec : "position";
    const double startX = keptPlace ? 12 : 0, startY = keptPlace ? -30 : -50, startDist = keptPlace ? 80 : 70,
                 startIncl = keptPlace ? -10 : -24;
    auto panelPose = [](const hourvr::Pose& anchor, double x, double y, double dist, double rot, double incl) {
        hourvr::Position p;
        p.xCm = x;
        p.yCm = y;
        p.distCm = dist;
        p.yawDeg = rot;
        p.pitchDeg = incl;
        return hourvr::compose(anchor, hourvr::poseFromPosition(p));
    };
    auto near3 = [](const XrVector3f& a, const hourvr::Vec3& b, double tol) {
        return std::fabs(a.x - b.x) < tol && std::fabs(a.y - b.y) < tol && std::fabs(a.z - b.z) < tol;
    };
    auto normalOf = [](const XrQuaternionf& o) { return hourvr::rotate(hourvr::Quat{o.x, o.y, o.z, o.w}, hourvr::Vec3{0, 0, 1}); };
    auto sameDir = [](const hourvr::Vec3& a, const hourvr::Vec3& b) {
        return std::fabs(a.x - b.x) < 0.01 && std::fabs(a.y - b.y) < 0.01 && std::fabs(a.z - b.z) < 0.01;
    };

    // "visible=0" is the older key, which the key in the game used to write: it must no longer hide the clock.
    writeIni(std::string("[general]\r\nvisible=0\r\nafficher_heure=1\r\nlangue=fr\r\ntaille=80\r\n"
                         "[alarme]\r\nactive=0\r\nheure=21:50\r\nmessage=Pause\r\nson=0\r\n") +
             (keptPlace ? "[ancre:mock_runtime_test.exe]\r\nx_cm=35.0\r\ny_cm=115.0\r\nz_cm=-30.0\r\ncap_deg=10.0\r\n"
                          "[position:mock_runtime_test.exe]\r\nx_cm=12\r\ny_cm=-30\r\ndistance_cm=80\r\nrotation_deg=0\r\ninclinaison_deg=-10\r\n"
                        : "[position:mock_runtime_test.exe]\r\nx_cm=40\r\ny_cm=120\r\ndistance_cm=30\r\nrotation_deg=0\r\ninclinaison_deg=0\r\n"));
    api.setTime("2026-12-05 21:47:00");
    api.setKeys(nullptr, 0); // no key pressed

    // --- What the OpenXR loader does ---
    XrNegotiateLoaderInfo loaderInfo{};
    loaderInfo.structType = XR_LOADER_INTERFACE_STRUCT_LOADER_INFO;
    loaderInfo.structVersion = XR_LOADER_INFO_STRUCT_VERSION;
    loaderInfo.structSize = sizeof(loaderInfo);
    loaderInfo.minInterfaceVersion = 1;
    loaderInfo.maxInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
    loaderInfo.minApiVersion = XR_MAKE_VERSION(1, 0, 0);
    loaderInfo.maxApiVersion = XR_MAKE_VERSION(1, 0x3ff, 0xfff);
    XrNegotiateApiLayerRequest request{};
    request.structType = XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST;
    request.structVersion = XR_API_LAYER_INFO_STRUCT_VERSION;
    request.structSize = sizeof(request);
    CHECK(XR_FAILED(negotiate(&loaderInfo, "XR_APILAYER_other_layer", &request)));
    REQUIRE(XR_SUCCEEDED(negotiate(&loaderInfo, "XR_APILAYER_MAULINK_hourvr", &request)));
    REQUIRE(request.getInstanceProcAddr && request.createApiLayerInstance);
    api.gipa = request.getInstanceProcAddr;
    api.createInstance = request.createApiLayerInstance;

    XrApiLayerNextInfo nextInfo{};
    nextInfo.structType = XR_LOADER_INTERFACE_STRUCT_API_LAYER_NEXT_INFO;
    nextInfo.structVersion = XR_API_LAYER_NEXT_INFO_STRUCT_VERSION;
    nextInfo.structSize = sizeof(nextInfo);
    std::strcpy(nextInfo.layerName, "XR_APILAYER_MAULINK_hourvr");
    nextInfo.nextGetInstanceProcAddr = mock_GetInstanceProcAddr;
    nextInfo.nextCreateApiLayerInstance = mock_CreateApiLayerInstance;
    XrApiLayerCreateInfo layerInfo{};
    layerInfo.structType = XR_LOADER_INTERFACE_STRUCT_API_LAYER_CREATE_INFO;
    layerInfo.structVersion = XR_API_LAYER_CREATE_INFO_STRUCT_VERSION;
    layerInfo.structSize = sizeof(layerInfo);
    layerInfo.nextInfo = &nextInfo;
    XrInstanceCreateInfo instanceInfo{XR_TYPE_INSTANCE_CREATE_INFO};
    std::strcpy(instanceInfo.applicationInfo.applicationName, "hourVR test game");
    instanceInfo.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    XrInstance instance = XR_NULL_HANDLE;
    REQUIRE(XR_SUCCEEDED(api.createInstance(&instanceInfo, &layerInfo, &instance)));
    CHECK(instance == mock.instance);

    auto resolve = [&](const char* name) {
        PFN_xrVoidFunction fn = nullptr;
        api.gipa(instance, name, &fn);
        return fn;
    };
    api.CreateSession = reinterpret_cast<PFN_xrCreateSession>(resolve("xrCreateSession"));
    api.DestroySession = reinterpret_cast<PFN_xrDestroySession>(resolve("xrDestroySession"));
    api.EndFrame = reinterpret_cast<PFN_xrEndFrame>(resolve("xrEndFrame"));
    api.DestroyInstance = reinterpret_cast<PFN_xrDestroyInstance>(resolve("xrDestroyInstance"));
    REQUIRE(api.CreateSession && api.DestroySession && api.EndFrame && api.DestroyInstance);
    CHECK(api.EndFrame != mock_EndFrame);                                                         // hooked
    CHECK(resolve("xrLocateSpace") == reinterpret_cast<PFN_xrVoidFunction>(mock_LocateSpace));   // untouched
    PFN_xrVoidFunction unknown = reinterpret_cast<PFN_xrVoidFunction>(mock_EndFrame);
    CHECK(XR_FAILED(api.gipa(instance, "xrNoSuchFunction", &unknown)));

    // --- The game creates its session ---
    XrGraphicsBindingD3D11KHR binding11{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    binding11.device = mock.dev11.get();
    XrGraphicsBindingD3D12KHR binding12{XR_TYPE_GRAPHICS_BINDING_D3D12_KHR};
    binding12.device = mock.dev12.get();
    binding12.queue = mock.queue12.get();
    XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
    sessionInfo.next = apiKind == Api::D3D11 ? static_cast<const void*>(&binding11) : static_cast<const void*>(&binding12);
    XrSession session = XR_NULL_HANDLE;
    REQUIRE(XR_SUCCEEDED(api.CreateSession(instance, &sessionInfo, &session)));

    const std::wstring prefix = g_outDir + tag + L"_";
    Shot shot;

    // 1. The clock appears in the cockpit.
    std::printf("- clock panel\n");
    REQUIRE(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
    CHECK(mock.lastLayerCount == 2);
    CHECK(mock.swapchains.size() == 3);
    CHECK(mock.spacesAlive == 2);
    const XrCompositionLayerQuad panel1 = *findQuad(mock, mock.spaceLocal);
    CHECK(findQuad(mock, mock.spaceView) == nullptr); // no alarm banner
    CHECK(panel1.layerFlags == XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT);
    CHECK(panel1.eyeVisibility == XR_EYE_VISIBILITY_BOTH);
    {
        // Starting settings (70 cm ahead, 50 cm below the eyes, tilted 24 degrees), counted from the player's place.
        const hourvr::Pose want = panelPose(anchor0, startX, startY, startDist, 0, startIncl);
        CHECK(readIni().has(gameSec, "x_cm") == keptPlace);
        CHECK(near3(panel1.pose.position, want.p, 1e-4));
        CHECK(sameDir(normalOf(panel1.pose.orientation), hourvr::rotate(want.q, hourvr::Vec3{0, 0, 1})));
        // The place is kept for the next session; one that was kept is left as it is.
        CHECK(pump(api, mock, [&] { return readIni().has("ancre:mock_runtime_test.exe", "cap_deg"); }));
        CHECK(readIni().get("ancre:mock_runtime_test.exe", "cap_deg") == (keptPlace ? "10.0" : "40.0"));
        CHECK(readIni().get("ancre:mock_runtime_test.exe", "x_cm") == (keptPlace ? "35.0" : "30.0"));
        CHECK(readIni().get("ancre:mock_runtime_test.exe", "y_cm") == (keptPlace ? "115.0" : "120.0"));
    }
    CHECK(panel1.size.width > 0.08f && panel1.size.width < 0.30f);
    CHECK(std::fabs(panel1.size.width / panel1.size.height -
                    static_cast<float>(panel1.subImage.imageRect.extent.width) / panel1.subImage.imageRect.extent.height) < 1e-3f);
    REQUIRE(capture(mock, panel1, prefix + L"1_heure.png", shot));
    std::printf("  panel %dx%d px, %.1f x %.1f cm, text pixels %d, background pixels %d\n", shot.w, shot.h, panel1.size.width * 100,
                panel1.size.height * 100, shot.opaqueText, shot.background);
    CHECK(shot.opaqueText > 5000);  // "21:47" and the date are drawn
    CHECK(shot.background > 50000); // translucent backdrop
    CHECK(shot.redText == 0);
    const int heightWithoutAlarm = shot.h;

    // 2. A frame without layers stays empty.
    CHECK(XR_SUCCEEDED(submitFrame(api, mock, false)));
    CHECK(mock.lastLayerCount == 0);

    // 3. The show/hide key (Ctrl+PageDown unless changed) hides, then shows, for this session only:
    //    nothing is written, so the next game starts with the clock shown.
    std::printf("- show/hide key\n");
    const int toggleKey[] = {0x11, 0x22};
    api.setKeys(toggleKey, 2);
    CHECK(pump(api, mock, [&] { return mock.lastQuads.empty(); }));
    api.setKeys(nullptr, 0);
    submitFrame(api, mock);
    Sleep(600); // longer than a reading of the settings file
    submitFrame(api, mock);
    CHECK(mock.lastQuads.empty()); // stays hidden once the key is released
    CHECK(readIni().get("general", "afficher_heure") == "1");
    api.setKeys(toggleKey, 2);
    CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
    api.setKeys(nullptr, 0);
    submitFrame(api, mock);
    // The box in the settings program hides the clock for good; the key still shows it for the session.
    {
        hourvr::Ini ini = readIni();
        ini.set("general", "afficher_heure", "0");
        writeIni(ini.serialize());
    }
    CHECK(pump(api, mock, [&] { return mock.lastQuads.empty(); }));
    api.setKeys(toggleKey, 2);
    CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
    api.setKeys(nullptr, 0);
    submitFrame(api, mock);
    CHECK(readIni().get("general", "afficher_heure") == "0");
    {
        hourvr::Ini ini = readIni();
        ini.set("general", "afficher_heure", "1");
        writeIni(ini.serialize());
    }
    Sleep(600);
    submitFrame(api, mock);
    CHECK(findQuad(mock, mock.spaceLocal) != nullptr);

    // 4. An alarm is switched on in the settings program: its time and countdown appear.
    std::printf("- alarm countdown\n");
    {
        hourvr::Ini ini = readIni();
        ini.set("alarme", "active", "1");
        writeIni(ini.serialize());
    }
    REQUIRE(pump(api, mock, [&] {
        const auto* q = findQuad(mock, mock.spaceLocal);
        return q && q->subImage.imageRect.extent.height > heightWithoutAlarm;
    }));
    REQUIRE(capture(mock, *findQuad(mock, mock.spaceLocal), prefix + L"2_alarme_decompte.png", shot));
    CHECK(shot.redText == 0);
    CHECK(findQuad(mock, mock.spaceView) == nullptr);

    // 5. The alarm time is reached: red banner in front of the eyes, moving.
    std::printf("- alarm rings\n");
    api.setTime("2026-12-05 21:50:00");
    REQUIRE(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) != nullptr; }));
    const XrCompositionLayerQuad banner1 = *findQuad(mock, mock.spaceView);
    CHECK(banner1.pose.position.z < -0.5f);
    CHECK(banner1.size.width > 0.3f && banner1.size.width < 0.8f);
    REQUIRE(capture(mock, banner1, prefix + L"3_alarme_bandeau.png", shot));
    std::printf("  banner %dx%d px, red pixels %d\n", shot.w, shot.h, shot.redText);
    CHECK(shot.redText > 3000);
    Sleep(150);
    submitFrame(api, mock);
    REQUIRE(findQuad(mock, mock.spaceView) != nullptr);
    CHECK(std::fabs(findQuad(mock, mock.spaceView)->pose.position.x - banner1.pose.position.x) > 0.005f); // it moves
    // The cockpit panel shows the alarm in red.
    CHECK(pump(api, mock, [&] {
        const auto* q = findQuad(mock, mock.spaceLocal);
        Shot s;
        return q && capture(mock, *q, prefix + L"4_alarme_panneau.png", s) && s.redText > 500;
    }));
    // A one-shot alarm switches itself off in the settings.
    CHECK(pump(api, mock, [&] { return readIni().get("alarme", "active") == "0"; }));

    // 6. The show/hide key stops the alarm without hiding the clock.
    std::printf("- alarm stopped with the key\n");
    api.setKeys(toggleKey, 2);
    CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) == nullptr; }));
    api.setKeys(nullptr, 0);
    submitFrame(api, mock);
    Sleep(100);
    submitFrame(api, mock);
    CHECK(findQuad(mock, mock.spaceLocal) != nullptr);
    CHECK(readIni().get("general", "afficher_heure") == "1");

    // 6b. Tilt and rotation changed in the settings program reach the runtime; the place does not move.
    std::printf("- tilt and rotation\n");
    {
        hourvr::Ini ini = readIni();
        ini.set(posSec, "inclinaison_deg", "-60");
        ini.set(posSec, "rotation_deg", "30");
        writeIni(ini.serialize());
        const hourvr::Vec3 wanted = hourvr::rotate(panelPose(anchor0, startX, startY, startDist, 30, -60).q, hourvr::Vec3{0, 0, 1});
        CHECK(wanted.y > 0.85); // -60 degrees: the face looks mostly upwards
        CHECK(pump(api, mock, [&] {
            const auto* q = findQuad(mock, mock.spaceLocal);
            if (!q) return false;
            const hourvr::Quat qq{q->pose.orientation.x, q->pose.orientation.y, q->pose.orientation.z, q->pose.orientation.w};
            const hourvr::Vec3 n = hourvr::rotate(qq, hourvr::Vec3{0, 0, 1});
            return std::fabs(n.x - wanted.x) < 0.01 && std::fabs(n.y - wanted.y) < 0.01 && std::fabs(n.z - wanted.z) < 0.01;
        }));
        if (const auto* q = findQuad(mock, mock.spaceLocal)) {
            CHECK(std::fabs(q->pose.position.x - panel1.pose.position.x) < 0.001);
            CHECK(std::fabs(q->pose.position.y - panel1.pose.position.y) < 0.001);
            CHECK(std::fabs(q->pose.position.z - panel1.pose.position.z) < 0.001);
        }
    }

    // 7. The "place here" key (Ctrl+Add unless changed) places the panel where the player looks.
    std::printf("- placement key\n");
    // The player has moved and looks 20 degrees to the left of straight ahead, 10 degrees down.
    hourvr::Position look;
    look.yawDeg = anchorHeading + 20;
    look.pitchDeg = -10;
    const hourvr::Pose lookPose = hourvr::poseFromPosition(look);
    mock.head.orientation = {static_cast<float>(lookPose.q.x), static_cast<float>(lookPose.q.y), static_cast<float>(lookPose.q.z),
                             static_cast<float>(lookPose.q.w)};
    mock.head.position = {0.10f, 0.05f, 0.0f};
    const int ctrlPlus[] = {0x11, 0x6B}; // Ctrl + numeric keypad plus, the key unless changed
    api.setKeys(ctrlPlus, 2);
    CHECK(pump(api, mock, [&] {
        const auto* q = findQuad(mock, mock.spaceLocal);
        return q && std::fabs(q->pose.position.x - panel1.pose.position.x) > 0.05f;
    }));
    api.setKeys(nullptr, 0);
    submitFrame(api, mock);
    // The distance is counted from where the head is now, the heading stays the one of the start.
    hourvr::Pose anchor1 = anchor0;
    anchor1.p = {0.10, 0.05, 0.0};
    // Where the gaze meets the plane 70 cm ahead: only left/right and height change.
    const double t = startDist / 100.0 / (std::cos(20 * kDeg) * std::cos(10 * kDeg));
    const double placedX = std::round(-std::sin(20 * kDeg) * std::cos(10 * kDeg) * t * 1000.0) / 10.0;
    const double placedY = std::round(-std::sin(10 * kDeg) * t * 1000.0) / 10.0;
    if (const auto* q = findQuad(mock, mock.spaceLocal)) {
        const hourvr::Pose want = panelPose(anchor1, placedX, placedY, startDist, 30, -60); // rotation and tilt as set in step 6b
        CHECK(near3(q->pose.position, want.p, 0.002));
        CHECK(sameDir(normalOf(q->pose.orientation), hourvr::rotate(want.q, hourvr::Vec3{0, 0, 1})));
        // Really 70 cm in front of the player, not against the face.
        const hourvr::Pose seen = hourvr::relativeTo(hourvr::Pose{hourvr::Quat{}, hourvr::Vec3{q->pose.position.x, q->pose.position.y, q->pose.position.z}}, anchor1);
        CHECK(std::fabs(seen.p.z + startDist / 100.0) < 0.001);
        // Pressing the key again without moving the head leaves the panel where it is.
        const XrCompositionLayerQuad before = *q;
        api.setKeys(ctrlPlus, 2);
        for (int i = 0; i < 12; i++) {
            submitFrame(api, mock);
            Sleep(50);
        }
        api.setKeys(nullptr, 0);
        submitFrame(api, mock);
        if (const auto* q2 = findQuad(mock, mock.spaceLocal)) {
            CHECK(std::fabs(q2->pose.position.x - before.pose.position.x) < 0.002);
            CHECK(std::fabs(q2->pose.position.y - before.pose.position.y) < 0.002);
            CHECK(std::fabs(q2->pose.position.z - before.pose.position.z) < 0.002);
        }
    }
    // The new place is kept too, with the heading of the start.
    CHECK(pump(api, mock, [&] { return readIni().get("ancre:mock_runtime_test.exe", "x_cm") == "10.0"; }));
    CHECK(readIni().get("ancre:mock_runtime_test.exe", "y_cm") == "5.0");
    CHECK(readIni().get("ancre:mock_runtime_test.exe", "cap_deg") == (keptPlace ? "10.0" : "40.0"));
    CHECK(readIni().get(gameSec, "distance_cm") == (keptPlace ? "80.0" : "70.0"));
    CHECK(readIni().has("position:mock_runtime_test.exe", "x_cm")); // saved for this game only
    CHECK(!readIni().has("position", "x_cm") || readIni().get("position", "x_cm") == "0.0");

    // 7a. The "centre" key or controller button chosen in the settings program: the player looks
    //     straight ahead and presses it; the clock comes back in front of them, every setting kept.
    std::printf("- centre key and button\n");
    {
        const std::string placeSec = "ancre:mock_runtime_test.exe";
        auto oneDecimal = [](double v) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.1f", v);
            return std::string(buf);
        };
        auto panelNear = [&](const hourvr::Pose& want) {
            const auto* q = findQuad(mock, mock.spaceLocal);
            return q && near3(q->pose.position, want.p, 0.0005);
        };
        hourvr::Pose byKey = anchor1; // after the keyboard key: the head still looks 20 degrees to the left of the start
        byKey.q = {0, std::sin((anchorHeading + 20) * kDeg / 2), 0, std::cos((anchorHeading + 20) * kDeg / 2)};
        hourvr::Pose byButton; // after the controller button, from another seat
        byButton.p = {0.20, 0.10, -0.10};
        byButton.q = {0, std::sin((anchorHeading - 15) * kDeg / 2), 0, std::cos((anchorHeading - 15) * kDeg / 2)};
        const char* wheel = "{TEST-PAD}";
        const char* wheelName = "Volant de test";
        // What the settings program does to let the player choose a button by pressing it.
        api.setPad(wheel, wheelName, -1); // a pretend steering wheel, plugged in, nothing pressed
        char device[64] = "", name[64] = "";
        int button = -1;
        api.padsBegin();
        CHECK(api.padsPoll(device, sizeof(device), name, sizeof(name), &button) == 0);
        api.setPad(wheel, wheelName, 7);
        CHECK(api.padsPoll(device, sizeof(device), name, sizeof(name), &button) == 1);
        CHECK(std::string(device) == wheel && std::string(name) == wheelName && button == 7);
        CHECK(api.padsPoll(device, sizeof(device), name, sizeof(name), &button) == 0); // one press, one answer
        api.padsStop();
        api.setPad(wheel, wheelName, -1);

        // A keyboard key.
        {
            hourvr::Ini ini = readIni();
            ini.set("general", "touche_centrer", "Ctrl+F10");
            writeIni(ini.serialize());
        }
        Sleep(700); // the settings are read again
        submitFrame(api, mock);
        CHECK(readIni().get(placeSec, "cap_deg") == oneDecimal(anchorHeading));
        const int ctrlF10[] = {0x11, 0x79};
        api.setKeys(ctrlF10, 2);
        CHECK(pump(api, mock, [&] { return panelNear(panelPose(byKey, placedX, placedY, startDist, 30, -60)); }));
        api.setKeys(nullptr, 0);
        submitFrame(api, mock);
        if (const auto* q = findQuad(mock, mock.spaceLocal))
            CHECK(sameDir(normalOf(q->pose.orientation), hourvr::rotate(panelPose(byKey, placedX, placedY, startDist, 30, -60).q, hourvr::Vec3{0, 0, 1})));
        CHECK(pump(api, mock, [&] { return readIni().get(placeSec, "cap_deg") == oneDecimal(anchorHeading + 20); }));
        CHECK(readIni().get(gameSec, "x_cm") == oneDecimal(placedX)); // the settings are kept
        CHECK(readIni().get(gameSec, "rotation_deg") == "30.0");

        // A button of the steering wheel, still held down at the moment it is chosen: that press does not count.
        api.setPad(wheel, wheelName, 7);
        {
            hourvr::Ini ini = readIni();
            ini.set("general", "touche_centrer", "");
            ini.set("general", "bouton_centrer", "{TEST-PAD}|7|Volant de test");
            writeIni(ini.serialize());
        }
        hourvr::Position seat; // the player sits somewhere else, facing 15 degrees to the right of the start
        seat.yawDeg = anchorHeading - 15;
        seat.pitchDeg = 5;
        const hourvr::Pose seatPose = hourvr::poseFromPosition(seat);
        mock.head.orientation = {static_cast<float>(seatPose.q.x), static_cast<float>(seatPose.q.y), static_cast<float>(seatPose.q.z),
                                 static_cast<float>(seatPose.q.w)};
        mock.head.position = {0.20f, 0.10f, -0.10f};
        for (int i = 0; i < 10; i++) {
            submitFrame(api, mock);
            Sleep(100);
        }
        CHECK(panelNear(panelPose(byKey, placedX, placedY, startDist, 30, -60)));
        api.setKeys(ctrlF10, 2); // the key is no longer the one
        submitFrame(api, mock);
        api.setKeys(nullptr, 0);
        api.setPad(wheel, wheelName, -1);
        Sleep(150);
        submitFrame(api, mock);
        CHECK(panelNear(panelPose(byKey, placedX, placedY, startDist, 30, -60)));
        api.setPad(wheel, wheelName, 7);
        CHECK(pump(api, mock, [&] { return panelNear(panelPose(byButton, placedX, placedY, startDist, 30, -60)); }));
        CHECK(pump(api, mock, [&] { return readIni().get(placeSec, "cap_deg") == oneDecimal(anchorHeading - 15); }));
        CHECK(readIni().get(gameSec, "x_cm") == oneDecimal(placedX));
        // Kept down, the button centres once.
        mock.head.position = {0.50f, 0.10f, -0.10f};
        for (int i = 0; i < 4; i++) {
            submitFrame(api, mock);
            Sleep(60);
        }
        CHECK(panelNear(panelPose(byButton, placedX, placedY, startDist, 30, -60)));
        // "None" chosen in the settings program: the button does nothing any more.
        api.setPad(wheel, wheelName, -1);
        {
            hourvr::Ini ini = readIni();
            ini.set("general", "bouton_centrer", "");
            ini.set("general", "touche_centrer", "Ctrl+F9"); // a key instead; a button chosen in the game will replace it
            writeIni(ini.serialize());
        }
        Sleep(700);
        submitFrame(api, mock);
        api.setPad(wheel, wheelName, 7);
        for (int i = 0; i < 4; i++) {
            submitFrame(api, mock);
            Sleep(60);
        }
        CHECK(panelNear(panelPose(byButton, placedX, placedY, startDist, 30, -60)));
        api.setPad(nullptr, nullptr, -1);
    }

    // 7b. The adjustment menu in the headset: its key (Ctrl+Subtract unless changed) opens and closes it; a row of tabs at the top
    //     (Ctrl+Left/Right), Ctrl+Down into the options of the tab, Ctrl+Left/Right change the value.
    std::printf("- adjustment menu\n");
    {
        const int ctrlMinus[] = {0x11, 0x6D} /* Ctrl + numeric keypad minus */, ctrlLeft[] = {0x11, 0x25}, ctrlUp[] = {0x11, 0x26}, ctrlRight[] = {0x11, 0x27},
                  ctrlDown[] = {0x11, 0x28};
        auto tap = [&](const int* keys) {
            api.setKeys(keys, 2);
            submitFrame(api, mock);
            api.setKeys(nullptr, 0);
            submitFrame(api, mock);
            Sleep(150); // the worker takes the key into account
            submitFrame(api, mock);
        };
        auto text = [](double v) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.1f", v);
            return std::string(buf);
        };
        auto panelAt = [&](const hourvr::Pose& want) {
            const auto* q = findQuad(mock, mock.spaceLocal);
            return q && near3(q->pose.position, want.p, 0.0005);
        };
        CHECK(findQuad(mock, mock.spaceView) == nullptr);
        tap(ctrlRight); // the arrows do nothing while the menu is closed
        tap(ctrlDown);
        tap(ctrlMinus);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) != nullptr; }));
        // The menu opens on its tabs. Down: the action "centre in front of me". Left or right does it:
        // the clock goes straight ahead of where the player faces now (the head has moved half a metre
        // to the side since the last centring), squarely facing them; height, distance and tilt stay.
        hourvr::Pose anchor2;
        anchor2.p = {0.50, 0.10, -0.10};
        anchor2.q = {0, std::sin((anchorHeading - 15) * kDeg / 2), 0, std::cos((anchorHeading - 15) * kDeg / 2)};
        tap(ctrlDown);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return panelAt(panelPose(anchor2, 0, placedY, startDist, 0, -60)); }));
        if (const auto* q = findQuad(mock, mock.spaceLocal))
            CHECK(sameDir(normalOf(q->pose.orientation), hourvr::rotate(panelPose(anchor2, 0, placedY, startDist, 0, -60).q, hourvr::Vec3{0, 0, 1})));
        CHECK(pump(api, mock, [&] { return readIni().get(gameSec, "x_cm") == "0.0" && readIni().get(gameSec, "rotation_deg") == "0.0"; }));
        CHECK(readIni().get("ancre:mock_runtime_test.exe", "cap_deg") == text(anchorHeading - 15));
        CHECK(readIni().get("ancre:mock_runtime_test.exe", "x_cm") == "50.0");
        CHECK(readIni().get(gameSec, "inclinaison_deg") == "-60.0");
        // Next option (left / right): one press to the right moves the clock half a centimetre, seen at once.
        tap(ctrlDown);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return panelAt(panelPose(anchor2, 0.5, placedY, startDist, 0, -60)); }));
        // Next option (height). A key held down repeats; the position is saved for this game shortly after.
        tap(ctrlDown);
        api.setKeys(ctrlRight, 2);
        for (int i = 0; i < 18; i++) {
            submitFrame(api, mock);
            Sleep(50);
        }
        api.setKeys(nullptr, 0);
        submitFrame(api, mock);
        CHECK(pump(api, mock, [&] { return readIni().get(gameSec, "x_cm") == std::string("0.5") && readIni().get(gameSec, "y_cm") != text(placedY); }));
        const double raised = std::atof(readIni().get(gameSec, "y_cm").c_str());
        std::printf("  key held: %.1f cm\n", raised - placedY);
        CHECK(raised > placedY + 2.0 && raised < placedY + 15.0);
        CHECK(pump(api, mock, [&] { return panelAt(panelPose(anchor2, 0.5, raised, startDist, 0, -60)); }));
        // Third option (distance): right = farther.
        tap(ctrlDown);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return panelAt(panelPose(anchor2, 0.5, raised, startDist + 0.5, 0, -60)); }));
        if (const auto* m = findQuad(mock, mock.spaceView)) {
            // Follows the head, above the centre of the view: it does not hide the clock being moved.
            CHECK(m->pose.position.y > 0.1f && std::fabs(m->pose.position.z + 1.0f) < 1e-4f);
            CHECK(m->pose.position.y - m->size.height / 2 > 0.03f);
            Sleep(200);
            submitFrame(api, mock); // the drawing with the third option selected is in place
            submitFrame(api, mock);
            REQUIRE(capture(mock, *findQuad(mock, mock.spaceView), prefix + L"6_menu.png", shot));
            int lit = 0;
            for (size_t i = 0; i < shot.rgba.size(); i += 4)
                if (shot.rgba[i + 3] >= 250 && shot.rgba[i] > 200 && shot.rgba[i + 1] > 200 && shot.rgba[i + 2] > 200) lit++;
            std::printf("  menu: white pixels %d\n", lit);
            CHECK(lit > 1500); // the selected line
        }
        // Two options further (tilt): left lowers the value.
        tap(ctrlDown);
        tap(ctrlDown);
        tap(ctrlLeft);
        CHECK(pump(api, mock, [&] { return readIni().get(gameSec, "inclinaison_deg") == "-60.5"; }));
        // Down from the last option: back on the tabs. Right: the second tab, which has fewer lines;
        // the menu keeps its top edge.
        const float widthSmall = findQuad(mock, mock.spaceLocal) ? findQuad(mock, mock.spaceLocal)->size.width : 0.0f;
        const XrCompositionLayerQuad tall = findQuad(mock, mock.spaceView) ? *findQuad(mock, mock.spaceView) : XrCompositionLayerQuad{};
        tap(ctrlDown);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] {
            const auto* m = findQuad(mock, mock.spaceView);
            return m && m->size.height < tall.size.height * 0.95f;
        }));
        if (const auto* m = findQuad(mock, mock.spaceView)) {
            CHECK(std::fabs((m->pose.position.y + m->size.height / 2) - (tall.pose.position.y + tall.size.height / 2)) < 1e-4f);
            REQUIRE(capture(mock, *m, prefix + L"7_menu_affichage.png", shot));
        }
        // Its first option: how the clock is shown. Right: at a glance (hidden, except while the menu is open).
        tap(ctrlDown);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "coup_oeil") == "1" && readIni().get("general", "regard") == "0"; }));
        CHECK(findQuad(mock, mock.spaceLocal) != nullptr);
        // Right again: when looked at. The next option is its zone: wide, then medium again.
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "regard") == "1" && readIni().get("general", "coup_oeil") == "0"; }));
        tap(ctrlDown);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "regard_zone") == "2"; }));
        tap(ctrlLeft);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "regard_zone") == "1"; }));
        // Back up, right once more: always shown, as before.
        tap(ctrlUp);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "regard") == "0" && readIni().get("general", "coup_oeil") == "0"; }));
        CHECK(findQuad(mock, mock.spaceLocal) != nullptr);
        // Third option (size): the characters grow.
        tap(ctrlDown);
        tap(ctrlDown);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] {
            const auto* q = findQuad(mock, mock.spaceLocal);
            return q && q->size.width > widthSmall * 1.01f;
        }));
        CHECK(pump(api, mock, [&] { return readIni().get(gameSec, "distance_cm") == text(startDist + 0.5) && readIni().get("general", "taille") == "81"; }));
        // Up three times: the tabs; up again goes round to the last option of this tab (the background).
        tap(ctrlUp);
        tap(ctrlUp);
        tap(ctrlUp);
        tap(ctrlUp);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "fond_opacite") == "61"; }));
        // Down: the tabs. Right: the third tab. Its first option is the controller button that recentres:
        // right, then the first button pressed on a controller (a steering wheel, here a pretend one) is taken.
        const char* padId = "{TEST-PAD}";
        const char* padName = "Volant de test";
        const std::string anchorSec = "ancre:mock_runtime_test.exe";
        api.setPad(padId, padName, -1); // plugged in, nothing pressed
        tap(ctrlDown);
        tap(ctrlRight);
        tap(ctrlDown);
        CHECK(readIni().get("general", "bouton_centrer").empty());
        tap(ctrlRight);
        api.setPad(padId, padName, 7);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "bouton_centrer") == "{TEST-PAD}|7|Volant de test"; }));
        CHECK(readIni().get("general", "touche_centrer").empty());
        const std::string headingBefore = readIni().get(anchorSec, "cap_deg");
        Sleep(300); // the press that chose the button does not recentre
        submitFrame(api, mock);
        CHECK(readIni().get(anchorSec, "cap_deg") == headingBefore);
        if (const auto* m = findQuad(mock, mock.spaceView)) REQUIRE(capture(mock, *m, prefix + L"9_menu_commandes.png", shot));
        api.setPad(padId, padName, -1);
        Sleep(150);
        submitFrame(api, mock);
        // The player sits somewhere else, facing 35 degrees to the left of the start, and presses the
        // button: the clock comes back in front of them with every setting kept.
        {
            hourvr::Position seat;
            seat.yawDeg = anchorHeading + 35;
            seat.pitchDeg = 5;
            const hourvr::Pose seatPose = hourvr::poseFromPosition(seat);
            mock.head.orientation = {static_cast<float>(seatPose.q.x), static_cast<float>(seatPose.q.y), static_cast<float>(seatPose.q.z),
                                     static_cast<float>(seatPose.q.w)};
            mock.head.position = {0.20f, 0.10f, -0.10f};
            submitFrame(api, mock);
            const double tilt = std::atof(readIni().get(gameSec, "inclinaison_deg").c_str());
            hourvr::Pose anchor3;
            anchor3.p = {0.20, 0.10, -0.10};
            anchor3.q = {0, std::sin((anchorHeading + 35) * kDeg / 2), 0, std::cos((anchorHeading + 35) * kDeg / 2)};
            CHECK(!panelAt(panelPose(anchor3, 0.5, raised, startDist + 0.5, 0, tilt)));
            api.setPad(padId, padName, 7);
            CHECK(pump(api, mock, [&] { return panelAt(panelPose(anchor3, 0.5, raised, startDist + 0.5, 0, tilt)); }));
            CHECK(pump(api, mock, [&] { return readIni().get(anchorSec, "cap_deg") == text(anchorHeading + 35); }));
            CHECK(readIni().get(gameSec, "x_cm") == std::string("0.5")); // the settings are kept
            CHECK(readIni().get(gameSec, "rotation_deg") == "0.0");
            api.setPad(padId, padName, -1);
            Sleep(150);
            submitFrame(api, mock);
            // Held down or pressed once: one recentring per press.
            mock.head.position = {0.50f, 0.10f, -0.10f};
            submitFrame(api, mock);
            Sleep(200);
            submitFrame(api, mock);
            CHECK(panelAt(panelPose(anchor3, 0.5, raised, startDist + 0.5, 0, tilt)));
        }
        // Left on that option: no button any more.
        tap(ctrlLeft);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "bouton_centrer").empty(); }));
        api.setPad(padId, padName, 7);
        Sleep(300);
        submitFrame(api, mock);
        api.setPad(nullptr, nullptr, -1);
        // Next option: the seconds before the menu closes by itself.
        tap(ctrlDown);
        tap(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("general", "menu_fermeture_s") == "16"; }));
        // The key closes the menu; the arrows then do nothing.
        CHECK(findQuad(mock, mock.spaceView) != nullptr);
        tap(ctrlMinus);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) == nullptr; }));
        tap(ctrlRight);
        Sleep(900);
        submitFrame(api, mock);
        CHECK(readIni().get("general", "fond_opacite") == "61");
        CHECK(readIni().get(gameSec, "x_cm") == std::string("0.5"));
        CHECK(readIni().get("general", "luminosite", "100") == "100");
        CHECK(readIni().get("position", "x_cm", "0.0") == "0.0"); // the setting for all games is not touched

        // Left alone, the menu closes by itself after the chosen time; a key starts the count again.
        {
            hourvr::Ini ini = readIni();
            ini.set("general", "menu_fermeture_s", "3");
            writeIni(ini.serialize());
        }
        Sleep(700); // the settings are read again
        submitFrame(api, mock);
        tap(ctrlMinus);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) != nullptr; }));
        Sleep(1800);
        submitFrame(api, mock);
        CHECK(findQuad(mock, mock.spaceView) != nullptr);
        tap(ctrlDown); // the count starts again from here
        const DWORD keyAt = GetTickCount();
        Sleep(1800);
        submitFrame(api, mock);
        CHECK(findQuad(mock, mock.spaceView) != nullptr); // 3.6 s after opening: still there thanks to the key
        if (const auto* m = findQuad(mock, mock.spaceView)) REQUIRE(capture(mock, *m, prefix + L"8_menu_decompte.png", shot));
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) == nullptr; }, 4000));
        const DWORD closedAfter = GetTickCount() - keyAt;
        std::printf("  closed by itself %.1f s after the last key\n", closedAfter / 1000.0);
        CHECK(closedAfter > 2500 && closedAfter < 4500);
    }

    // 8. Size, colour and font changed in the settings program while the game runs.
    std::printf("- live settings\n");
    const float widthBefore = findQuad(mock, mock.spaceLocal) ? findQuad(mock, mock.spaceLocal)->size.width : 0.0f;
    {
        hourvr::Ini ini = readIni();
        ini.set("general", "taille", "160");
        ini.set("general", "couleur", "#FFB000");
        ini.set("general", "police", "Bahnschrift");
        ini.set("general", "afficher_date", "0");
        writeIni(ini.serialize());
    }
    CHECK(pump(api, mock, [&] {
        const auto* q = findQuad(mock, mock.spaceLocal);
        return q && q->size.width > widthBefore * 1.5f && q->subImage.imageRect.extent.height < heightWithoutAlarm;
    }));
    if (const auto* q = findQuad(mock, mock.spaceLocal)) {
        REQUIRE(capture(mock, *q, prefix + L"5_couleur_taille.png", shot));
        int amber = 0;
        for (size_t i = 0; i < shot.rgba.size(); i += 4)
            if (shot.rgba[i + 3] >= 250 && shot.rgba[i] > 240 && shot.rgba[i + 1] > 150 && shot.rgba[i + 1] < 200 && shot.rgba[i + 2] < 30) amber++;
        std::printf("  amber pixels %d\n", amber);
        CHECK(amber > 3000);
    }

    // 8a. A line with the UTC time, in the games chosen only; a line with the frames per second.
    std::printf("- UTC and frames per second\n");
    auto change = [&](const std::function<void(hourvr::Ini&)>& edit) {
        hourvr::Ini ini = readIni();
        edit(ini);
        writeIni(ini.serialize());
        Sleep(700); // the settings are read again
        submitFrame(api, mock);
    };
    auto panelHeight = [&] {
        const auto* q = findQuad(mock, mock.spaceLocal);
        return q ? q->subImage.imageRect.extent.height : 0;
    };
    {
        const int plain = panelHeight();
        CHECK(plain > 0);
        change([](hourvr::Ini& ini) {
            ini.set("general", "utc", "1");
            ini.set("general", "utc_jeux", "autre.exe"); // not this game
        });
        Sleep(200);
        submitFrame(api, mock);
        CHECK(panelHeight() == plain);
        change([](hourvr::Ini& ini) { ini.set("general", "utc_jeux", "autre.exe, Mock_Runtime_Test.exe"); });
        CHECK(pump(api, mock, [&] { return panelHeight() > plain + 40; }));
        const int withUtc = panelHeight();
        if (const auto* q = findQuad(mock, mock.spaceLocal)) REQUIRE(capture(mock, *q, prefix + L"10_utc.png", shot));
        change([](hourvr::Ini& ini) { ini.set("general", "fps", "1"); });
        CHECK(pump(api, mock, [&] { return panelHeight() > withUtc + 30; })); // after a second of frames
        if (const auto* q = findQuad(mock, mock.spaceLocal)) REQUIRE(capture(mock, *q, prefix + L"11_utc_fps.png", shot));
        change([](hourvr::Ini& ini) {
            ini.set("general", "utc", "0");
            ini.set("general", "fps", "0");
        });
        CHECK(pump(api, mock, [&] { return panelHeight() == plain; }));
    }

    // 8b. Every command on a controller button. Glance mode: the clock stays hidden and the
    //     show/hide command shows it for the chosen time.
    std::printf("- controller buttons, glance mode\n");
    const char* pad = "{TEST-PAD}";
    const char* padLabel = "Volant de test";
    auto pressPad = [&](int button) {
        api.setPad(pad, padLabel, button);
        for (int i = 0; i < 4; i++) {
            submitFrame(api, mock);
            Sleep(40);
        }
        api.setPad(pad, padLabel, -1);
        for (int i = 0; i < 3; i++) {
            submitFrame(api, mock);
            Sleep(40);
        }
    };
    auto pressKeys = [&](const int* keys) {
        api.setKeys(keys, 2);
        submitFrame(api, mock);
        api.setKeys(nullptr, 0);
        submitFrame(api, mock);
        Sleep(150); // the worker takes the key into account
        submitFrame(api, mock);
    };
    {
        api.setPad(pad, padLabel, -1); // plugged in, nothing pressed
        CHECK(findQuad(mock, mock.spaceLocal) != nullptr);
        change([](hourvr::Ini& ini) {
            ini.set("general", "coup_oeil", "1");
            ini.set("general", "coup_oeil_s", "2");
        });
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) == nullptr; }));
        // The key: shown, then hidden again by itself about two seconds later.
        api.setKeys(toggleKey, 2);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
        const DWORD shownAt = GetTickCount();
        api.setKeys(nullptr, 0);
        submitFrame(api, mock);
        Sleep(1000);
        submitFrame(api, mock);
        CHECK(findQuad(mock, mock.spaceLocal) != nullptr);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) == nullptr; }, 4000));
        const DWORD glance = GetTickCount() - shownAt;
        std::printf("  glance: %.1f s\n", glance / 1000.0);
        CHECK(glance > 1500 && glance < 3500);
        CHECK(readIni().get("general", "afficher_heure") == "1"); // nothing written
        // A button of the steering wheel instead of the key.
        change([](hourvr::Ini& ini) {
            ini.set("general", "touche_afficher", "");
            ini.set("general", "bouton_afficher", "{TEST-PAD}|3|Volant de test");
            ini.set("general", "bouton_reglage", "{TEST-PAD}|4|Volant de test");
            ini.set("general", "bouton_placer", "{TEST-PAD}|5|Volant de test");
        });
        pressKeys(toggleKey); // the key is no longer the one
        CHECK(findQuad(mock, mock.spaceLocal) == nullptr);
        api.setPad(pad, padLabel, 3);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
        api.setPad(pad, padLabel, -1);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) == nullptr; }, 4000));
        // Still in glance mode: the "show" button shows the clock and nothing else, the menu stays closed.
        CHECK(findQuad(mock, mock.spaceView) == nullptr);
        pressPad(3);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
        for (int i = 0; i < 8; i++) {
            submitFrame(api, mock);
            Sleep(50);
            CHECK(findQuad(mock, mock.spaceView) == nullptr);
        }
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) == nullptr; }, 4000));
        // The menu button opens the menu; the clock is shown as long as the menu is open.
        pressPad(4);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) != nullptr; }));
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
        // "Show" while the menu is open: the menu stays open.
        pressPad(3);
        Sleep(200);
        submitFrame(api, mock);
        CHECK(findQuad(mock, mock.spaceView) != nullptr);
        pressPad(4);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) == nullptr; }));
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) == nullptr; }, 4000));
        // The menu button again, with the clock hidden: it opens once more.
        pressPad(4);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) != nullptr; }));
        pressPad(4);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) == nullptr; }));
        // Glance mode off: the clock is back, and the same button hides and shows it.
        change([](hourvr::Ini& ini) { ini.set("general", "coup_oeil", "0"); });
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
        pressPad(3);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) == nullptr; }));
        pressPad(3);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceLocal) != nullptr; }));
        // The menu on a button: opens, closes.
        CHECK(findQuad(mock, mock.spaceView) == nullptr);
        pressPad(4);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) != nullptr; }));
        pressPad(4);
        CHECK(pump(api, mock, [&] { return findQuad(mock, mock.spaceView) == nullptr; }));
        // A press while the game shows nothing (a loading screen: no frame for a while) does not count:
        // the menu would open without the player seeing it.
        Sleep(700);
        api.setPad(pad, padLabel, 4);
        Sleep(300);
        api.setPad(pad, padLabel, -1);
        Sleep(200);
        for (int i = 0; i < 8; i++) {
            submitFrame(api, mock);
            Sleep(50);
            CHECK(findQuad(mock, mock.spaceView) == nullptr);
        }
        // "Place here" on a button: the clock goes where the player looks.
        const XrCompositionLayerQuad before = findQuad(mock, mock.spaceLocal) ? *findQuad(mock, mock.spaceLocal) : XrCompositionLayerQuad{};
        const std::string heightBefore = readIni().get(gameSec, "y_cm");
        pressPad(5);
        CHECK(pump(api, mock, [&] {
            const auto* q = findQuad(mock, mock.spaceLocal);
            return q && (std::fabs(q->pose.position.x - before.pose.position.x) > 0.01f ||
                         std::fabs(q->pose.position.y - before.pose.position.y) > 0.01f ||
                         std::fabs(q->pose.position.z - before.pose.position.z) > 0.01f);
        }));
        CHECK(pump(api, mock, [&] { return readIni().get(gameSec, "y_cm") != heightBefore; }));
        CHECK(std::fabs(std::atof(readIni().get(gameSec, "x_cm").c_str())) < 0.11); // straight ahead of the gaze
        change([](hourvr::Ini& ini) {
            ini.set("general", "touche_afficher", "Ctrl+PageDown");
            ini.set("general", "bouton_afficher", "");
            ini.set("general", "bouton_reglage", "");
            ini.set("general", "bouton_placer", "");
        });
    }

    // 8c. Three alarms. A key or a button stops the one that rings, another makes it ring again later.
    std::printf("- three alarms, stop, ring again later\n");
    {
        const int ctrlF7[] = {0x11, 0x76}, ctrlF8[] = {0x11, 0x77};
        auto banner = [&] { return findQuad(mock, mock.spaceView) != nullptr; };
        auto quietFor = [&](int ms) {
            for (int waited = 0; waited < ms; waited += 50) {
                submitFrame(api, mock);
                Sleep(50);
                if (banner()) return false;
            }
            return true;
        };
        const int plain = panelHeight();
        change([](hourvr::Ini& ini) {
            ini.set("alarme", "report_min", "2");
            ini.set("alarme:2", "active", "1");
            ini.set("alarme:2", "heure", "21:52");
            ini.set("alarme:2", "message", "Deux");
            ini.set("alarme:3", "active", "1");
            ini.set("alarme:3", "heure", "21:55");
            ini.set("alarme:3", "repeter", "1");
            ini.set("general", "touche_alarme_arreter", "Ctrl+F7");
            ini.set("general", "touche_alarme_reporter", "Ctrl+F8");
            ini.set("general", "bouton_alarme_arreter", "{TEST-PAD}|8|Volant de test");
            ini.set("general", "bouton_alarme_reporter", "{TEST-PAD}|6|Volant de test");
        });
        CHECK(pump(api, mock, [&] { return panelHeight() > plain + 40; })); // the next alarm and its countdown
        CHECK(!banner());
        // The second alarm rings; it rings once, so it switches itself off in its own section.
        api.setTime("2026-12-05 21:52:00");
        CHECK(pump(api, mock, banner));
        if (const auto* q = findQuad(mock, mock.spaceView)) REQUIRE(capture(mock, *q, prefix + L"12_alarme_deux.png", shot));
        CHECK(pump(api, mock, [&] { return readIni().get("alarme:2", "active") == "0"; }));
        CHECK(readIni().get("alarme:3", "active") == "1");
        CHECK(readIni().get("alarme", "active") == "0");
        // "Ring again later" (two minutes here), with the key.
        pressKeys(ctrlF8);
        CHECK(pump(api, mock, [&] { return !banner(); }));
        api.setTime("2026-12-05 21:53:30");
        CHECK(quietFor(400));
        api.setTime("2026-12-05 21:54:00");
        CHECK(pump(api, mock, banner));
        // Again, then "stop" while nothing rings: the ring planned for 21:56 is dropped.
        pressKeys(ctrlF8);
        CHECK(pump(api, mock, [&] { return !banner(); }));
        pressKeys(ctrlF7);
        // The third alarm rings at its own time; the button of the steering wheel makes it ring again later.
        api.setTime("2026-12-05 21:55:00");
        CHECK(pump(api, mock, banner));
        pressPad(6);
        CHECK(pump(api, mock, [&] { return !banner(); }));
        CHECK(readIni().get("alarme:3", "active") == "1"); // it rings every day: it stays on
        api.setTime("2026-12-05 21:56:00");
        CHECK(quietFor(400)); // nothing left of the second alarm
        api.setTime("2026-12-05 21:57:00");
        CHECK(pump(api, mock, banner));
        // "Stop", with the button: silent for good.
        pressPad(8);
        CHECK(pump(api, mock, [&] { return !banner(); }));
        api.setTime("2026-12-05 21:59:00");
        CHECK(quietFor(400));
        CHECK(findQuad(mock, mock.spaceLocal) != nullptr); // none of this hides the clock
        change([](hourvr::Ini& ini) {
            ini.set("alarme:3", "active", "0");
            ini.set("general", "touche_alarme_arreter", "");
            ini.set("general", "touche_alarme_reporter", "");
            ini.set("general", "bouton_alarme_arreter", "");
            ini.set("general", "bouton_alarme_reporter", "");
        });
        api.setPad(nullptr, nullptr, -1);
    }

    // 8d. The alarms set from the menu in the headset: its fourth tab.
    std::printf("- alarms set in the headset\n");
    {
        const int ctrlMinus[] = {0x11, 0x6D}, ctrlUp[] = {0x11, 0x26}, ctrlRight[] = {0x11, 0x27}, ctrlDown[] = {0x11, 0x28};
        auto inView = [&] { return findQuad(mock, mock.spaceView) != nullptr; };
        change([](hourvr::Ini& ini) { ini.set("general", "menu_fermeture_s", "20"); });
        CHECK(!inView());
        CHECK(readIni().get("alarme:2", "active") == "0" && readIni().get("alarme:2", "heure") == "21:52");
        // The menu opens where it was left: on the tabs, at the third one. Right: the tab of the alarms.
        pressKeys(ctrlMinus);
        CHECK(pump(api, mock, inView));
        pressKeys(ctrlRight);
        pressKeys(ctrlDown);  // which alarm: the first
        pressKeys(ctrlRight); // the second
        Sleep(200);
        submitFrame(api, mock);
        submitFrame(api, mock);
        if (const auto* m = findQuad(mock, mock.spaceView)) REQUIRE(capture(mock, *m, prefix + L"13_menu_alarme.png", shot));
        // Last line, "ring in": one press to the right = in five minutes, once. It is 21:59.
        for (int i = 0; i < 5; i++) pressKeys(ctrlDown);
        pressKeys(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("alarme:2", "active") == "1" && readIni().get("alarme:2", "heure") == "22:04"; }));
        CHECK(readIni().get("alarme:2", "repeter", "0") == "0");
        CHECK(readIni().get("alarme:2", "message") == "Deux"); // written in the settings program: kept
        CHECK(readIni().get("alarme", "active") == "0" && readIni().get("alarme:3", "active") == "0");
        // Two lines up, the minutes: one more. Two lines up again: on / off.
        pressKeys(ctrlUp);
        pressKeys(ctrlUp);
        pressKeys(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("alarme:2", "heure") == "22:05"; }));
        pressKeys(ctrlUp);
        pressKeys(ctrlUp);
        pressKeys(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("alarme:2", "active") == "0"; }));
        pressKeys(ctrlRight);
        CHECK(pump(api, mock, [&] { return readIni().get("alarme:2", "active") == "1"; }));
        CHECK(readIni().get("alarme:2", "heure") == "22:05");
        // Menu closed; the alarm rings at the time chosen in the headset, and the show/hide key stops it.
        pressKeys(ctrlMinus);
        CHECK(pump(api, mock, [&] { return !inView(); }));
        api.setTime("2026-12-05 22:04:00");
        Sleep(300);
        submitFrame(api, mock);
        CHECK(!inView());
        api.setTime("2026-12-05 22:05:00");
        CHECK(pump(api, mock, inView));
        CHECK(pump(api, mock, [&] { return readIni().get("alarme:2", "active") == "0"; })); // it rang once
        pressKeys(toggleKey);
        CHECK(pump(api, mock, [&] { return !inView(); }));
        CHECK(findQuad(mock, mock.spaceLocal) != nullptr);
    }

    // 8e. Gaze mode: the clock stays hidden and appears while the head points towards it.
    std::printf("- gaze mode\n");
    {
        const auto headBefore = mock.head;
        const auto shown = [&] { return findQuad(mock, mock.spaceLocal) != nullptr; };
        REQUIRE(shown());
        const XrVector3f target = findQuad(mock, mock.spaceLocal)->pose.position; // the centre of the clock
        // The head points "above" degrees above the centre of the clock.
        auto lookAbove = [&](double above) {
            const double dx = target.x - mock.head.position.x, dy = target.y - mock.head.position.y, dz = target.z - mock.head.position.z;
            const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
            hourvr::Position aim;
            aim.yawDeg = std::atan2(-dx, -dz) / kDeg;
            aim.pitchDeg = std::asin(dy / len) / kDeg + above;
            const hourvr::Pose pose = hourvr::poseFromPosition(aim);
            mock.head.orientation = {static_cast<float>(pose.q.x), static_cast<float>(pose.q.y), static_cast<float>(pose.q.z),
                                     static_cast<float>(pose.q.w)};
            submitFrame(api, mock);
        };
        auto staysFor = [&](bool wanted, int ms) {
            for (int waited = 0; waited < ms; waited += 50) {
                submitFrame(api, mock);
                Sleep(50);
                if (shown() != wanted) return false;
            }
            return true;
        };
        lookAbove(60); // well away from it
        change([](hourvr::Ini& ini) {
            ini.set("general", "regard", "1");
            ini.set("general", "regard_zone", "1"); // medium: 25 degrees
        });
        CHECK(pump(api, mock, [&] { return !shown(); }));
        CHECK(staysFor(false, 500));
        lookAbove(0); // straight at it
        CHECK(pump(api, mock, shown));
        lookAbove(20); // still inside the zone
        CHECK(staysFor(true, 800));
        lookAbove(45); // away: it goes after a moment
        CHECK(pump(api, mock, [&] { return !shown(); }));
        lookAbove(30); // outside the medium zone...
        CHECK(staysFor(false, 600));
        change([](hourvr::Ini& ini) { ini.set("general", "regard_zone", "2"); }); // ...inside the wide one (35 degrees)
        CHECK(pump(api, mock, shown));
        // Looking elsewhere, the show / hide key still gives a glance (two seconds here).
        lookAbove(70);
        CHECK(pump(api, mock, [&] { return !shown(); }));
        pressKeys(toggleKey);
        CHECK(pump(api, mock, shown));
        CHECK(staysFor(true, 1000));
        CHECK(pump(api, mock, [&] { return !shown(); }, 4000));
        // The menu shows the clock while it is open, wherever the head points.
        {
            const int ctrlMinus[] = {0x11, 0x6D};
            pressKeys(ctrlMinus);
            CHECK(pump(api, mock, shown));
            CHECK(findQuad(mock, mock.spaceView) != nullptr);
            pressKeys(ctrlMinus);
            CHECK(pump(api, mock, [&] { return !shown(); }, 4000));
        }
        // Gaze mode off: the clock is back for good.
        change([](hourvr::Ini& ini) {
            ini.set("general", "regard", "0");
            ini.set("general", "regard_zone", "1");
        });
        CHECK(pump(api, mock, shown));
        CHECK(staysFor(true, 500));
        mock.head = headBefore;
        submitFrame(api, mock);
    }

    // 9. A runtime that refuses our layers still gets the game's frame.
    std::printf("- refused layers\n");
    mock.refuseQuads = true;
    const int callsBefore = mock.endFrameCalls;
    CHECK(XR_SUCCEEDED(submitFrame(api, mock)));
    CHECK(mock.endFrameCalls == callsBefore + 2); // tried with, then without
    CHECK(mock.lastLayerCount == 1);
    mock.refuseQuads = false;
    submitFrame(api, mock);
    CHECK(mock.lastLayerCount == 1 && mock.lastQuads.empty()); // the overlay stays out for this session

    // --- The game quits ---
    CHECK(XR_SUCCEEDED(api.DestroySession(session)));
    CHECK(!mock.sessionAlive);
    CHECK(mock.spacesAlive == 0);
    for (auto* sc : mock.swapchains) CHECK(sc->destroyed);
    CHECK(XR_SUCCEEDED(api.DestroyInstance(instance)));
    CHECK(!mock.instanceAlive);
    CHECK(mock.stateErrors == 0);
    for (auto* sc : mock.swapchains) delete sc;
    api.setTime("");
    api.setKeys(nullptr, -1);
    g_mock = nullptr;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::printf("usage: mock_runtime_test <layer dll> <output dir>\n");
        return 2;
    }
    const std::wstring dllPath = argv[1];
    g_outDir = argv[2];
    if (!g_outDir.empty() && g_outDir.back() != L'\\' && g_outDir.back() != L'/') g_outDir += L'\\';
    CreateDirectoryW(g_outDir.c_str(), nullptr);
    const size_t slash = dllPath.find_last_of(L"\\/");
    g_dllDir = slash == std::wstring::npos ? L"" : dllPath.substr(0, slash + 1);

    const HMODULE dll = LoadLibraryW(dllPath.c_str());
    if (!dll) {
        std::printf("cannot load the layer DLL (error %lu)\n", GetLastError());
        return 2;
    }
    runScenario(dll, Api::D3D11, L"d3d11");
    runScenario(dll, Api::D3D12, L"d3d12");
    FreeLibrary(dll);

    if (g_failed) {
        std::printf("%d check(s) FAILED\n", g_failed);
        return 1;
    }
    std::printf("mock runtime tests: all passed\n");
    return 0;
}
