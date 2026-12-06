// hourVR - OpenXR API layer that adds a clock panel (an alarm banner, an adjustment menu) to any OpenXR game.
//
// The layer sits between the game and the OpenXR runtime. It only watches xrCreateSession /
// xrDestroySession and appends up to three quad layers in xrEndFrame. If anything goes wrong it
// steps aside and the game's frames go through untouched.

#include "core.h"
#include "gfx.h"
#include "platform.h"
#include "render.h"

#include <openxr/openxr_loader_negotiation.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <functional>
#include <mutex>
#include <thread>

#ifndef HOURVR_VERSION
#define HOURVR_VERSION "dev"
#endif

using namespace hourvr;

namespace {

const char* const kLayerName = "XR_APILAYER_MAULINK_hourvr";
const double kPanelMetersPerPixel = 0.30 / 1024.0; // at "taille=100"
const double kBannerWidthMeters = 0.55;
const double kMenuWidthMeters = 0.40; // one metre ahead, in the upper part of the view
const double kPi = 3.14159265358979323846;

using Clock = std::chrono::steady_clock;

// Functions of the next element in the chain (another layer, or the runtime).
struct Next {
    PFN_xrGetInstanceProcAddr GetInstanceProcAddr = nullptr;
    PFN_xrDestroyInstance DestroyInstance = nullptr;
    PFN_xrCreateSession CreateSession = nullptr;
    PFN_xrDestroySession DestroySession = nullptr;
    PFN_xrEndFrame EndFrame = nullptr;
    PFN_xrCreateReferenceSpace CreateReferenceSpace = nullptr;
    PFN_xrDestroySpace DestroySpace = nullptr;
    PFN_xrLocateSpace LocateSpace = nullptr;
    PFN_xrEnumerateSwapchainFormats EnumerateSwapchainFormats = nullptr;
    PFN_xrCreateSwapchain CreateSwapchain = nullptr;
    PFN_xrDestroySwapchain DestroySwapchain = nullptr;
    PFN_xrEnumerateSwapchainImages EnumerateSwapchainImages = nullptr;
    PFN_xrAcquireSwapchainImage AcquireSwapchainImage = nullptr;
    PFN_xrWaitSwapchainImage WaitSwapchainImage = nullptr;
    PFN_xrReleaseSwapchainImage ReleaseSwapchainImage = nullptr;
    bool complete = false;
};

Next g_next;
XrInstance g_instance = XR_NULL_HANDLE;

// ---------------------------------------------------------------------------------------------
// The overlay of one session
// ---------------------------------------------------------------------------------------------
class Overlay {
  public:
    void onSessionCreated(XrSession session, const XrSessionCreateInfo* createInfo);
    void onSessionDestroyed(XrSession session);
    void shutdown();
    // Adds our quads after the game's layers. Returns true when something was added.
    bool buildLayers(XrSession session, const XrFrameEndInfo* info, std::vector<const XrCompositionLayerBaseHeader*>& layers);
    void disable(const char* why);

  private:
    struct Chain {
        XrSwapchain handle = XR_NULL_HANDLE;
        std::vector<void*> images;
        bool hasContent = false;
        int usedX = 0, usedY = 0, usedW = 0, usedH = 0;
    };
    // What the frame thread needs, refreshed by the worker.
    struct FrameState {
        bool ready = false; // the worker has read the settings
        bool hasSavedAnchor = false;
        Pose savedAnchor;
        uint32_t placeSeq = 0; // the last placement the worker has saved; "pos" includes it
        bool visible = false;
        bool ringing = false;
        Clock::time_point ringStart{};
        Position pos;
        int sizePercent = 80;
        Hotkey keyToggle, keyPlace, keyMenu, keyCenter, keyAlarmStop, keyAlarmSnooze;
        bool menuOpen = false;       // the adjustment menu is shown
        int menuItem = -1;           // ...and the option selected in it (-1: the row of tabs)
        uint32_t recenterSeq = 0;    // goes up each time the controller button asks to centre the clock
        uint32_t placeAskSeq = 0;    // ...and each time the controller button asks to place it where the player looks
        uint32_t menuOpenSerial = 0; // the first drawing made since the menu was opened
        bool gaze = false;           // gaze mode: the clock appears while the head points towards it...
        double gazeDeg = 25.0;       // ...within this angle
    };
    struct Requests {
        bool toggle = false;
        bool ack = false;
        bool alarmStop = false;   // the "stop the alarm" key
        bool alarmSnooze = false; // the "ring again later" key
        bool place = false;
        bool placeIgnored = false;
        bool centered = false; // the placement is a "centre in front of me" from the menu
        bool recentered = false;       // the player's place was retaken with the controller button
        bool recenterIgnored = false;  // ...asked, but the head could not be located
        Position placePos;
        uint32_t placeSeq = 0;
        bool anchored = false; // the frame thread has just taken (or retaken) the player's place
        bool anchorReused = false; // ...it is the one kept from the last session: nothing to save
        bool anchorFallback = false;
        Pose anchor;
        bool menuToggle = false;    // the menu key: open, close
        int menuMove = 0;           // menu open: Ctrl+Down (+) / Ctrl+Up (-), from one option to the next
        int menuSteps = 0;          // menu open: Ctrl+Right (+) / Ctrl+Left (-), the value of the option (a held key repeats)
        int menuTaps = 0;           // ...the same keys, counted once per press: from one tab to the other
        bool republish = false;
    };

    bool initResources();
    bool createChain(Chain& chain, int64_t format, int width, int height);
    void releaseResources();
    bool uploadTo(Chain& chain, const Bitmap& bitmap);
    bool locateHead(XrTime time, Pose& head);
    void workerMain();

    std::mutex m_frameMutex; // session resources, used from the game's frame thread
    XrSession m_session = XR_NULL_HANDLE;
    std::unique_ptr<Gfx> m_gfx;
    bool m_initTried = false;
    bool m_ok = false;
    XrSpace m_local = XR_NULL_HANDLE, m_view = XR_NULL_HANDLE;
    Chain m_panel, m_banner, m_menu;
    XrCompositionLayerQuad m_quadPanel{}, m_quadBanner{}, m_quadMenu{};
    Bitmap m_stage;
    HotkeyTrigger m_trigToggle, m_trigPlace, m_trigMenu, m_trigCenter, m_trigAlarmStop, m_trigAlarmSnooze;
    KeyRepeat m_repLeft, m_repRight;
    bool m_upWasDown = false, m_downWasDown = false, m_leftWasDown = false, m_rightWasDown = false;
    bool m_centerAsked = false;
    GazeWatch m_gazeWatch;
    uint32_t m_recenterSeen = 0, m_placeAskSeen = 0;
    std::atomic<uint32_t> m_frames{0}; // frames the game has submitted, for the frames per second
    uint32_t m_menuShown = 0; // serial of the menu drawing now in the swapchain
    // Where the player sits (head position and heading when the session starts). The panel's
    // position is counted from there, not from the runtime's origin, which can be anywhere.
    Pose m_anchor;
    bool m_anchorValid = false;
    int m_anchorTries = 0;
    // A placement moves the player's place and the position together. Until the worker has saved
    // the new position, the frame thread uses its own copy, so the panel never jumps in between.
    Position m_placedPos;
    uint32_t m_placeSeq = 0;
    PixelFormat m_pixelFormat;

    std::thread m_worker;
    std::atomic<bool> m_stop{false};

    std::mutex m_sharedMutex; // everything below is shared with the worker
    FrameState m_frame;
    Requests m_requests;
    Bitmap m_panelBmp, m_bannerBmp, m_menuBmp;
    bool m_panelDirty = false, m_bannerDirty = false, m_menuDirty = false;
    uint32_t m_menuBmpSerial = 0;
};

// A controller button watched by the worker: fires once each time it goes down. A button held
// when the game starts, or at the moment it is chosen, does not count.
struct PadTrigger {
    PadButton watched;
    bool wasDown = true;

    // 0: nothing; 1: pressed; 2: pressed while "paused" (the press is seen, and does not count).
    int poll(const PadButton& button, bool paused) {
        if (!button.valid()) {
            watched = PadButton();
            wasDown = true;
            return 0;
        }
        if (!(button == watched)) {
            watched = button;
            wasDown = true;
        }
        const bool down = padButtonDown(button);
        const bool fired = down && !wasDown;
        wasDown = down;
        return fired ? (paused ? 2 : 1) : 0;
    }
};

Overlay* g_overlay = nullptr; // created on first use, never destroyed (see DllMain notes)

Overlay& overlay() {
    if (!g_overlay) g_overlay = new Overlay();
    return *g_overlay;
}

void Overlay::onSessionCreated(XrSession session, const XrSessionCreateInfo* createInfo) {
    shutdown(); // a previous session that was never destroyed
    std::lock_guard<std::mutex> lock(m_frameMutex);
    for (auto* entry = static_cast<const XrBaseInStructure*>(createInfo->next); entry; entry = entry->next) {
        if (entry->type == XR_TYPE_GRAPHICS_BINDING_D3D11_KHR) {
            m_gfx = createGfxD3D11(reinterpret_cast<const XrGraphicsBindingD3D11KHR*>(entry)->device);
            break;
        }
        if (entry->type == XR_TYPE_GRAPHICS_BINDING_D3D12_KHR) {
            const auto* binding = reinterpret_cast<const XrGraphicsBindingD3D12KHR*>(entry);
            m_gfx = createGfxD3D12(binding->device, binding->queue);
            break;
        }
    }
    if (!m_gfx) {
        logf("session created with a graphics API other than Direct3D 11/12: overlay inactive");
        return;
    }
    m_session = session;
    m_initTried = false;
    m_ok = false;
    logf("session created (%s)", m_gfx->name());
}

void Overlay::onSessionDestroyed(XrSession session) {
    {
        std::lock_guard<std::mutex> lock(m_frameMutex);
        if (session != m_session) return;
    }
    shutdown();
}

void Overlay::shutdown() {
    m_stop = true;
    if (m_worker.joinable()) m_worker.join();
    m_stop = false;
    std::lock_guard<std::mutex> lock(m_frameMutex);
    releaseResources();
    m_gfx.reset();
    m_session = XR_NULL_HANDLE;
    m_ok = false;
}

void Overlay::disable(const char* why) {
    std::lock_guard<std::mutex> lock(m_frameMutex);
    if (m_ok) logf("overlay disabled for this session: %s", why);
    m_ok = false;
}

bool Overlay::createChain(Chain& chain, int64_t format, int width, int height) {
    XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    info.format = format;
    info.sampleCount = 1;
    info.width = static_cast<uint32_t>(width);
    info.height = static_cast<uint32_t>(height);
    info.faceCount = 1;
    info.arraySize = 1;
    info.mipCount = 1;
    if (XR_FAILED(g_next.CreateSwapchain(m_session, &info, &chain.handle))) {
        chain.handle = XR_NULL_HANDLE;
        return false;
    }
    return m_gfx->enumerateImages(g_next.EnumerateSwapchainImages, chain.handle, chain.images);
}

bool Overlay::initResources() {
    XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    space.poseInReferenceSpace.orientation.w = 1.0f;
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL; // the seat: fixed in the cockpit
    if (XR_FAILED(g_next.CreateReferenceSpace(m_session, &space, &m_local))) {
        logf("init failed: LOCAL space");
        return false;
    }
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW; // the head: for the alarm banner
    if (XR_FAILED(g_next.CreateReferenceSpace(m_session, &space, &m_view))) {
        logf("init failed: VIEW space");
        return false;
    }

    uint32_t count = 0;
    if (XR_FAILED(g_next.EnumerateSwapchainFormats(m_session, 0, &count, nullptr)) || count == 0) {
        logf("init failed: swapchain formats");
        return false;
    }
    std::vector<int64_t> formats(count);
    if (XR_FAILED(g_next.EnumerateSwapchainFormats(m_session, count, &count, formats.data()))) return false;
    formats.resize(count);
    const int64_t format = pickSwapchainFormat(formats, m_pixelFormat);
    if (format == 0) {
        logf("init failed: no 8-bit RGBA swapchain format offered");
        return false;
    }
    if (!createChain(m_panel, format, kPanelWidth, kPanelHeight) || !createChain(m_banner, format, kBannerWidth, kBannerHeight) ||
        !createChain(m_menu, format, kMenuWidth, kMenuHeight)) {
        logf("init failed: swapchain creation");
        return false;
    }
    logf("overlay ready (format %d, %s)", static_cast<int>(format), m_pixelFormat.srgb ? "sRGB" : "linear");
    return true;
}

void Overlay::releaseResources() {
    for (Chain* chain : {&m_panel, &m_banner, &m_menu}) {
        if (chain->handle != XR_NULL_HANDLE) g_next.DestroySwapchain(chain->handle);
        *chain = Chain();
    }
    if (m_local != XR_NULL_HANDLE) g_next.DestroySpace(m_local);
    if (m_view != XR_NULL_HANDLE) g_next.DestroySpace(m_view);
    m_local = m_view = XR_NULL_HANDLE;
    m_anchorValid = false;
    m_anchorTries = 0;
}

bool Overlay::locateHead(XrTime time, Pose& head) {
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    const XrSpaceLocationFlags needed = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if (XR_FAILED(g_next.LocateSpace(m_view, m_local, time, &loc)) || (loc.locationFlags & needed) != needed) return false;
    head.q = {loc.pose.orientation.x, loc.pose.orientation.y, loc.pose.orientation.z, loc.pose.orientation.w};
    head.p = {loc.pose.position.x, loc.pose.position.y, loc.pose.position.z};
    return true;
}

bool Overlay::uploadTo(Chain& chain, const Bitmap& bitmap) {
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    uint32_t index = 0;
    if (XR_FAILED(g_next.AcquireSwapchainImage(chain.handle, &acquire, &index))) return false;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    bool ok = XR_SUCCEEDED(g_next.WaitSwapchainImage(chain.handle, &wait));
    ok = ok && index < chain.images.size() && m_gfx->upload(chain.images[index], bitmap);
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    if (XR_FAILED(g_next.ReleaseSwapchainImage(chain.handle, &release))) ok = false;
    chain.hasContent = ok;
    if (ok) {
        chain.usedX = bitmap.usedX;
        chain.usedY = bitmap.usedY;
        chain.usedW = bitmap.usedW;
        chain.usedH = bitmap.usedH;
    }
    return ok;
}

bool Overlay::buildLayers(XrSession session, const XrFrameEndInfo* info, std::vector<const XrCompositionLayerBaseHeader*>& layers) {
    std::lock_guard<std::mutex> lock(m_frameMutex);
    if (session != m_session || !m_gfx) return false;
    if (!m_initTried) {
        m_initTried = true;
        m_ok = initResources();
        if (m_ok) {
            {
                // Nothing left over from an earlier session of the same game (VR switched off and on).
                std::lock_guard<std::mutex> shared(m_sharedMutex);
                m_frame = FrameState();
                m_requests = Requests();
                m_panelDirty = m_bannerDirty = m_menuDirty = false;
                m_menuBmpSerial = m_menuShown = 0;
                m_placeSeq = 0;
                m_recenterSeen = 0;
                m_placeAskSeen = 0;
                m_gazeWatch.reset();
            }
            m_stop = false;
            m_worker = std::thread([this] { workerMain(); });
        } else {
            releaseResources();
        }
    }
    if (!m_ok) return false;
    m_frames.fetch_add(1, std::memory_order_relaxed);

    // New drawings from the worker: at most one upload per frame.
    FrameState fs;
    Chain* target = nullptr;
    uint32_t menuSerial = 0;
    const bool canUpload = m_gfx->ready();
    {
        std::lock_guard<std::mutex> shared(m_sharedMutex);
        fs = m_frame;
        if (canUpload && m_panelDirty) {
            std::swap(m_stage, m_panelBmp);
            m_panelDirty = false;
            target = &m_panel;
        } else if (canUpload && m_bannerDirty) {
            std::swap(m_stage, m_bannerBmp);
            m_bannerDirty = false;
            target = &m_banner;
        } else if (canUpload && m_menuDirty) {
            std::swap(m_stage, m_menuBmp);
            m_menuDirty = false;
            menuSerial = m_menuBmpSerial;
            target = &m_menu;
        }
    }
    if (target && !uploadTo(*target, m_stage)) {
        logf("upload failed, will retry");
        std::lock_guard<std::mutex> shared(m_sharedMutex);
        m_requests.republish = true;
    } else if (target == &m_menu) {
        m_menuShown = menuSerial;
    }

    // The player's place: decided once, as soon as the runtime knows where the head is.
    if (!m_anchorValid && fs.ready) {
        Pose head;
        bool reused = false;
        if (locateHead(info->displayTime, head) && chooseAnchor(head, fs.hasSavedAnchor, fs.savedAnchor, m_anchor, reused)) {
            m_anchorValid = true;
            std::lock_guard<std::mutex> shared(m_sharedMutex);
            m_requests.anchored = true;
            m_requests.anchorReused = reused;
            m_requests.anchor = m_anchor;
        } else if (++m_anchorTries > 900) {
            // No tracking for a long while: better a panel somewhere than no panel.
            m_anchor = Pose();
            m_anchorValid = true;
            std::lock_guard<std::mutex> shared(m_sharedMutex);
            m_requests.anchorFallback = true;
        }
    }

    // Keyboard.
    if (m_trigToggle.poll(fs.keyToggle, isKeyDown)) {
        std::lock_guard<std::mutex> shared(m_sharedMutex);
        if (fs.ringing)
            m_requests.ack = true; // the key first silences a ringing alarm
        else
            m_requests.toggle = true;
    }
    {
        const bool stop = m_trigAlarmStop.poll(fs.keyAlarmStop, isKeyDown);
        const bool snooze = m_trigAlarmSnooze.poll(fs.keyAlarmSnooze, isKeyDown);
        if (stop || snooze) {
            std::lock_guard<std::mutex> shared(m_sharedMutex);
            if (stop) m_requests.alarmStop = true;
            if (snooze) m_requests.alarmSnooze = true;
        }
    }
    // The adjustment menu: its key opens and closes it; Ctrl+Up/Down go up and down (one line per
    // press), Ctrl+Left/Right change the tab or the value (for a value, a key held down repeats).
    if (m_trigMenu.poll(fs.keyMenu, isKeyDown)) {
        std::lock_guard<std::mutex> shared(m_sharedMutex);
        m_requests.menuToggle = true;
    }
    {
        const bool on = fs.menuOpen && isKeyDown(0x11) && !isKeyDown(0x12) && !isKeyDown(0x10);
        const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
        const bool left = on && isKeyDown(0x25), up = on && isKeyDown(0x26), right = on && isKeyDown(0x27), down = on && isKeyDown(0x28);
        const int steps = m_repRight.poll(right, nowMs) - m_repLeft.poll(left, nowMs);
        const int taps = (right && !m_rightWasDown ? 1 : 0) - (left && !m_leftWasDown ? 1 : 0);
        const int move = (down && !m_downWasDown ? 1 : 0) - (up && !m_upWasDown ? 1 : 0);
        m_leftWasDown = left;
        m_upWasDown = up;
        m_rightWasDown = right;
        m_downWasDown = down;
        if (steps != 0 || taps != 0 || move != 0) {
            std::lock_guard<std::mutex> shared(m_sharedMutex);
            m_requests.menuSteps += steps;
            m_requests.menuTaps += taps;
            m_requests.menuMove += move;
        }
        m_centerAsked = taps != 0 && move == 0 && fs.menuItem == kItemCenter;
    }
    if (fs.placeSeq != m_placeSeq) fs.pos = m_placedPos; // placed a moment ago, not saved yet
    const bool centerKey = m_trigCenter.poll(fs.keyCenter, isKeyDown);
    if (fs.recenterSeq != m_recenterSeen || centerKey) {
        // The "centre" key or controller button (the one that recentres the view in the game, typically),
        // chosen in the settings program or, for a button, in the menu: the place of the player is taken
        // again from the head, as it is now, so the clock comes back in front of them. Every setting stays.
        m_recenterSeen = fs.recenterSeq;
        Pose head, anchor;
        const bool ok = m_anchorValid && locateHead(info->displayTime, head) && anchorFromHead(head, anchor);
        std::lock_guard<std::mutex> shared(m_sharedMutex);
        if (ok) {
            m_anchor = anchor;
            m_requests.anchored = true;
            m_requests.anchorReused = false;
            m_requests.recentered = true;
            m_requests.anchor = anchor;
        } else {
            m_requests.recenterIgnored = true;
        }
    }
    if (m_centerAsked && m_anchorValid) {
        // "Centre in front of me", chosen in the menu: the clock goes straight ahead of where the player faces now.
        m_centerAsked = false;
        Pose head, anchor;
        Position placed;
        if (locateHead(info->displayTime, head) && centerOnHead(head, fs.pos, anchor, placed)) {
            std::lock_guard<std::mutex> shared(m_sharedMutex);
            m_anchor = anchor;
            m_requests.anchored = true;
            m_requests.anchorReused = false;
            m_requests.anchor = anchor;
            m_requests.place = true;
            m_requests.centered = true;
            m_requests.placePos = placed;
            m_requests.placeSeq = ++m_placeSeq;
            m_placedPos = fs.pos = placed;
        }
    }
    const bool placeKey = m_trigPlace.poll(fs.keyPlace, isKeyDown);
    const bool placeButton = fs.placeAskSeq != m_placeAskSeen;
    m_placeAskSeen = fs.placeAskSeq;
    if (m_anchorValid && (placeKey || placeButton)) {
        Pose head;
        if (locateHead(info->displayTime, head)) {
            // The panel goes where the player looks; only left/right and height change. The distance
            // is counted from where the head is now, so the panel can never end up against the face.
            Pose anchor = m_anchor;
            anchor.p = head.p;
            Position placed;
            bool ok = placeAtGaze(relativeTo(head, anchor), fs.pos, placed);
            if (!ok && anchorFromHead(head, anchor)) {
                // The player faces far away from where they faced at the start: start again from here.
                ok = placeAtGaze(relativeTo(head, anchor), fs.pos, placed);
            }
            std::lock_guard<std::mutex> shared(m_sharedMutex);
            if (ok) {
                m_anchor = anchor;
                m_requests.anchored = true;
                m_requests.anchorReused = false;
                m_requests.anchor = anchor;
                m_requests.place = true;
                m_requests.placePos = placed;
                m_requests.placeSeq = ++m_placeSeq;
                m_placedPos = fs.pos = placed;
            } else {
                m_requests.placeIgnored = true;
            }
        }
    }

    // Gaze mode: the clock appears while the head points towards it.
    bool looked = false;
    if (fs.gaze && m_panel.hasContent && m_anchorValid) {
        Pose head;
        if (locateHead(info->displayTime, head)) {
            const Pose panel = compose(m_anchor, poseFromPosition(fs.pos));
            const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
            looked = m_gazeWatch.update(gazeAngleDeg(head, panel.p), fs.gazeDeg, nowMs);
        } else {
            m_gazeWatch.reset();
        }
    } else {
        m_gazeWatch.reset();
    }

    bool added = false;
    if ((fs.visible || looked) && m_panel.hasContent && m_anchorValid) {
        const Pose pose = compose(m_anchor, poseFromPosition(fs.pos));
        const double mpp = kPanelMetersPerPixel * fs.sizePercent / 100.0;
        XrCompositionLayerQuad& q = m_quadPanel;
        q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
        q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        q.space = m_local;
        q.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        q.subImage.swapchain = m_panel.handle;
        q.subImage.imageRect.offset = {m_panel.usedX, m_panel.usedY};
        q.subImage.imageRect.extent = {m_panel.usedW, m_panel.usedH};
        q.pose.orientation = {static_cast<float>(pose.q.x), static_cast<float>(pose.q.y), static_cast<float>(pose.q.z),
                              static_cast<float>(pose.q.w)};
        q.pose.position = {static_cast<float>(pose.p.x), static_cast<float>(pose.p.y), static_cast<float>(pose.p.z)};
        q.size = {static_cast<float>(m_panel.usedW * mpp), static_cast<float>(m_panel.usedH * mpp)};
        layers.push_back(reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q));
        added = true;
    }
    if (fs.ringing && m_banner.hasContent && m_banner.usedW > 0) {
        // In front of the eyes, swaying from side to side so it cannot be missed.
        const double t = std::chrono::duration<double>(Clock::now() - fs.ringStart).count();
        const double mpp = kBannerWidthMeters / m_banner.usedW;
        XrCompositionLayerQuad& q = m_quadBanner;
        q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
        q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        q.space = m_view;
        q.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        q.subImage.swapchain = m_banner.handle;
        q.subImage.imageRect.offset = {m_banner.usedX, m_banner.usedY};
        q.subImage.imageRect.extent = {m_banner.usedW, m_banner.usedH};
        q.pose.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
        q.pose.position = {static_cast<float>(0.12 * std::sin(2.0 * kPi * 0.5 * t)),
                           static_cast<float>(-0.10 + 0.02 * std::sin(2.0 * kPi * 1.0 * t)), -1.1f};
        q.size = {static_cast<float>(m_banner.usedW * mpp), static_cast<float>(m_banner.usedH * mpp)};
        layers.push_back(reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q));
        added = true;
    }
    if (fs.menuOpen && m_menu.hasContent && m_menu.usedW > 0 && m_menuShown >= fs.menuOpenSerial) {
        // Follows the head, above the centre of the view, so that it never hides the clock being moved.
        // Its top edge stays where it is when the number of lines changes from one tab to the other.
        const double mpp = kMenuWidthMeters / kMenuWidth;
        XrCompositionLayerQuad& q = m_quadMenu;
        q = XrCompositionLayerQuad{XR_TYPE_COMPOSITION_LAYER_QUAD};
        q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        q.space = m_view;
        q.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        q.subImage.swapchain = m_menu.handle;
        q.subImage.imageRect.offset = {m_menu.usedX, m_menu.usedY};
        q.subImage.imageRect.extent = {m_menu.usedW, m_menu.usedH};
        q.pose.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
        q.pose.position = {0.0f, static_cast<float>(0.25 - m_menu.usedH * mpp / 2), -1.0f};
        q.size = {static_cast<float>(m_menu.usedW * mpp), static_cast<float>(m_menu.usedH * mpp)};
        layers.push_back(reinterpret_cast<const XrCompositionLayerBaseHeader*>(&q));
        added = true;
    }
    return added;
}

// Background thread: reads the settings, runs the alarm, draws the bitmaps. Nothing here can
// slow the game's frame down.
void Overlay::workerMain() {
    const std::wstring path = configPath();
    const std::string game = gameName();
    const std::string sysLocale = systemLocale();

    Config cfg;
    Position loggedPos;
    bool posLogged = false;
    bool seenVisible = true, keyUsed = false, keyVisible = true;
    bool hasSavedAnchor = false;
    Pose savedAnchor;
    uint32_t savedPlaceSeq = 0;
    // Adjustment menu. Values changed there are applied at once and saved a moment later (or when
    // the menu closes): the position in this game's own section, the rest with the general settings.
    bool menuOpen = false, menuDrawn = false;
    MenuState menu; // the tab and the line selected; kept while the game runs
    Clock::time_point menuTouched{}, lastEdit{};
    bool unsavedPos = false, unsavedLook = false, unsavedButton = false, unsavedMode = false, unsavedAlarm = false, menuOpening = false;
    // The controller buttons of the commands, and the choice of the one that recentres from the
    // menu ("press the button").
    PadTrigger padToggle, padPlace, padMenu, padCenter, padStop, padSnooze;
    uint32_t recenterSeq = 0, placeAskSeq = 0;
    // Glance mode: the clock is shown until then.
    Clock::time_point peekUntil{};
    // The frames of the game counted at the last look, and when the count last moved.
    uint32_t framesSeen = 0;
    Clock::time_point lastFrameAt{};
    FpsMeter fpsMeter;
    int utcOffset = 0;
    Clock::time_point learnStart{};
    MenuView lastMenu;
    uint32_t menuSerial = 0, menuOpenSerial = 0;
    uint64_t stamp = ~0ull;
    Clock::time_point lastCheck{};
    bool first = true;

    // Reads the file again, applies a change, saves it, and reloads the settings from the result.
    auto persist = [&](const std::function<void(Ini&)>& change) {
        Ini ini;
        std::string text;
        if (readFile(path, text))
            ini.parse(text);
        else
            cfg.store(ini); // no file yet: start from the full set of settings
        if (unsavedPos) storePosition(ini, game, cfg.positionFor(game));
        if (unsavedLook) {
            ini.set("general", "taille", std::to_string(cfg.sizePercent));
            ini.set("general", "luminosite", std::to_string(cfg.brightness));
            ini.set("general", "fond_opacite", std::to_string(cfg.bgOpacity));
            ini.set("general", "menu_fermeture_s", std::to_string(cfg.menuCloseSeconds));
            // How the clock is shown, only when it was chosen here.
            if (unsavedMode) {
                ini.set("general", "coup_oeil", cfg.peek ? "1" : "0");
                ini.set("general", "regard", cfg.gaze ? "1" : "0");
                ini.set("general", "regard_zone", std::to_string(cfg.gazeZone));
            }
            // The controller button only when it was chosen here: the settings program can choose it too.
            if (unsavedButton) {
                ini.set("general", "bouton_centrer", formatPadButton(cfg.centerButton));
                ini.set("general", "touche_centrer", formatHotkey(cfg.keyCenter));
            }
        }
        if (unsavedAlarm) {
            // The alarms as set in the menu; their messages are written in the settings program only.
            for (int i = 0; i < kAlarmCount; i++) {
                const std::string sec = alarmSection(i);
                char hm[16];
                std::snprintf(hm, sizeof(hm), "%02d:%02d", cfg.alarms[i].hour, cfg.alarms[i].minute);
                ini.set(sec, "active", cfg.alarms[i].enabled ? "1" : "0");
                ini.set(sec, "heure", hm);
                ini.set(sec, "repeter", cfg.alarms[i].repeat ? "1" : "0");
            }
        }
        unsavedPos = unsavedLook = unsavedButton = unsavedMode = unsavedAlarm = false;
        change(ini);
        if (!writeFileAtomic(path, ini.serialize())) logf("could not save %s", narrow(path).c_str());
        cfg.load(ini);
        stamp = fileStamp(path);
    };

    Alarm alarms[kAlarmCount];
    struct AlarmCfg {
        bool enabled;
        int hour, minute;
        bool repeat;
        int ring;
        bool operator==(const AlarmCfg& o) const {
            return enabled == o.enabled && hour == o.hour && minute == o.minute && repeat == o.repeat && ring == o.ring;
        }
    };
    AlarmCfg appliedAlarm[kAlarmCount];
    for (AlarmCfg& applied : appliedAlarm) applied = AlarmCfg{false, -1, -1, false, 0};
    bool ringing = false;
    Clock::time_point ringStart{}, lastSound{};
    int ringHour = 0, ringMinute = 0;

    PanelContent lastPanel;
    bool panelDrawn = false;

    while (!m_stop) {
        const Clock::time_point tick = Clock::now();
        if (first || tick - lastCheck > std::chrono::milliseconds(400)) {
            lastCheck = tick;
            const uint64_t s = fileStamp(path);
            // Values changed in the menu and not saved yet are not overwritten: the file is read when they are.
            if (s != stamp && !unsavedPos && !unsavedLook && !unsavedAlarm) {
                stamp = s;
                Ini ini;
                std::string text;
                if (readFile(path, text)) ini.parse(text);
                cfg.load(ini);
                if (first) {
                    // Read once, at the start: the player's place kept from the last time this game was played.
                    hasSavedAnchor = loadAnchor(ini, game, savedAnchor);
                    if (dropOutdatedPosition(ini, game)) {
                        persist([&](Ini& file) { dropOutdatedPosition(file, game); });
                        logf("own position of this game saved by an older version (counted from another origin): removed, "
                             "the setting for all games is used");
                    }
                }
                if (first) logf("hourVR %s, settings loaded (%s)", HOURVR_VERSION, s ? "file" : "defaults");
                else logf("settings read again after a change");
            }
            first = false;
            utcOffset = utcOffsetMinutes();
        }
        const WallTime wall = nowWall();
        const int64_t now = toSeconds(wall);

        Requests req;
        {
            std::lock_guard<std::mutex> shared(m_sharedMutex);
            req = m_requests;
            m_requests = Requests();
        }
        // The controller buttons of the commands do what their keys do. None counts while the menu
        // waits for the button that recentres to be pressed.
        // In the log: which command came from where, to understand a button that does something else.
        // A button that shows something counts only while the game shows its picture: pressed during
        // a loading screen, it would open the menu or show the clock without the player seeing anything.
        // The buttons of the alarm always count: it can be heard without a picture.
        const uint32_t framesNow = m_frames.load(std::memory_order_relaxed);
        if (framesNow != framesSeen) {
            framesSeen = framesNow;
            lastFrameAt = tick;
        }
        const bool gameShows = tick - lastFrameAt < std::chrono::milliseconds(500);
        const auto buttonPressed = [&](PadTrigger& trigger, const PadButton& button, const char* what, bool needsPicture) {
            const int press = trigger.poll(button, menu.learning || (needsPicture && !gameShows));
            if (press == 2 && !menu.learning)
                logf("button %d of %s (%s): ignored, the game shows nothing at the moment", button.button + 1, button.name.c_str(), what);
            if (press != 1) return false;
            logf("button %d of %s: %s", button.button + 1, button.name.c_str(), what);
            return true;
        };
        if (req.toggle || req.ack) logf("key: show / hide%s", req.ack ? " (stops the alarm)" : "");
        if (req.menuToggle) logf("key: menu");
        if (buttonPressed(padToggle, cfg.toggleButton, "show / hide", !ringing)) {
            if (ringing)
                req.ack = true; // as the key: first silences a ringing alarm
            else
                req.toggle = true;
        }
        if (buttonPressed(padMenu, cfg.menuButton, "menu", true)) req.menuToggle = true;
        if (buttonPressed(padStop, cfg.alarmStopButton, "stop the alarm", false)) req.alarmStop = true;
        if (buttonPressed(padSnooze, cfg.alarmSnoozeButton, "ring again later", false)) req.alarmSnooze = true;
        if (buttonPressed(padPlace, cfg.placeButton, "place here", true)) placeAskSeq++;
        if (buttonPressed(padCenter, cfg.centerButton, "centre", true)) recenterSeq++;
        // The key in the game hides or shows for this session only: the next game starts as the
        // settings program says. Changing that setting takes over again at once.
        if (cfg.visible != seenVisible) {
            seenVisible = cfg.visible;
            keyUsed = false;
        }
        // In glance and gaze modes the clock stays hidden and the same key shows it for a few seconds.
        const auto glance = [&] { peekUntil = tick + std::chrono::seconds(cfg.peekSeconds); };
        const bool shown = keyUsed ? keyVisible : cfg.visible;
        if (req.toggle) {
            if (cfg.hiddenMode()) {
                glance();
            } else {
                keyUsed = true;
                keyVisible = !shown;
            }
        }
        if (req.anchored) {
            logf("player's place %s: x=%.2f y=%.2f z=%.2f m, heading %.0f degrees",
                 req.anchorReused ? "kept from the last session" : req.recentered ? "retaken with the centre key or button" : "taken from the head",
                 req.anchor.p.x, req.anchor.p.y, req.anchor.p.z,
                 2.0 * std::atan2(req.anchor.q.y, req.anchor.q.w) * 180.0 / kPi);
            if (!req.anchorReused) persist([&](Ini& ini) { storeAnchor(ini, game, req.anchor); });
        }
        if (req.anchorFallback) {
            logf("no head position from the runtime: the panel is placed from the runtime's origin");
            persist([&](Ini& ini) { storeAnchor(ini, game, Pose()); }); // so that a position set in this game is kept next time
        }
        if (req.place) {
            if (cfg.hiddenMode()) {
                glance();
            } else if (!(keyUsed ? keyVisible : cfg.visible)) { // placing the panel also shows it
                keyUsed = true;
                keyVisible = true;
            }
            persist([&](Ini& ini) { storePosition(ini, game, req.placePos); });
            savedPlaceSeq = req.placeSeq;
            logf("panel %s: x=%.1f y=%.1f dist=%.1f rot=%.1f incl=%.1f", req.centered ? "centred in front of the player" : "placed",
                 req.placePos.xCm, req.placePos.yCm, req.placePos.distCm, req.placePos.yawDeg, req.placePos.pitchDeg);
        }
        if (req.placeIgnored) logf("placement ignored: the gaze does not reach the panel's distance");
        if (req.recenterIgnored) logf("centre key or button: the head could not be located, nothing changed");
        if (req.menuToggle) {
            menuOpen = !menuOpen;
            menuTouched = tick;
            logf("menu %s%s", menuOpen ? "opened" : "closed", cfg.gaze ? " (gaze mode)" : cfg.peek ? " (glance mode)" : "");
            if (menuOpen) {
                menuDrawn = false;
                menuOpening = true;
                // Adjusting the clock also shows it (in glance and gaze modes: while the menu is open).
                if (!cfg.hiddenMode() && !(keyUsed ? keyVisible : cfg.visible)) {
                    keyUsed = true;
                    keyVisible = true;
                }
            }
        }
        if (menuOpen && (req.menuMove != 0 || req.menuSteps != 0 || req.menuTaps != 0)) {
            menuMoveRow(menu, req.menuMove);
            menuMoveTab(menu, req.menuTaps); // on the row of tabs only
            Position pos = cfg.positionFor(game);
            const int changed = adjustFromMenu(menuItem(menu), req.menuSteps, pos, cfg); // on an option only
            if (changed & kMenuPosition) {
                cfg.gamePos[toLower(game)] = pos;
                unsavedPos = true;
            }
            if (changed & kMenuLook) unsavedLook = true;
            if (changed != kMenuNothing) lastEdit = tick;
            if (adjustModeFromMenu(menuItem(menu), req.menuTaps, cfg) & kMenuLook) {
                unsavedLook = unsavedMode = true;
                lastEdit = tick;
                if (!cfg.hiddenMode()) { // "always", chosen in the headset: the clock is shown
                    keyUsed = true;
                    keyVisible = true;
                }
                static const char* const names[kShowModes] = {"always", "at a glance", "when looked at"};
                logf("clock shown: %s%s", names[showMode(cfg)], cfg.gaze ? (cfg.gazeZone == 0 ? " (narrow zone)" : cfg.gazeZone == 2 ? " (wide zone)" : " (medium zone)") : "");
            }
            if (adjustAlarmFromMenu(menuItem(menu), req.menuSteps, req.menuTaps, menu, cfg, now) & kMenuAlarm) {
                unsavedAlarm = true; // applied at once (see the alarms below), saved a moment later
                lastEdit = tick;
            }
            if (menuItem(menu) == kItemCenterButton && req.menuMove == 0) {
                if (req.menuTaps > 0) { // right: the next controller button pressed becomes the one
                    menu.learning = true;
                    learnStart = tick;
                    padsLearnBegin();
                } else if (req.menuTaps < 0) { // left: none
                    menu.learning = false;
                    if (cfg.centerButton.valid() || cfg.keyCenter.vk != 0) {
                        cfg.centerButton = PadButton();
                        cfg.keyCenter = Hotkey();
                        unsavedLook = unsavedButton = true;
                        lastEdit = tick;
                        logf("controller button: none");
                    }
                }
            } else if (req.menuMove != 0) {
                menu.learning = false;
            }
            menuTouched = tick;
        }
        if (menu.learning) {
            PadButton pressed;
            if (!menuOpen) {
                menu.learning = false;
            } else if (padsLearnPoll(pressed)) {
                cfg.centerButton = pressed;
                cfg.keyCenter = Hotkey(); // one key or one button, as in the settings program
                unsavedLook = unsavedButton = true;
                lastEdit = tick;
                menu.learning = false;
                menuTouched = tick;
                logf("controller button chosen: button %d of %s (%s)", pressed.button + 1, pressed.name.c_str(), pressed.device.c_str());
            } else if (tick - learnStart > std::chrono::seconds(10)) {
                menu.learning = false; // nothing pressed
                menuTouched = tick;
            } else {
                menuTouched = tick; // the menu stays open while it waits
            }
        }
        // The menu closes by itself after the chosen time without a key; every key starts the count again.
        const double menuIdle = std::chrono::duration<double>(tick - menuTouched).count();
        if (menuOpen && menuIdle >= cfg.menuCloseSeconds) {
            menuOpen = false;
            logf("menu closed by itself after %d s", cfg.menuCloseSeconds);
        }
        if ((unsavedPos || unsavedLook || unsavedAlarm) && (!menuOpen || tick - lastEdit > std::chrono::milliseconds(700))) {
            const bool moved = unsavedPos, look = unsavedLook;
            persist([](Ini&) {});
            const Position& p = cfg.positionFor(game);
            if (moved)
                logf("panel adjusted in the game: x=%.1f y=%.1f dist=%.1f rot=%.1f incl=%.1f", p.xCm, p.yCm, p.distCm, p.yawDeg, p.pitchDeg);
            else if (!look)
                logf("alarms adjusted in the game");
            else
                logf("look adjusted in the game: size %d %%, brightness %d %%, background %d %%", cfg.sizePercent, cfg.brightness, cfg.bgOpacity);
        }
        if (req.republish) {
            panelDrawn = false;
            menuDrawn = false;
        }

        // Alarms. The show/hide key and the "stop" key silence what rings; "ring again later" too, and
        // what rang comes back after the chosen delay. "Stop" with nothing ringing drops a ring planned that way.
        if (req.ack || (req.alarmStop && ringing)) {
            for (Alarm& alarm : alarms) alarm.acknowledge();
            if (ringing) logf("alarm stopped");
        } else if (req.alarmStop) {
            bool dropped = false;
            for (Alarm& alarm : alarms) {
                dropped = dropped || alarm.snoozed();
                alarm.cancelSnooze();
            }
            if (dropped) logf("alarm: the ring planned for later is dropped");
        }
        if (req.alarmSnooze && ringing) {
            for (Alarm& alarm : alarms) alarm.snooze(now, cfg.snoozeMinutes);
            logf("alarm: rings again in %d minute(s)", cfg.snoozeMinutes);
        }
        const std::string lang = resolveLanguage(cfg.language, sysLocale);
        for (int i = 0; i < kAlarmCount; i++) {
            const AlarmSetting& set = cfg.alarms[i];
            const AlarmCfg wanted{set.enabled, set.hour, set.minute, set.repeat, cfg.alarmRingSeconds};
            if (!(wanted == appliedAlarm[i])) {
                alarms[i].configure(wanted.enabled, wanted.hour, wanted.minute, wanted.repeat, wanted.ring, now);
                appliedAlarm[i] = wanted;
            }
            const Alarm::Event ev = alarms[i].tick(now);
            if (ev == Alarm::Event::Started) {
                ringing = true;
                ringStart = tick;
                lastSound = Clock::time_point{};
                ringHour = alarms[i].hour();
                ringMinute = alarms[i].minute();
                Bitmap banner;
                if (renderBanner(widen(bannerText(lang, ringHour, ringMinute, set.message)), widen(cfg.font), m_pixelFormat, banner)) {
                    std::lock_guard<std::mutex> shared(m_sharedMutex);
                    m_bannerBmp = std::move(banner);
                    m_bannerDirty = true;
                }
                logf("alarm %d (%02d:%02d) rings", i + 1, ringHour, ringMinute);
            } else if (ev == Alarm::Event::Stopped) {
                ringing = false;
                for (const Alarm& other : alarms) ringing = ringing || other.ringing();
            }
            if (alarms[i].takeDisableRequest()) {
                // An alarm that rings once switches itself off in the settings.
                persist([&](Ini& ini) { ini.set(alarmSection(i), "active", "0"); });
                appliedAlarm[i].enabled = false;
            }
        }
        if (ringing && cfg.alarmSound && tick - lastSound > std::chrono::seconds(3)) {
            lastSound = tick;
            playAlarmSound();
        }

        // Panel.
        PanelContent content;
        content.time = widen(formatClock(wall, cfg.format24h));
        if (cfg.showDate) content.date = formatDate(wall, cfg.language);
        if (cfg.utcFor(game)) content.utc = widen(utcLine(wall, utcOffset));
        if (ringing) {
            char hm[16];
            std::snprintf(hm, sizeof(hm), " %02d:%02d", ringHour, ringMinute);
            content.alarm = widen(alarmLabel(lang) + hm);
            content.alarmRed = true;
        } else {
            // Of the three alarms, the one that rings next (a "ring again later" included).
            int64_t next = 0;
            for (const Alarm& alarm : alarms) {
                const int64_t at = alarm.nextAt();
                if (at != 0 && (next == 0 || at < next)) next = at;
            }
            if (next != 0) {
                const WallTime when = fromSeconds(next);
                content.alarm = widen(alarmLine(lang, when.hour, when.minute, std::max<int64_t>(0, next - now)));
            }
        }
        {
            const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(tick.time_since_epoch()).count();
            const int fps = fpsMeter.update(m_frames.load(std::memory_order_relaxed), nowMs);
            if (cfg.showFps && fps > 0) content.fps = widen(fpsLine(fps));
        }
        content.textColor = dimColor(cfg.textColor, cfg.brightness);
        content.bgOpacity = cfg.bgOpacity;
        content.font = widen(cfg.font);
        if (!panelDrawn || !(content == lastPanel)) {
            Bitmap panel;
            if (renderPanel(content, m_pixelFormat, panel)) {
                std::lock_guard<std::mutex> shared(m_sharedMutex);
                m_panelBmp = std::move(panel);
                m_panelDirty = true;
            }
            lastPanel = content;
            panelDrawn = true;
        }

        if (menuOpen) {
            const int secondsLeft = static_cast<int>(std::ceil(cfg.menuCloseSeconds - menuIdle));
            const MenuText text = menuText(lang, menu, cfg.positionFor(game), cfg, secondsLeft, now);
            MenuView view;
            for (const auto& name : text.tabs) view.tabs.push_back(widen(name));
            view.tab = menu.tab;
            for (const auto& item : text.items) view.items.emplace_back(widen(item.first), widen(item.second));
            view.row = menu.row;
            view.help = widen(text.help);
            view.countdown = widen(text.countdown);
            if (!menuDrawn || !(view == lastMenu)) {
                Bitmap menu;
                const bool drawn = renderMenu(view, m_pixelFormat, menu);
                if (drawn) {
                    std::lock_guard<std::mutex> shared(m_sharedMutex);
                    m_menuBmp = std::move(menu);
                    m_menuDirty = true;
                    m_menuBmpSerial = ++menuSerial;
                }
                if (menuOpening) {
                    // Nothing older than this drawing is shown: no menu of the last time for a frame or two.
                    menuOpenSerial = drawn ? menuSerial : menuSerial + 1;
                    menuOpening = false;
                }
                lastMenu = std::move(view);
                menuDrawn = true;
            }
        }

        {
            std::lock_guard<std::mutex> shared(m_sharedMutex);
            m_frame.hasSavedAnchor = hasSavedAnchor;
            m_frame.savedAnchor = savedAnchor;
            m_frame.ready = true;
            m_frame.visible = cfg.hiddenMode() ? (menuOpen || tick < peekUntil) : (keyUsed ? keyVisible : cfg.visible);
            m_frame.gaze = cfg.gaze;
            m_frame.gazeDeg = cfg.gazeDegrees();
            m_frame.ringing = ringing;
            m_frame.ringStart = ringStart;
            m_frame.pos = cfg.positionFor(game);
            m_frame.placeSeq = savedPlaceSeq;
            if (!posLogged || !(m_frame.pos == loggedPos)) {
                // In the log: which position this game really uses, each time it changes.
                loggedPos = m_frame.pos;
                posLogged = true;
                logf("position in use (%s): x=%.1f y=%.1f dist=%.1f rot=%.1f incl=%.1f",
                     cfg.gamePos.count(toLower(game)) ? "own setting of this game" : "setting for all games", loggedPos.xCm, loggedPos.yCm,
                     loggedPos.distCm, loggedPos.yawDeg, loggedPos.pitchDeg);
            }
            m_frame.sizePercent = cfg.sizePercent;
            m_frame.keyToggle = cfg.keyToggle;
            m_frame.keyPlace = cfg.keyPlace;
            m_frame.keyMenu = cfg.keyMenu;
            m_frame.keyCenter = cfg.keyCenter;
            m_frame.keyAlarmStop = cfg.keyAlarmStop;
            m_frame.keyAlarmSnooze = cfg.keyAlarmSnooze;
            m_frame.placeAskSeq = placeAskSeq;
            m_frame.menuOpen = menuOpen;
            m_frame.menuItem = menuOpen ? menuItem(menu) : -1;
            m_frame.recenterSeq = recenterSeq;
            m_frame.menuOpenSerial = menuOpenSerial;
        }

        for (int i = 0; i < 3 && !m_stop; i++) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    padsStop();
}

// ---------------------------------------------------------------------------------------------
// Hooked OpenXR functions
// ---------------------------------------------------------------------------------------------
XrResult XRAPI_CALL hk_xrCreateSession(XrInstance instance, const XrSessionCreateInfo* createInfo, XrSession* session) {
    const XrResult result = g_next.CreateSession(instance, createInfo, session);
    if (XR_SUCCEEDED(result) && createInfo && session) {
        try {
            overlay().onSessionCreated(*session, createInfo);
        } catch (...) {
            logf("exception in xrCreateSession hook");
        }
    }
    return result;
}

XrResult XRAPI_CALL hk_xrDestroySession(XrSession session) {
    try {
        overlay().onSessionDestroyed(session);
    } catch (...) {
    }
    return g_next.DestroySession(session);
}

XrResult XRAPI_CALL hk_xrEndFrame(XrSession session, const XrFrameEndInfo* frameEndInfo) {
    // Nothing is added to a frame without layers (loading screens and the like).
    if (!frameEndInfo || frameEndInfo->layerCount == 0 || !frameEndInfo->layers) return g_next.EndFrame(session, frameEndInfo);

    std::vector<const XrCompositionLayerBaseHeader*> layers;
    bool added = false;
    try {
        layers.assign(frameEndInfo->layers, frameEndInfo->layers + frameEndInfo->layerCount);
        added = overlay().buildLayers(session, frameEndInfo, layers);
    } catch (...) {
        added = false;
        overlay().disable("exception while preparing the frame");
    }
    if (!added) return g_next.EndFrame(session, frameEndInfo);

    XrFrameEndInfo info = *frameEndInfo;
    info.layerCount = static_cast<uint32_t>(layers.size());
    info.layers = layers.data();
    const XrResult result = g_next.EndFrame(session, &info);
    if (XR_FAILED(result)) {
        // The frame was refused with our layers in it: submit the game's own frame and step aside.
        char why[64];
        std::snprintf(why, sizeof(why), "xrEndFrame failed with our layers (%d)", static_cast<int>(result));
        overlay().disable(why);
        return g_next.EndFrame(session, frameEndInfo);
    }
    return result;
}

XrResult XRAPI_CALL hk_xrDestroyInstance(XrInstance instance) {
    try {
        overlay().shutdown(); // the worker thread must be gone before the DLL can be unloaded
    } catch (...) {
    }
    const PFN_xrDestroyInstance next = g_next.DestroyInstance;
    if (instance == g_instance) {
        g_instance = XR_NULL_HANDLE;
        g_next.complete = false;
    }
    return next(instance);
}

XrResult XRAPI_CALL hk_xrGetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* function) {
    const XrResult result = g_next.GetInstanceProcAddr(instance, name, function);
    if (XR_FAILED(result) || !name || !function || !*function || !g_next.complete) return result;
    if (std::strcmp(name, "xrCreateSession") == 0)
        *function = reinterpret_cast<PFN_xrVoidFunction>(hk_xrCreateSession);
    else if (std::strcmp(name, "xrDestroySession") == 0)
        *function = reinterpret_cast<PFN_xrVoidFunction>(hk_xrDestroySession);
    else if (std::strcmp(name, "xrEndFrame") == 0)
        *function = reinterpret_cast<PFN_xrVoidFunction>(hk_xrEndFrame);
    else if (std::strcmp(name, "xrDestroyInstance") == 0)
        *function = reinterpret_cast<PFN_xrVoidFunction>(hk_xrDestroyInstance);
    return result;
}

XrResult XRAPI_CALL hk_xrCreateApiLayerInstance(const XrInstanceCreateInfo* info, const XrApiLayerCreateInfo* apiLayerInfo,
                                                XrInstance* instance) {
    if (!apiLayerInfo || apiLayerInfo->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_CREATE_INFO ||
        apiLayerInfo->structVersion != XR_API_LAYER_CREATE_INFO_STRUCT_VERSION || !apiLayerInfo->nextInfo ||
        apiLayerInfo->nextInfo->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_NEXT_INFO ||
        apiLayerInfo->nextInfo->structVersion != XR_API_LAYER_NEXT_INFO_STRUCT_VERSION ||
        std::strcmp(apiLayerInfo->nextInfo->layerName, kLayerName) != 0 || !apiLayerInfo->nextInfo->nextGetInstanceProcAddr ||
        !apiLayerInfo->nextInfo->nextCreateApiLayerInstance) {
        return XR_ERROR_INITIALIZATION_FAILED;
    }

    // Hand the rest of the chain to the next layer / the runtime.
    XrApiLayerCreateInfo chain = *apiLayerInfo;
    chain.nextInfo = apiLayerInfo->nextInfo->next;
    const XrResult result = apiLayerInfo->nextInfo->nextCreateApiLayerInstance(info, &chain, instance);
    if (XR_FAILED(result)) return result;

    Next next;
    next.GetInstanceProcAddr = apiLayerInfo->nextInfo->nextGetInstanceProcAddr;
    bool complete = true;
    auto resolve = [&](const char* name, void* target) {
        PFN_xrVoidFunction fn = nullptr;
        if (XR_FAILED(next.GetInstanceProcAddr(*instance, name, &fn)) || !fn) complete = false;
        *static_cast<PFN_xrVoidFunction*>(target) = fn;
    };
    resolve("xrDestroyInstance", &next.DestroyInstance);
    resolve("xrCreateSession", &next.CreateSession);
    resolve("xrDestroySession", &next.DestroySession);
    resolve("xrEndFrame", &next.EndFrame);
    resolve("xrCreateReferenceSpace", &next.CreateReferenceSpace);
    resolve("xrDestroySpace", &next.DestroySpace);
    resolve("xrLocateSpace", &next.LocateSpace);
    resolve("xrEnumerateSwapchainFormats", &next.EnumerateSwapchainFormats);
    resolve("xrCreateSwapchain", &next.CreateSwapchain);
    resolve("xrDestroySwapchain", &next.DestroySwapchain);
    resolve("xrEnumerateSwapchainImages", &next.EnumerateSwapchainImages);
    resolve("xrAcquireSwapchainImage", &next.AcquireSwapchainImage);
    resolve("xrWaitSwapchainImage", &next.WaitSwapchainImage);
    resolve("xrReleaseSwapchainImage", &next.ReleaseSwapchainImage);
    next.complete = complete;

    try {
        overlay().shutdown(); // leftovers of an earlier instance
    } catch (...) {
    }
    g_next = next;
    g_instance = *instance;
    logf("hourVR %s loaded in %s%s", HOURVR_VERSION, info ? info->applicationInfo.applicationName : "?",
         complete ? "" : " (functions missing: inactive)");
    return result;
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Exports
// ---------------------------------------------------------------------------------------------
extern "C" {

__declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(const XrNegotiateLoaderInfo* loaderInfo, const char* layerName,
                                                                              XrNegotiateApiLayerRequest* apiLayerRequest) {
    if (!loaderInfo || !apiLayerRequest || loaderInfo->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO ||
        loaderInfo->structVersion != XR_LOADER_INFO_STRUCT_VERSION || loaderInfo->structSize != sizeof(XrNegotiateLoaderInfo) ||
        apiLayerRequest->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST ||
        apiLayerRequest->structVersion != XR_API_LAYER_INFO_STRUCT_VERSION ||
        apiLayerRequest->structSize != sizeof(XrNegotiateApiLayerRequest)) {
        return XR_ERROR_INITIALIZATION_FAILED;
    }
    if (layerName && std::strcmp(layerName, kLayerName) != 0) return XR_ERROR_INITIALIZATION_FAILED;
    if (loaderInfo->minInterfaceVersion > XR_CURRENT_LOADER_API_LAYER_VERSION ||
        loaderInfo->maxInterfaceVersion < XR_CURRENT_LOADER_API_LAYER_VERSION || loaderInfo->minApiVersion > XR_CURRENT_API_VERSION ||
        loaderInfo->maxApiVersion < XR_MAKE_VERSION(1, 0, 0)) {
        return XR_ERROR_INITIALIZATION_FAILED;
    }
    apiLayerRequest->layerInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
    apiLayerRequest->layerApiVersion = XR_CURRENT_API_VERSION;
    apiLayerRequest->getInstanceProcAddr = hk_xrGetInstanceProcAddr;
    apiLayerRequest->createApiLayerInstance = hk_xrCreateApiLayerInstance;
    return XR_SUCCESS;
}

// Test hooks (used by the automated tests only).
__declspec(dllexport) void hourvr_test_set_time(const char* text) { setTestTime(text); }
__declspec(dllexport) void hourvr_test_set_keys(const int* vks, int count) { setTestKeys(vks, count); }
__declspec(dllexport) void hourvr_test_set_pad(const char* device, const char* name, int button) { setTestPad(device, name, button); }
__declspec(dllexport) void hourvr_test_set_utc_offset(int minutes) { setTestUtcOffset(minutes); }

// For the settings program, which loads this file to let the player choose the "centre" button by
// pressing it: the controllers are read here and nowhere else, so both sides name them the same way.
// To call from one thread. Texts are UTF-8.
__declspec(dllexport) int hourvr_pads_learn_begin() {
    padsLearnBegin();
    return padsCount();
}
__declspec(dllexport) int hourvr_pads_learn_poll(char* device, int deviceSize, char* name, int nameSize, int* button) {
    PadButton pressed;
    if (!device || !name || !button || deviceSize < 1 || nameSize < 1 || !padsLearnPoll(pressed)) return 0;
    std::snprintf(device, static_cast<size_t>(deviceSize), "%s", pressed.device.c_str());
    std::snprintf(name, static_cast<size_t>(nameSize), "%s", pressed.name.c_str());
    *button = pressed.button;
    return 1;
}
__declspec(dllexport) void hourvr_pads_stop() { padsStop(); }

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
    // Nothing is created or destroyed here: the overlay object lives on the heap for the whole
    // process, and its worker thread is stopped in xrDestroySession / xrDestroyInstance.
    if (reason == DLL_PROCESS_ATTACH) setModuleHandle(module);
    return TRUE;
}

} // extern "C"
