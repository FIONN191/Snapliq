#include "prompt-vault.h"
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <optional>
#include <vector>

namespace prompt_vault {
namespace {
namespace fs = std::filesystem;
struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {}
    ~Handle() { if (valid()) CloseHandle(value); }
    bool valid() const { return value && value != INVALID_HANDLE_VALUE; }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

fs::path known(REFKNOWNFOLDERID folder) {
    PWSTR raw = nullptr;
    if (FAILED(SHGetKnownFolderPath(folder, 0, nullptr, &raw))) return {};
    fs::path path(raw);
    CoTaskMemFree(raw);
    return path;
}

fs::path installation() {
    // NSIS InstallLocation (electron-builder appId com.fionn.promptvaultpro)
    // preserves a custom install directory. Do not search PATH or execute a URL.
    std::vector<fs::path> folders;
    for (auto hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        for (auto view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
            std::array<wchar_t, 32768> value{};
            DWORD bytes = sizeof(value);
            if (RegGetValueW(hive, L"Software\\66ae4c02-8bcf-5789-af21-055d9fd50e79", L"InstallLocation",
                             RRF_RT_REG_SZ | view, nullptr, value.data(), &bytes) == ERROR_SUCCESS)
                folders.emplace_back(value.data());
        }
    }
    folders.push_back(known(FOLDERID_LocalAppData) / L"Programs" / L"PromptVaultPro");
    folders.push_back(known(FOLDERID_ProgramFiles) / L"PromptVaultPro");
    for (auto& folder : folders) {
        if (!folder.is_absolute() || folder.native().starts_with(L"\\\\")) continue;
        std::error_code ec;
        auto exe = folder / L"PromptVaultPro.exe";
        if (fs::is_regular_file(exe, ec) && fs::is_regular_file(folder / L"resources" / L"app.asar", ec)) return exe;
    }
    return {};
}

bool startHidden(const fs::path& exe) {
    auto args = L"\"" + exe.wstring() + L"\" --startup";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION info{};
    if (!CreateProcessW(exe.c_str(), args.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        exe.parent_path().c_str(), &startup, &info)) return false;
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return true;
}

bool isVaultProcess(DWORD pid, const fs::path& exe) {
    Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    DWORD session = 0, ownSession = 0;
    if (!process.valid() || !ProcessIdToSessionId(pid, &session) ||
        !ProcessIdToSessionId(GetCurrentProcessId(), &ownSession) || session != ownSession) return false;
    std::array<wchar_t, 32768> image{};
    DWORD length = static_cast<DWORD>(image.size());
    if (!QueryFullProcessImageNameW(process.value, 0, image.data(), &length)) return false;
    auto path = fs::path(image.data());
    if (_wcsicmp(path.filename().c_str(), L"PromptVaultPro.exe") != 0 || path.native().starts_with(L"\\\\")) return false;
    std::error_code ec;
    return !exe.empty() && fs::equivalent(path, exe, ec);
}

bool transfer(HANDLE pipe, char* bytes, DWORD count, bool writing, ULONGLONG deadline) {
    Handle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.valid()) return false;
    while (count) {
        const auto now = GetTickCount64();
        if (now >= deadline) return false;
        OVERLAPPED io{};
        io.hEvent = event.value;
        ResetEvent(event.value);
        DWORD n = 0;
        BOOL ok = writing ? WriteFile(pipe, bytes, count, &n, &io) : ReadFile(pipe, bytes, count, &n, &io);
        if (!ok) {
            if (GetLastError() != ERROR_IO_PENDING) return false;
            if (WaitForSingleObject(event.value, static_cast<DWORD>(deadline - now)) != WAIT_OBJECT_0) {
                CancelIoEx(pipe, &io);
                GetOverlappedResult(pipe, &io, &n, TRUE);
                return false;
            }
            if (!GetOverlappedResult(pipe, &io, &n, FALSE)) return false;
        }
        if (!n) return false;
        count -= n;
        bytes += n;
    }
    return true;
}

std::optional<Result> attempt(const fs::path& marker, const fs::path& exe, std::string_view body, bool& running) {
    // One short, per-user discovery file, refreshed each time the vault starts.
    std::array<char, 81> line{};
    std::ifstream input(marker, std::ios::binary);
    if (!input) return {};
    input.read(line.data(), static_cast<std::streamsize>(line.size()));
    const std::string_view value(line.data(), static_cast<size_t>(input.gcount()));
    const auto colon = value.find(':');
    if (colon == value.npos || colon == 0 || colon > 10 || value.size() != colon + 65) return {};
    DWORD pid = 0;
    const auto parsed = std::from_chars(line.data(), line.data() + colon, pid);
    const auto key = value.substr(colon + 1);
    if (parsed.ec != std::errc() || parsed.ptr != line.data() + colon ||
        key.find_first_not_of("0123456789abcdef") != key.npos || !isVaultProcess(pid, exe)) return {};
    running = true;
    const std::wstring name = L"\\\\.\\pipe\\pvp-sl-" + std::wstring(key.begin(), key.begin()+32);
    Handle pipe(CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
    if (!pipe.valid()) return {};
    ULONG peer = 0;
    if (!GetNamedPipeServerProcessId(pipe.value, &peer) || peer != pid) return Result::unavailable;
    return exchange(pipe.value, key.substr(32), body);
}
}

Result exchange(HANDLE pipe, std::string_view secret, std::string_view utf8) {
    if (utf8.size() > maxBytes) return Result::tooLong;
    if (secret.size() != 32 || utf8.empty()) return Result::failed;
    std::string frame(secret);
    const auto len = static_cast<unsigned>(utf8.size());
    for (unsigned i=0; i<32; i+=8) frame.push_back(static_cast<char>((len >> i) & 255));
    frame.append(utf8);
    const auto deadline = GetTickCount64() + 9000;
    char reply = 0;
    if (!transfer(pipe, frame.data(), static_cast<DWORD>(frame.size()), true, deadline) ||
        !transfer(pipe, &reply, 1, false, deadline)) return Result::unconfirmed;
    switch (reply) {
        case 'S': return Result::saved;
        case 'D': return Result::duplicate;
        case 'E': return Result::failed;
        default: return Result::unconfirmed;
    }
}

Result save(std::wstring_view text) noexcept {
    try {
        if (text.empty() || text.find_first_not_of(L" \r\n\t\u3000") == text.npos) return Result::failed;
        if (text.size() > maxBytes) return Result::tooLong;
        int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        if (count <= 0) return Result::failed;
        if (static_cast<size_t>(count) > maxBytes) return Result::tooLong;
        std::string body(static_cast<size_t>(count), '\0');
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), body.data(), count, nullptr, nullptr) != count) return Result::failed;
        auto exe = installation();
        if (exe.empty()) return Result::missing;
        auto profile = known(FOLDERID_RoamingAppData);
        if (profile.empty()) return Result::unavailable;
        const auto marker = profile / L"prompt-vault-pro" / L"snapliq-quick-v1";
        bool running = false;
        for (int i=0; i<80; ++i) {
            // Once a byte of text is transmitted, only an explicit retry from
            // the user may send it again. The receiver deduplicates retries.
            if (auto result = attempt(marker, exe, body, running)) return *result;
            if (!i && !running && !startHidden(exe)) return Result::unavailable;
            Sleep(100);
        }
        return Result::unavailable;
    } catch (...) { return Result::failed; }
}
}
