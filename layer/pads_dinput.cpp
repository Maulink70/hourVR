// hourVR - buttons of game controllers (steering wheel, button box, throttle...), read with
// DirectInput. Everything here is called from the overlay's worker thread only, never from the
// game's frame thread. The devices are opened in the background, shared mode: the game keeps
// reading them as before.
#define DIRECTINPUT_VERSION 0x0800

#include "platform.h"

#include <windows.h>

#include <dinput.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace hourvr {

namespace {

const int kButtons = 128;

struct Device {
    GUID guid{};
    std::string id;   // the instance GUID as text: the same device keeps it on this PC
    std::string name; // product name, for display
    IDirectInputDevice8W* dev = nullptr;
    bool failed = false; // could not be opened: not tried again until the next listing
    bool seen[kButtons] = {};
    bool hasSeen = false;
};

IDirectInput8W* g_di = nullptr;
bool g_diTried = false;
std::vector<Device> g_devices;
std::chrono::steady_clock::time_point g_lastListing{};
bool g_listed = false;
std::chrono::steady_clock::time_point g_learnStart{};

// Test hook: one pretend controller.
std::mutex g_testMutex;
bool g_testActive = false;
std::string g_testDevice, g_testName;
int g_testButton = -1;
int g_testSeen = -1;

std::string guidText(const GUID& g) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", static_cast<unsigned long>(g.Data1), g.Data2,
                  g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

BOOL CALLBACK onWindow(HWND hwnd, LPARAM param) {
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr) {
        *reinterpret_cast<HWND*>(param) = hwnd;
        return FALSE;
    }
    return TRUE;
}

BOOL CALLBACK onDevice(const DIDEVICEINSTANCEW* instance, void*) {
    for (const Device& known : g_devices)
        if (IsEqualGUID(known.guid, instance->guidInstance)) return DIENUM_CONTINUE;
    Device device;
    device.guid = instance->guidInstance;
    device.id = guidText(instance->guidInstance);
    device.name = narrow(instance->tszProductName);
    g_devices.push_back(device);
    return DIENUM_CONTINUE;
}

bool ensureDirectInput() {
    if (g_di) return true;
    if (g_diTried) return false;
    g_diTried = true;
    const HRESULT hr = DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void**>(&g_di), nullptr);
    if (FAILED(hr) || !g_di) {
        g_di = nullptr;
        logf("controllers: DirectInput is not available (0x%08lX)", static_cast<unsigned long>(hr));
        return false;
    }
    return true;
}

// Lists the controllers plugged in now; new ones are added, known ones are tried again.
void listDevices() {
    g_lastListing = std::chrono::steady_clock::now();
    if (!ensureDirectInput()) return;
    const size_t before = g_devices.size();
    g_di->EnumDevices(DI8DEVCLASS_GAMECTRL, onDevice, nullptr, DIEDFL_ATTACHEDONLY);
    for (Device& device : g_devices) device.failed = false;
    if (!g_listed || g_devices.size() != before) {
        logf("controllers: %d found", static_cast<int>(g_devices.size()));
        for (size_t i = before; i < g_devices.size(); i++) logf("controllers:   %s %s", g_devices[i].id.c_str(), g_devices[i].name.c_str());
    }
    g_listed = true;
}

bool openDevice(Device& device) {
    if (device.dev) return true;
    if (device.failed || !g_di) return false;
    IDirectInputDevice8W* dev = nullptr;
    HRESULT hr = g_di->CreateDevice(device.guid, &dev, nullptr);
    if (SUCCEEDED(hr) && dev) hr = dev->SetDataFormat(&c_dfDIJoystick2);
    if (SUCCEEDED(hr) && dev) {
        // In the background and shared: nothing is taken away from the game.
        hr = dev->SetCooperativeLevel(nullptr, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
        if (FAILED(hr)) {
            HWND window = nullptr;
            EnumWindows(onWindow, reinterpret_cast<LPARAM>(&window));
            if (window) hr = dev->SetCooperativeLevel(window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
        }
    }
    if (FAILED(hr) || !dev) {
        if (dev) dev->Release();
        device.failed = true;
        logf("controllers: could not open %s (0x%08lX)", device.name.c_str(), static_cast<unsigned long>(hr));
        return false;
    }
    dev->Acquire(); // may fail for now; reading tries again
    device.dev = dev;
    return true;
}

bool readButtons(Device& device, bool down[kButtons]) {
    if (!openDevice(device)) return false;
    DIJOYSTATE2 state;
    for (int attempt = 0; attempt < 2; attempt++) {
        device.dev->Poll(); // devices that need no polling answer "nothing to do"
        std::memset(&state, 0, sizeof(state));
        if (SUCCEEDED(device.dev->GetDeviceState(sizeof(state), &state))) {
            for (int i = 0; i < kButtons; i++) down[i] = (state.rgbButtons[i] & 0x80) != 0;
            return true;
        }
        if (FAILED(device.dev->Acquire())) break; // unplugged, or not ready
    }
    return false;
}

} // namespace

bool padButtonDown(const PadButton& button) {
    if (!button.valid() || button.button >= kButtons) return false;
    {
        std::lock_guard<std::mutex> lock(g_testMutex);
        if (g_testActive) return button.device == g_testDevice && button.button == g_testButton;
    }
    Device* found = nullptr;
    for (Device& device : g_devices)
        if (device.id == button.device) found = &device;
    bool down[kButtons];
    if (found && readButtons(*found, down)) return down[button.button];
    // Not there (yet), or unplugged: look again now and then.
    if (!g_listed || std::chrono::steady_clock::now() - g_lastListing > std::chrono::seconds(10)) {
        if (found && found->dev) {
            found->dev->Unacquire();
            found->dev->Release();
            found->dev = nullptr;
        }
        listDevices();
    }
    return false;
}

void padsLearnBegin() {
    {
        std::lock_guard<std::mutex> lock(g_testMutex);
        if (g_testActive) {
            g_testSeen = g_testButton;
            return;
        }
    }
    listDevices();
    // Buttons held now (a switch left on, for instance) do not count: only a new press does. A device
    // just opened may answer "nothing pressed" for a moment, so what is held is watched for a short
    // while (see padsLearnPoll) before any press is taken.
    g_learnStart = std::chrono::steady_clock::now();
    for (Device& device : g_devices) {
        std::memset(device.seen, 0, sizeof(device.seen));
        device.hasSeen = readButtons(device, device.seen);
    }
}

bool padsLearnPoll(PadButton& pressed) {
    {
        std::lock_guard<std::mutex> lock(g_testMutex);
        if (g_testActive) {
            const bool fresh = g_testButton >= 0 && g_testButton != g_testSeen;
            g_testSeen = g_testButton;
            if (fresh) {
                pressed.device = g_testDevice;
                pressed.name = g_testName;
                pressed.button = g_testButton;
            }
            return fresh;
        }
    }
    bool found = false;
    const bool settling = std::chrono::steady_clock::now() - g_learnStart < std::chrono::milliseconds(400);
    for (Device& device : g_devices) {
        bool down[kButtons];
        if (!readButtons(device, down)) continue;
        if (settling) { // everything down during this time counts as held: it must be released, then pressed
            for (int i = 0; i < kButtons; i++) device.seen[i] = (device.hasSeen && device.seen[i]) || down[i];
            device.hasSeen = true;
            continue;
        }
        for (int i = 0; i < kButtons; i++) {
            if (!found && device.hasSeen && down[i] && !device.seen[i]) {
                pressed.device = device.id;
                pressed.name = device.name;
                pressed.button = i;
                found = true;
            }
            device.seen[i] = down[i];
        }
        device.hasSeen = true;
    }
    return found;
}

int padsCount() {
    return static_cast<int>(g_devices.size());
}

void padsStop() {
    for (Device& device : g_devices) {
        if (device.dev) {
            device.dev->Unacquire();
            device.dev->Release();
        }
    }
    g_devices.clear();
    if (g_di) g_di->Release();
    g_di = nullptr;
    g_diTried = false;
    g_listed = false;
}

void setTestPad(const char* device, const char* name, int button) {
    std::lock_guard<std::mutex> lock(g_testMutex);
    g_testActive = device != nullptr;
    g_testDevice = device ? device : "";
    g_testName = name ? name : "";
    g_testButton = device ? button : -1;
}

} // namespace hourvr
