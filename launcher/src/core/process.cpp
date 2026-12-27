#include "process.hpp"

#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>
#include <sstream>
#include <unordered_set>

namespace kvas {

namespace {

const char* const kManagedLarpKeys[] = {
    "LARP_LOG", "LARP_GAME_DIR", "LARP_CACHE_DIR", "LARP_SHADER_REPLACE", "LARP_DATA_DIR",
    "LARP_DLSS_PATH", "LARP_FSR_PATH", "LARP_XESS_PATH", "LARP_STREAMLINE_DIR",
    "LARP_MNK_BINDINGS", "LARP_OVERLAY_THEME", "LARP_XESS_FG", "LARP_MFG_UNLOCKER",
    "LARP_DLSS_PRESET", "LARP_RR_PRESET", "LARP_DLSS_INT8", "LARP_DLSS_INT8_DIR",
    "LARP_DLSS_INT8_FG", "LARP_OWNED", "LARP_RT", "LARP_SUBRENDER_WORKERS",
    "LARP_LAZY_PIPELINES", "LARP_HIDE_PIPELINE_BANNER", "LARP_GAME_LANGUAGE",
    "LARP_ULTRAWIDE", "LARP_MODS_DIR", "LARP_NO_LETTERBOX", "LARP_NO_TEARING",
    "LARP_VSYNC", "LARP_ASYNC_COMPUTE", "LARP_RESIZABLE_BAR", "LARP_WEATHER_FIX",
    "LARP_RAIN_FIX", "LARP_DS_TRIGGERS", "LARP_DS_HAPTICS", "LARP_DS_TRIGGER_STRENGTH",
    "LARP_DS_LIGHTBAR", "LARP_MIP_BIAS", "LARP_KEPT_MIPS_MB", "LARP_DSTORAGE_CACHE_GB",
    "LARP_DISPLAY", "LARP_RESOLUTION", "LARP_HOST_RAM_FLOOR_MB",
    "LARP_OPT_RELEASE_HELD", "LARP_OPT_VIEW_MIRROR", "LARP_DISABLE_ECOQOS",
    "LARP_CONSOLE", "LARP_STREAM_BUDGET_MB", "VODKA_NATIVE_ROOT",
};

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::string ToUpperAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return s;
}

bool FileExistsUtf8(const std::string& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(Utf8ToWide(path).c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirExistsUtf8(const std::string& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(Utf8ToWide(path).c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

std::string ParentDir(const std::string& path) {
    size_t pos = path.find_last_of("\\/");
    if (pos == std::string::npos) return {};
    return path.substr(0, pos);
}

std::string JoinPath(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (a.back() == '\\' || a.back() == '/') return a + b;
    return a + "\\" + b;
}

std::string QuoteArg(const std::string& arg) {
    if (arg.find_first_of(" \t\"") == std::string::npos) return arg;
    std::string out = "\"";
    for (char c : arg) {
        if (c == '"') out += "\\\"";
        else out += c;
    }
    out += "\"";
    return out;
}

std::string NowTimestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
    return buf;
}

bool ContainsAsciiCaseInsensitive(const std::string& haystack, const char* needle_upper, size_t needle_len) {
    if (needle_len == 0 || haystack.size() < needle_len) return false;
    const size_t limit = haystack.size() - needle_len;
    for (size_t i = 0; i <= limit; ++i) {
        size_t j = 0;
        for (; j < needle_len; ++j) {
            unsigned char c = static_cast<unsigned char>(haystack[i + j]);
            if (c >= 'a' && c <= 'z') c = static_cast<unsigned char>(c - ('a' - 'A'));
            if (static_cast<char>(c) != needle_upper[j]) break;
        }
        if (j == needle_len) return true;
    }
    return false;
}

std::string DetectLevel(const std::string& line) {
    if (ContainsAsciiCaseInsensitive(line, "ERROR", 5) ||
        ContainsAsciiCaseInsensitive(line, "[ERR]", 5) ||
        ContainsAsciiCaseInsensitive(line, "PANIC", 5) ||
        ContainsAsciiCaseInsensitive(line, "FATAL", 5)) {
        return "ERR";
    }
    if (ContainsAsciiCaseInsensitive(line, "WARN", 4) ||
        ContainsAsciiCaseInsensitive(line, "[WRN]", 5)) {
        return "WRN";
    }
    return "INF";
}

struct CaseInsensitiveLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    }
};

std::vector<wchar_t> BuildCleanEnvironmentBlock(const KvasConfig& cfg, const std::string& root_dir, bool native_mode) {
    std::unordered_set<std::string> managed;
    for (const char* k : kManagedLarpKeys) {
        managed.insert(ToUpperAscii(k));
    }

    std::map<std::wstring, std::wstring, CaseInsensitiveLess> env_map;
    LPWCH raw_env = GetEnvironmentStringsW();
    if (raw_env) {
        for (const wchar_t* p = raw_env; *p != L'\0'; ) {
            std::wstring entry(p);
            p += entry.size() + 1;
            size_t eq = entry.find(L'=');
            if (eq == std::wstring::npos || eq == 0) continue;
            std::wstring key = entry.substr(0, eq);
            std::wstring val = entry.substr(eq + 1);
            if (managed.count(ToUpperAscii(WideToUtf8(key))) == 0) {
                env_map[key] = val;
            }
        }
        FreeEnvironmentStringsW(raw_env);
    }

    auto set_env = [&](const std::string& k, const std::string& v) {
        if (!v.empty()) {
            env_map[Utf8ToWide(k)] = Utf8ToWide(v);
        }
    };

    const std::string cache_dir = cfg.cache_dir.empty() ? JoinPath(root_dir, "cache") : cfg.cache_dir;
    const std::string data_dir = cfg.data_dir.empty() ? JoinPath(root_dir, "data") : cfg.data_dir;
    const std::string shader_replace = cfg.shader_replace_dir.empty() ? JoinPath(root_dir, "shader-replace") : cfg.shader_replace_dir;

    CreateDirectoryW(Utf8ToWide(cache_dir).c_str(), nullptr);
    CreateDirectoryW(Utf8ToWide(JoinPath(cache_dir, "shaders")).c_str(), nullptr);
    CreateDirectoryW(Utf8ToWide(data_dir).c_str(), nullptr);

    set_env("NO_COLOR", "1");
    set_env("LARP_LOG", "info");
    set_env("LARP_RT", "hardware");
    set_env("LARP_GAME_DIR", cfg.game_dir);
    set_env("LARP_CACHE_DIR", cache_dir);
    set_env("LARP_DATA_DIR", data_dir);
    if (DirExistsUtf8(shader_replace)) set_env("LARP_SHADER_REPLACE", shader_replace);

    auto set_if_dir = [&](const char* key, const char* subdir) {
        std::string p = JoinPath(root_dir, subdir);
        if (DirExistsUtf8(p)) set_env(key, p);
    };
    set_if_dir("LARP_DLSS_PATH", "dlss");
    set_if_dir("LARP_FSR_PATH", "fsr");
    set_if_dir("LARP_XESS_PATH", "xess");
    set_if_dir("LARP_STREAMLINE_DIR", "streamline");

    std::string bindings = JoinPath(cfg.game_dir, "bindings.ini");
    if (FileExistsUtf8(bindings)) set_env("LARP_MNK_BINDINGS", bindings);

    if (!cfg.resolution.empty()) set_env("LARP_RESOLUTION", cfg.resolution);
    if (!cfg.dlss_preset.empty() && cfg.dlss_preset != "default") set_env("LARP_DLSS_PRESET", cfg.dlss_preset);
    if (!cfg.rr_preset.empty()) set_env("LARP_RR_PRESET", cfg.rr_preset);
    if (!cfg.game_language.empty() && cfg.game_language != "auto") set_env("LARP_GAME_LANGUAGE", cfg.game_language);

    if (cfg.host_ram_floor_mb > 0) set_env("LARP_HOST_RAM_FLOOR_MB", std::to_string(cfg.host_ram_floor_mb));
    if (cfg.kept_mips_mb > 0) set_env("LARP_KEPT_MIPS_MB", std::to_string(cfg.kept_mips_mb));
    if (cfg.subrender_workers >= 5 && cfg.subrender_workers <= 8) {
        set_env("LARP_SUBRENDER_WORKERS", std::to_string(cfg.subrender_workers));
    }

    set_env("LARP_LAZY_PIPELINES", cfg.lazy_pipelines ? "1" : "0");
    set_env("LARP_RAIN_FIX", cfg.rain_fix ? "1" : "0");
    if (!cfg.resizable_bar) set_env("LARP_RESIZABLE_BAR", "off");
    if (!cfg.async_compute) set_env("LARP_ASYNC_COMPUTE", "0");
    if (!cfg.allow_tearing) set_env("LARP_NO_TEARING", "1");
    if (cfg.vsync) set_env("LARP_VSYNC", "1");
    if (cfg.opt_release_held) set_env("LARP_OPT_RELEASE_HELD", "1");
    if (cfg.opt_view_mirror) set_env("LARP_OPT_VIEW_MIRROR", "1");
    if (cfg.disable_ecoqos) set_env("LARP_DISABLE_ECOQOS", "1");

    if (native_mode) {
        set_env("LARP_CONSOLE", cfg.console_mode.empty() ? "series-s" : cfg.console_mode);
        if (cfg.stream_budget_mb > 0) {
            set_env("LARP_STREAM_BUDGET_MB", std::to_string(cfg.stream_budget_mb));
        }
        std::string native_root = JoinPath(cache_dir, "native");
        CreateDirectoryW(Utf8ToWide(native_root).c_str(), nullptr);
        set_env("VODKA_NATIVE_ROOT", native_root);
    }

    std::istringstream iss(cfg.custom_env);
    std::string line;
    while (std::getline(iss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos || line[start] == '#') continue;
        line = line.substr(start);
        size_t eq = line.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string k = line.substr(0, eq);
        std::string v = line.substr(eq + 1);
        set_env(k, v);
    }

    std::vector<wchar_t> block;
    for (const auto& kv : env_map) {
        block.insert(block.end(), kv.first.begin(), kv.first.end());
        block.push_back(L'=');
        block.insert(block.end(), kv.second.begin(), kv.second.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

std::vector<DWORD> CollectDescendantPids(DWORD root_pid) {
    std::vector<DWORD> pids = {root_pid};
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;

    std::vector<std::pair<DWORD, DWORD>> edges;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            edges.emplace_back(pe.th32ParentProcessID, pe.th32ProcessID);
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    bool added = true;
    while (added) {
        added = false;
        for (const auto& [ppid, pid] : edges) {
            if (std::find(pids.begin(), pids.end(), ppid) != pids.end() &&
                std::find(pids.begin(), pids.end(), pid) == pids.end()) {
                pids.push_back(pid);
                added = true;
            }
        }
    }
    return pids;
}

struct CloseEnumCtx {
    const std::vector<DWORD>* pids;
    bool native_mode;
};

BOOL CALLBACK EnumCloseWindowsProc(HWND hwnd, LPARAM lparam) {
    auto* ctx = reinterpret_cast<CloseEnumCtx*>(lparam);
    if (!IsWindowVisible(hwnd)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (std::find(ctx->pids->begin(), ctx->pids->end(), pid) == ctx->pids->end()) return TRUE;

    if (!ctx->native_mode) {
        wchar_t cls[64]{};
        GetClassNameW(hwnd, cls, 64);
        bool is_larp = (_wcsicmp(cls, L"larp") == 0) || (GetPropW(hwnd, L"larp.wndproc") != nullptr);
        if (!is_larp) return TRUE;
    }
    PostMessageW(hwnd, WM_CLOSE, 0, 0);
    return TRUE;
}

} // namespace

ProcessRunner::ProcessRunner() = default;

ProcessRunner::~ProcessRunner() {
    StopGraceful();
}

std::string ProcessRunner::DiscoverCoreExe(const std::string& launcher_dir, const std::string& game_dir) {
    const char* candidates[] = {
        "kvas-core.exe",
        "bin\\kvas-core.exe",
        "vodka-continued.exe",
        "bin\\vodka-continued.exe",
        "vodka.exe",
        "larp.exe",
        "bin\\larp.exe",
    };
    const std::string roots[] = { launcher_dir, game_dir };
    for (const auto& r : roots) {
        if (r.empty()) continue;
        for (const char* rel : candidates) {
            std::string full = JoinPath(r, rel);
            if (FileExistsUtf8(full)) return full;
        }
    }
    return {};
}

bool ProcessRunner::Start(const KvasConfig& cfg, const std::string& launcher_dir, LaunchAction action, std::string& out_error) {
    if (IsRunning()) {
        out_error = "Process is already running";
        return false;
    }

    std::string core_exe = cfg.core_exe.empty() ? DiscoverCoreExe(launcher_dir, cfg.game_dir) : cfg.core_exe;
    if (core_exe.empty() || !FileExistsUtf8(core_exe)) {
        out_error = "Core executable (kvas-core.exe / vodka-continued.exe) not found";
        PushLocalLog("ERR", out_error);
        return false;
    }

    std::string root_dir = ParentDir(core_exe);
    bool native_mode = (cfg.renderer == "native" && action != LaunchAction::NvProfile);
    is_native_mode_ = native_mode;

    std::string cmdline;
    if (action == LaunchAction::NvProfile) {
        cmdline = QuoteArg(core_exe) + " nvprofile";
    } else if (native_mode) {
        std::string native_exe = JoinPath(root_dir, "native\\kvas-native.exe");
        if (!FileExistsUtf8(native_exe)) {
            native_exe = JoinPath(root_dir, "native\\vodka-native.exe");
        }
        if (!FileExistsUtf8(native_exe)) {
            out_error = "native\\kvas-native.exe (or vodka-native.exe) not found next to core executable";
            PushLocalLog("ERR", out_error);
            return false;
        }
        if (cfg.game_dir.empty()) {
            out_error = "Game directory is not set";
            PushLocalLog("ERR", out_error);
            return false;
        }
        const char* verb = (action == LaunchAction::PrepareShaders) ? "prepare" : "play";
        cmdline = QuoteArg(native_exe) + " " + verb + " " + QuoteArg(cfg.game_dir) + " --hosted --nvidia";
    } else {
        if (cfg.game_dir.empty()) {
            out_error = "Game directory is not set";
            PushLocalLog("ERR", out_error);
            return false;
        }
        std::string console_arg = cfg.console_mode.empty() ? "series-s" : cfg.console_mode;
        if (action == LaunchAction::PrepareShaders) {
            cmdline = QuoteArg(core_exe) + " prepare-shaders " + QuoteArg(cfg.game_dir) + " --console " + console_arg;
            if (cfg.prepare_mode == "balanced") {
                cmdline += " --prepare-mode balanced";
            } else if (cfg.prepare_mode != "fast") {
                cmdline += " --pipelines";
            }
        } else {
            std::string game_exe = JoinPath(cfg.game_dir, "game_scarlett_master.exe");
            cmdline = QuoteArg(core_exe) + " run " + QuoteArg(game_exe) + " --execute --console " + console_arg;
            if (cfg.stream_budget_mb > 0) {
                cmdline += " --stream-budget " + std::to_string(cfg.stream_budget_mb);
            }
            if (cfg.card_budget_mb > 0) {
                cmdline += " --card-budget " + std::to_string(cfg.card_budget_mb);
            }
            if (cfg.skip_intro) {
                cmdline += " -- -skipToIIS";
            }
        }
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE h_read = nullptr;
    HANDLE h_write = nullptr;
    if (!CreatePipe(&h_read, &h_write, &sa, 0)) {
        out_error = "CreatePipe failed";
        PushLocalLog("ERR", out_error);
        return false;
    }
    SetHandleInformation(h_read, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = h_write;
    si.hStdError = h_write;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    std::wstring wcmd = Utf8ToWide(cmdline);
    std::wstring wcwd = Utf8ToWide(root_dir);
    std::vector<wchar_t> env_block = BuildCleanEnvironmentBlock(cfg, root_dir, native_mode);

    PushLocalLog("INF", "Launch: " + cmdline);

    BOOL ok = CreateProcessW(
        nullptr,
        wcmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
        env_block.data(),
        wcwd.empty() ? nullptr : wcwd.c_str(),
        &si,
        &pi
    );

    CloseHandle(h_write);

    if (!ok) {
        DWORD err = GetLastError();
        CloseHandle(h_read);
        out_error = "CreateProcessW failed (Win32 error " + std::to_string(err) + ")";
        PushLocalLog("ERR", out_error);
        return false;
    }

    CloseHandle(pi.hThread);
    process_handle_ = pi.hProcess;
    process_id_ = pi.dwProcessId;
    pipe_read_ = h_read;
    running_.store(true, std::memory_order_release);

    reader_thread_ = CreateThread(nullptr, 0, &ProcessRunner::PipeReaderThread, this, 0, nullptr);
    return true;
}

void ProcessRunner::StopGraceful() {
    if (!process_handle_) return;

    if (IsRunning()) {
        PushLocalLog("INF", "Sending WM_CLOSE (5s grace)...");
        auto pids = CollectDescendantPids(process_id_);
        CloseEnumCtx ctx{ &pids, is_native_mode_ };
        EnumWindows(&EnumCloseWindowsProc, reinterpret_cast<LPARAM>(&ctx));

        DWORD wait_res = WaitForSingleObject(process_handle_, 5000);
        if (wait_res == WAIT_TIMEOUT) {
            PushLocalLog("WRN", "Grace timeout expired; terminating process tree");
            for (DWORD pid : pids) {
                HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
                if (h) {
                    TerminateProcess(h, 1);
                    CloseHandle(h);
                }
            }
            WaitForSingleObject(process_handle_, 1500);
        }
    }

    if (reader_thread_) {
        WaitForSingleObject(reader_thread_, 2000);
        CloseHandle(reader_thread_);
        reader_thread_ = nullptr;
    }
    if (pipe_read_) {
        CloseHandle(pipe_read_);
        pipe_read_ = nullptr;
    }
    if (process_handle_) {
        CloseHandle(process_handle_);
        process_handle_ = nullptr;
    }
    process_id_ = 0;
    running_.store(false, std::memory_order_release);
}

DWORD WINAPI ProcessRunner::PipeReaderThread(LPVOID param) {
    reinterpret_cast<ProcessRunner*>(param)->ReaderLoop();
    return 0;
}

void ProcessRunner::ReaderLoop() {
    char buf[4096];
    std::string partial;
    partial.reserve(8192);
    std::string line;
    line.reserve(512);
    DWORD bytes_read = 0;

    while (pipe_read_ && ReadFile(pipe_read_, buf, sizeof(buf), &bytes_read, nullptr) && bytes_read > 0) {
        partial.append(buf, bytes_read);
        size_t pos = 0;
        size_t nl = partial.find('\n', pos);
        if (nl != std::string::npos) {
            AcquireSRWLockExclusive(&lock_);
            while (nl != std::string::npos) {
                size_t len = nl - pos;
                if (len > 0 && partial[pos + len - 1] == '\r') --len;
                line.assign(partial, pos, len);
                PushLineLocked(line);
                pos = nl + 1;
                nl = partial.find('\n', pos);
            }
            ReleaseSRWLockExclusive(&lock_);
            partial.erase(0, pos);
        }
    }

    if (!partial.empty()) {
        if (partial.back() == '\r') partial.pop_back();
        AcquireSRWLockExclusive(&lock_);
        PushLineLocked(partial);
        ReleaseSRWLockExclusive(&lock_);
    }

    DWORD exit_code = 0;
    if (process_handle_) {
        WaitForSingleObject(process_handle_, INFINITE);
        GetExitCodeProcess(process_handle_, &exit_code);
    }

    running_.store(false, std::memory_order_release);
    PushLocalLog(exit_code == 0 ? "INF" : "WRN", "Process exited with code " + std::to_string(exit_code));
}

void ProcessRunner::PushLineLocked(const std::string& raw_line) {
    if (raw_line.empty()) return;
    pending_logs_.push_back(LogEntry{ NowTimestamp(), DetectLevel(raw_line), raw_line });
    while (pending_logs_.size() > 2000) {
        pending_logs_.pop_front();
    }
}

void ProcessRunner::PushLocalLog(const std::string& level, const std::string& msg) {
    AcquireSRWLockExclusive(&lock_);
    pending_logs_.push_back(LogEntry{ NowTimestamp(), level, msg });
    while (pending_logs_.size() > 2000) {
        pending_logs_.pop_front();
    }
    ReleaseSRWLockExclusive(&lock_);
}

bool ProcessRunner::DrainLogs(std::vector<LogEntry>& out_entries) {
    AcquireSRWLockExclusive(&lock_);
    if (pending_logs_.empty()) {
        ReleaseSRWLockExclusive(&lock_);
        return false;
    }
    out_entries.reserve(out_entries.size() + pending_logs_.size());
    for (auto& entry : pending_logs_) {
        out_entries.push_back(std::move(entry));
    }
    pending_logs_.clear();
    ReleaseSRWLockExclusive(&lock_);
    return true;
}

} // namespace kvas
