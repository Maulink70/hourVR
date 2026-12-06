#include "platform.h"

#include <windows.h>

#include <mmsystem.h>

#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <vector>

namespace hourvr {

namespace {

HMODULE g_module = nullptr;
std::mutex g_logMutex;
std::mutex g_testMutex;
bool g_testTimeSet = false;
WallTime g_testTime;
int g_testUtcOffset = 60;
bool g_testKeysSet = false;
std::vector<int> g_testKeys;

std::wstring modulePath(HMODULE module) {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(module, &buf[0], static_cast<DWORD>(buf.size()));
        if (n == 0) return L"";
        if (n < buf.size() - 1) {
            buf.resize(n);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

} // namespace

void setModuleHandle(void* hModule) { g_module = static_cast<HMODULE>(hModule); }

std::wstring dataDir() {
    std::wstring path = modulePath(g_module);
    const size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"" : path.substr(0, slash + 1);
}

std::wstring configPath() { return dataDir() + L"hourVR.ini"; }

std::string gameName() {
    std::wstring path = modulePath(nullptr);
    const size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) path = path.substr(slash + 1);
    return toLower(narrow(path));
}

std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &out[0], n);
    return out;
}

std::string narrow(const std::wstring& wide) {
    if (wide.empty()) return "";
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &out[0], n, nullptr, nullptr);
    return out;
}

void logf(const char* fmt, ...) {
    char msg[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    std::lock_guard<std::mutex> lock(g_logMutex);
    const std::wstring path = dataDir() + L"hourVR.log";
    WIN32_FILE_ATTRIBUTE_DATA info{};
    const bool tooBig = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info) && info.nFileSizeLow > 512 * 1024;
    FILE* f = _wfopen(path.c_str(), tooBig ? L"wb" : L"ab");
    if (!f) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    std::fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d [%s] %s\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                 st.wSecond, gameName().c_str(), msg);
    std::fclose(f);
}

uint64_t fileStamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) return 0;
    const uint64_t t = (static_cast<uint64_t>(info.ftLastWriteTime.dwHighDateTime) << 32) | info.ftLastWriteTime.dwLowDateTime;
    return (t ^ (static_cast<uint64_t>(info.nFileSizeLow) << 40)) | 1;
}

bool readFile(const std::wstring& path, std::string& out) {
    // Shared access: the settings program may be writing at the same moment.
    const HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart < 4 * 1024 * 1024;
    if (ok) {
        out.resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = out.empty() || (ReadFile(h, &out[0], static_cast<DWORD>(out.size()), &read, nullptr) && read == out.size());
    }
    CloseHandle(h);
    return ok;
}

bool writeFileAtomic(const std::wstring& path, const std::string& data) {
    const std::wstring tmp = path + L".tmp" + std::to_wstring(GetCurrentProcessId());
    const HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size();
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    // The file may be open elsewhere for an instant (the settings program reading it, an antivirus):
    // try again for about half a second rather than lose what was to be saved.
    for (int attempt = 0; attempt < 20; attempt++) {
        if (MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
        Sleep(25);
    }
    DeleteFileW(tmp.c_str());
    return false;
}

WallTime nowWall() {
    {
        std::lock_guard<std::mutex> lock(g_testMutex);
        if (g_testTimeSet) return g_testTime;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    return WallTime{st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond};
}

void setTestTime(const char* text) {
    std::lock_guard<std::mutex> lock(g_testMutex);
    g_testTimeSet = text && *text && parseWallTime(text, g_testTime);
}

int utcOffsetMinutes() {
    {
        std::lock_guard<std::mutex> lock(g_testMutex);
        if (g_testTimeSet) return g_testUtcOffset;
    }
    SYSTEMTIME utc, local;
    GetSystemTime(&utc);
    FILETIME utcFile, localFile;
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &utc, &local) || !SystemTimeToFileTime(&utc, &utcFile) ||
        !SystemTimeToFileTime(&local, &localFile))
        return 0;
    const int64_t a = (static_cast<int64_t>(utcFile.dwHighDateTime) << 32) | utcFile.dwLowDateTime;
    const int64_t b = (static_cast<int64_t>(localFile.dwHighDateTime) << 32) | localFile.dwLowDateTime;
    const int64_t seconds = (b - a) / 10000000; // 100-nanosecond units
    return static_cast<int>((seconds + (seconds >= 0 ? 30 : -30)) / 60);
}

void setTestUtcOffset(int minutes) {
    std::lock_guard<std::mutex> lock(g_testMutex);
    g_testUtcOffset = minutes;
}

std::string systemLocale() {
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = L"";
    GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH);
    return narrow(name);
}

std::wstring formatDate(const WallTime& t, const std::string& lang) {
    // The Windows regional settings decide, unless a language is forced in the settings.
    const wchar_t* locale = LOCALE_NAME_USER_DEFAULT;
    if (lang == "fr") locale = L"fr-FR";
    if (lang == "it") locale = L"it-IT";
    if (lang == "en") locale = L"en-GB";
    SYSTEMTIME st{};
    st.wYear = static_cast<WORD>(t.year);
    st.wMonth = static_cast<WORD>(t.month);
    st.wDay = static_cast<WORD>(t.day);
    wchar_t buf[128] = L"";
    if (GetDateFormatEx(locale, 0, &st, L"dddd d MMMM", buf, 128, nullptr) == 0) {
        swprintf(buf, 128, L"%02d.%02d.%04d", t.day, t.month, t.year);
    }
    return buf;
}

bool isKeyDown(int vk) {
    {
        std::lock_guard<std::mutex> lock(g_testMutex);
        if (g_testKeysSet) {
            for (int k : g_testKeys)
                if (k == vk) return true;
            return false;
        }
    }
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

void setTestKeys(const int* vks, int count) {
    std::lock_guard<std::mutex> lock(g_testMutex);
    g_testKeysSet = count >= 0;
    g_testKeys.assign(vks, vks + (count > 0 ? count : 0));
}

void playAlarmSound() {
    PlaySoundW(reinterpret_cast<LPCWSTR>(SND_ALIAS_SYSTEMEXCLAMATION), nullptr, SND_ALIAS_ID | SND_ASYNC | SND_NODEFAULT);
}

} // namespace hourvr
