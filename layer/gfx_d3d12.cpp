#include "gfx.h"

#include "platform.h"

#include <cstring>

namespace hourvr {

namespace {

class GfxD3D12 final : public Gfx {
  public:
    GfxD3D12(ID3D12Device* device, ID3D12CommandQueue* queue) {
        m_device.attachAddRef(device);
        m_queue.attachAddRef(queue);
        m_ok = SUCCEEDED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), reinterpret_cast<void**>(m_fence.put())));
    }

    bool ok() const { return m_ok; }
    const char* name() const override { return "Direct3D 12"; }

    bool enumerateImages(PFN_xrEnumerateSwapchainImages enumerate, XrSwapchain swapchain, std::vector<void*>& out) override {
        uint32_t count = 0;
        if (XR_FAILED(enumerate(swapchain, 0, &count, nullptr)) || count == 0) return false;
        std::vector<XrSwapchainImageD3D12KHR> images(count);
        for (auto& i : images) {
            i.type = XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR;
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

    bool ready() override { return m_ok && freeSlot() != nullptr; }

    bool upload(void* texture, const Bitmap& bitmap) override {
        Slot* slot = m_ok ? freeSlot() : nullptr;
        if (!slot) return false;
        auto* tex = static_cast<ID3D12Resource*>(texture);
        const D3D12_RESOURCE_DESC desc = tex->GetDesc();
        if (static_cast<int>(desc.Width) != bitmap.width || static_cast<int>(desc.Height) != bitmap.height) return false;

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT rows = 0;
        UINT64 rowBytes = 0, totalBytes = 0;
        m_device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, &rows, &rowBytes, &totalBytes);
        if (totalBytes == 0 || rows != static_cast<UINT>(bitmap.height) || rowBytes < static_cast<UINT64>(bitmap.width) * 4) return false;

        if (!slot->buffer || slot->bufferSize < totalBytes) {
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type = D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC buf{};
            buf.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            buf.Width = totalBytes;
            buf.Height = 1;
            buf.DepthOrArraySize = 1;
            buf.MipLevels = 1;
            buf.SampleDesc.Count = 1;
            buf.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buf, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                         __uuidof(ID3D12Resource), reinterpret_cast<void**>(slot->buffer.put()))))
                return false;
            slot->bufferSize = totalBytes;
        }

        void* mapped = nullptr;
        const D3D12_RANGE noRead{0, 0};
        if (FAILED(slot->buffer->Map(0, &noRead, &mapped))) return false;
        for (int y = 0; y < bitmap.height; y++) {
            std::memcpy(static_cast<uint8_t*>(mapped) + footprint.Offset + static_cast<size_t>(y) * footprint.Footprint.RowPitch,
                        &bitmap.px[static_cast<size_t>(y) * bitmap.width * 4], static_cast<size_t>(bitmap.width) * 4);
        }
        slot->buffer->Unmap(0, nullptr);

        if (!slot->allocator) {
            if (FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator),
                                                        reinterpret_cast<void**>(slot->allocator.put()))))
                return false;
            if (FAILED(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot->allocator.get(), nullptr,
                                                   __uuidof(ID3D12GraphicsCommandList), reinterpret_cast<void**>(slot->list.put())))) {
                slot->allocator.reset();
                return false;
            }
            // A new list is born open, on this allocator.
        } else {
            if (FAILED(slot->allocator->Reset()) || FAILED(slot->list->Reset(slot->allocator.get(), nullptr))) return false;
        }

        // OpenXR hands out colour swapchain images in the RENDER_TARGET state and wants them back in it.
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = tex;
        barrier.Transition.Subresource = 0;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
        slot->list->ResourceBarrier(1, &barrier);

        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = tex;
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst.SubresourceIndex = 0;
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = slot->buffer.get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = footprint;
        slot->list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        slot->list->ResourceBarrier(1, &barrier);
        if (FAILED(slot->list->Close())) return false;

        ID3D12CommandList* lists[] = {slot->list.get()};
        m_queue->ExecuteCommandLists(1, lists);
        slot->fenceValue = ++m_lastFence;
        m_queue->Signal(m_fence.get(), slot->fenceValue);
        return true;
    }

  private:
    struct Slot {
        ComPtr<ID3D12CommandAllocator> allocator;
        ComPtr<ID3D12GraphicsCommandList> list;
        ComPtr<ID3D12Resource> buffer;
        UINT64 bufferSize = 0;
        UINT64 fenceValue = 0; // the slot is free again once the fence reaches this value
    };

    Slot* freeSlot() {
        const UINT64 done = m_fence->GetCompletedValue();
        for (auto& s : m_slots)
            if (s.fenceValue <= done) return &s;
        return nullptr;
    }

    ComPtr<ID3D12Device> m_device;
    ComPtr<ID3D12CommandQueue> m_queue;
    ComPtr<ID3D12Fence> m_fence;
    Slot m_slots[4];
    UINT64 m_lastFence = 0;
    bool m_ok = false;
};

} // namespace

std::unique_ptr<Gfx> createGfxD3D12(ID3D12Device* device, ID3D12CommandQueue* queue) {
    if (!device || !queue) return nullptr;
    std::unique_ptr<GfxD3D12> gfx(new GfxD3D12(device, queue));
    if (!gfx->ok()) return nullptr;
    return std::unique_ptr<Gfx>(gfx.release());
}

} // namespace hourvr
