// hourVR - Windows helpers: files next to the DLL, log, clock, keyboard, sound.
#pragma once

#include "core.h"

#include <string>

namespace hourvr {

// Minimal COM smart pointer (keeps the build independent of WRL/ATL).
template <typename T> class ComPtr {
  public:
    ComPtr() = default;
    ComPtr(const ComPtr& o) : m_p(o.m_p) {
        if (m_p) m_p->AddRef();
    }
    ComPtr& operator=(const ComPtr& o) {
        if (this != &o) {
            reset();
            m_p = o.m_p;
            if (m_p) m_p->AddRef();
        }
        return *this;
    }
    ~ComPtr() { reset(); }
    void reset() {
        if (m_p) {
            m_p->Release();
            m_p = nullptr;
        }
    }
    void attachAddRef(T* p) {
        reset();
        m_p = p;
        if (m_p) m_p->AddRef();
    }
    T* get() const { return m_p; }
    T* operator->() const { return m_p; }
    T** put() {
        reset();
        return &m_p;
    }
    explicit operator bool() const { return m_p != nullptr; }

  private:
    T* m_p = nullptr;
};

void setModuleHandle(void* hModule);
std::wstring dataDir();      // directory of the DLL, with a trailing backslash
std::wstring configPath();   // <dataDir>hourVR.ini
std::string gameName();      // lower-case exe name of the current process

std::wstring widen(const std::string& utf8);
std::string narrow(const std::wstring& wide);

void logf(const char* fmt, ...);

// Config file. "stamp" identifies a version of the file (size + write time), 0 when missing.
uint64_t fileStamp(const std::wstring& path);
bool readFile(const std::wstring& path, std::string& out);
bool writeFileAtomic(const std::wstring& path, const std::string& data);

// Clock (real, or fixed by the test hook).
WallTime nowWall();
void setTestTime(const char* text); // "" or null: back to the real clock
// The local time minus UTC, in minutes, as it is now (summer time included).
int utcOffsetMinutes();
void setTestUtcOffset(int minutes); // used while the clock is fixed by the test hook
std::wstring formatDate(const WallTime& t, const std::string& lang);
std::string systemLocale();

// Keyboard (real, or simulated by the test hook).
bool isKeyDown(int vk);
void setTestKeys(const int* vks, int count); // count < 0: back to the real keyboard

// Buttons of game controllers (steering wheel, button box...). Worker thread only: listing the
// devices can take a moment. Nothing is opened until one of these is first called.
bool padButtonDown(const PadButton& button); // false when the device is not plugged in
void padsLearnBegin();                        // to choose a button: forget what is held down now...
bool padsLearnPoll(PadButton& pressed);       // ...then report the first button newly pressed, on any controller
int padsCount();                              // controllers found by the last listing
void padsStop();                              // closes the devices
void setTestPad(const char* device, const char* name, int button); // test hook; device null: the real controllers

void playAlarmSound();

} // namespace hourvr
