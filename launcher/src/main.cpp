#include "core/config.hpp"
#include "core/hwdetect.hpp"
#include "core/process.hpp"
#include "ui/win32_helpers.hpp"

#include <RmlUi/Core.h>
#include "RmlUi_Backend.h"

#include <windows.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

bool ConfigFileExists(const std::string& path) {
    int len = MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), nullptr, 0);
    if (len <= 0) return false;
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), w.data(), len);
    DWORD attr = GetFileAttributesW(w.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

struct KvasUiState {
    std::string launcher_dir;
    std::string config_path;
    kvas::HardwareInfo hw;
    kvas::KvasConfig cfg;
    kvas::ProcessRunner runner;
    Rml::DataModelHandle model_handle;
    Rml::ElementDocument* document = nullptr;

    // Reactive UI fields
    std::string fork_title = "KVAS";
    std::string hw_badge;
    std::string status_text = "READY";
    bool is_running = false;
    bool log_open = true;
    bool log_autoscroll = true;
    std::string log_filter = "all"; // "all" | "warn" | "err"
    int log_count = 0;

    std::vector<kvas::LogEntry> all_logs;
    std::vector<kvas::LogEntry> visible_logs;
    static constexpr size_t kMaxLogs = 2000;

    bool MatchesLogFilter(const kvas::LogEntry& e) const {
        return log_filter == "all" ||
               (log_filter == "warn" && (e.level == "WRN" || e.level == "ERR")) ||
               (log_filter == "err" && e.level == "ERR");
    }

    void RebuildVisibleLogs() {
        visible_logs.clear();
        for (const auto& e : all_logs) {
            if (MatchesLogFilter(e)) {
                visible_logs.push_back(e);
            }
        }
        log_count = static_cast<int>(visible_logs.size());
        if (model_handle) {
            model_handle.DirtyVariable("visible_logs");
            model_handle.DirtyVariable("log_count");
        }
    }

    void AppendLogBatch(std::vector<kvas::LogEntry>& batch) {
        bool overflow = (all_logs.size() + batch.size()) > kMaxLogs;
        for (auto& e : batch) {
            if (!overflow && MatchesLogFilter(e)) {
                visible_logs.push_back(e);
            }
            all_logs.push_back(std::move(e));
        }
        if (all_logs.size() > kMaxLogs) {
            all_logs.erase(all_logs.begin(), all_logs.begin() + static_cast<ptrdiff_t>(all_logs.size() - kMaxLogs));
            RebuildVisibleLogs();
            return;
        }
        log_count = static_cast<int>(visible_logs.size());
        if (model_handle) {
            model_handle.DirtyVariable("visible_logs");
            model_handle.DirtyVariable("log_count");
        }
    }

    void ScrollLogsToBottom() {
        if (!log_autoscroll || !log_open || !document) return;
        if (Rml::Element* vp = document->GetElementById("console-viewport")) {
            vp->SetScrollTop(vp->GetScrollHeight());
        }
    }

    void SaveNow() {
        if (kvas::SaveConfig(config_path, cfg)) {
            runner.PushLocalLog("INF", "Saved config -> " + config_path);
        } else {
            runner.PushLocalLog("ERR", "Failed to save " + config_path);
        }
    }
};

void LoadWindowsCyrillicFonts() {
    const char* ui_fonts[] = {
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\segoeuib.ttf",
        "C:\\Windows\\Fonts\\seguisb.ttf",
    };
    for (const char* path : ui_fonts) {
        Rml::LoadFontFace(path, false);
    }
    const char* mono_fonts[] = {
        "C:\\Windows\\Fonts\\consola.ttf",
        "C:\\Windows\\Fonts\\consolab.ttf",
    };
    for (const char* path : mono_fonts) {
        Rml::LoadFontFace(path, false);
    }
    Rml::LoadFontFace("C:\\Windows\\Fonts\\segoeui.ttf", true);
}

} // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    KvasUiState state;
    state.launcher_dir = kvas::GetExecutableDir();
    state.config_path = state.launcher_dir + "\\kvas-config.json";
    state.hw = kvas::DetectHardware();
    state.hw_badge = kvas::FormatHwBadge(state.hw);

    bool first_run = !ConfigFileExists(state.config_path);
    state.cfg = kvas::LoadConfig(state.config_path);
    if (first_run) {
        kvas::ApplyAutoHardwareTuning(state.cfg, state.hw);
    }

    if (state.cfg.core_exe.empty()) {
        state.cfg.core_exe = kvas::ProcessRunner::DiscoverCoreExe(state.launcher_dir, state.cfg.game_dir);
    }

    if (!Backend::Initialize("Kvas Launcher", 1040, 680, true)) {
        return 1;
    }

    Rml::SetSystemInterface(Backend::GetSystemInterface());
    Rml::SetRenderInterface(Backend::GetRenderInterface());

    if (!Rml::Initialise()) {
        Backend::Shutdown();
        return 1;
    }

    LoadWindowsCyrillicFonts();

    Rml::Context* context = Rml::CreateContext("main", Rml::Vector2i(1040, 680));
    if (!context) {
        Rml::Shutdown();
        Backend::Shutdown();
        return 1;
    }

    if (Rml::DataModelConstructor ctor = context->CreateDataModel("launcher")) {
        if (auto log_handle = ctor.RegisterStruct<kvas::LogEntry>()) {
            log_handle.RegisterMember("ts", &kvas::LogEntry::ts);
            log_handle.RegisterMember("level", &kvas::LogEntry::level);
            log_handle.RegisterMember("msg", &kvas::LogEntry::msg);
        }
        ctor.RegisterArray<std::vector<kvas::LogEntry>>();

        ctor.Bind("fork_title", &state.fork_title);
        ctor.Bind("hw_badge", &state.hw_badge);
        ctor.Bind("status_text", &state.status_text);
        ctor.Bind("is_running", &state.is_running);

        ctor.Bind("renderer", &state.cfg.renderer);
        ctor.Bind("console_mode", &state.cfg.console_mode);
        ctor.Bind("prepare_mode", &state.cfg.prepare_mode);
        ctor.Bind("skip_intro", &state.cfg.skip_intro);

        ctor.Bind("stream_budget_mb", &state.cfg.stream_budget_mb);
        ctor.Bind("host_ram_floor_mb", &state.cfg.host_ram_floor_mb);
        ctor.Bind("kept_mips_mb", &state.cfg.kept_mips_mb);
        ctor.Bind("subrender_workers", &state.cfg.subrender_workers);

        ctor.Bind("resolution", &state.cfg.resolution);
        ctor.Bind("dlss_preset", &state.cfg.dlss_preset);

        ctor.Bind("resizable_bar", &state.cfg.resizable_bar);
        ctor.Bind("opt_release_held", &state.cfg.opt_release_held);
        ctor.Bind("opt_view_mirror", &state.cfg.opt_view_mirror);
        ctor.Bind("async_compute", &state.cfg.async_compute);
        ctor.Bind("rain_fix", &state.cfg.rain_fix);
        ctor.Bind("allow_tearing", &state.cfg.allow_tearing);
        ctor.Bind("vsync", &state.cfg.vsync);
        ctor.Bind("disable_ecoqos", &state.cfg.disable_ecoqos);

        ctor.Bind("game_dir", &state.cfg.game_dir);
        ctor.Bind("core_exe", &state.cfg.core_exe);
        ctor.Bind("cache_dir", &state.cfg.cache_dir);
        ctor.Bind("custom_env", &state.cfg.custom_env);

        ctor.Bind("log_open", &state.log_open);
        ctor.Bind("log_autoscroll", &state.log_autoscroll);
        ctor.Bind("log_filter", &state.log_filter);
        ctor.Bind("log_count", &state.log_count);
        ctor.Bind("visible_logs", &state.visible_logs);

        ctor.BindEventCallback("set_renderer", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList& args) {
            if (!args.empty()) {
                state.cfg.renderer = args[0].Get<Rml::String>();
                h.DirtyVariable("renderer");
            }
        });

        ctor.BindEventCallback("toggle_launch", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList&) {
            if (state.runner.IsRunning()) {
                state.runner.StopGraceful();
                state.is_running = false;
                state.status_text = "STOPPED";
                h.DirtyVariable("is_running");
                h.DirtyVariable("status_text");
            } else {
                state.SaveNow();
                std::string err;
                if (state.runner.Start(state.cfg, state.launcher_dir, kvas::LaunchAction::Play, err)) {
                    state.is_running = true;
                    state.status_text = (state.cfg.renderer == "native") ? "NATIVE" : "RUNNING";
                    state.log_open = true;
                    h.DirtyVariable("is_running");
                    h.DirtyVariable("status_text");
                    h.DirtyVariable("log_open");
                }
            }
        });

        ctor.BindEventCallback("prepare_shaders", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList&) {
            if (state.runner.IsRunning()) return;
            state.SaveNow();
            std::string err;
            if (state.runner.Start(state.cfg, state.launcher_dir, kvas::LaunchAction::PrepareShaders, err)) {
                state.is_running = true;
                state.status_text = "SHADERS";
                state.log_open = true;
                h.DirtyVariable("is_running");
                h.DirtyVariable("status_text");
                h.DirtyVariable("log_open");
            }
        });

        ctor.BindEventCallback("apply_nvprofile", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList&) {
            if (state.runner.IsRunning()) return;
            std::string err;
            if (state.runner.Start(state.cfg, state.launcher_dir, kvas::LaunchAction::NvProfile, err)) {
                state.is_running = true;
                state.status_text = "NVPROFILE";
                state.log_open = true;
                h.DirtyVariable("is_running");
                h.DirtyVariable("status_text");
                h.DirtyVariable("log_open");
            }
        });

        ctor.BindEventCallback("apply_defaults", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList&) {
            state.hw = kvas::DetectHardware();
            state.hw_badge = kvas::FormatHwBadge(state.hw);
            kvas::ApplyAutoHardwareTuning(state.cfg, state.hw);
            h.DirtyAllVariables();
            state.runner.PushLocalLog("INF", "Auto-tuned for " + state.hw_badge);
        });

        ctor.BindEventCallback("save_config", [&state](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
            state.SaveNow();
        });

        ctor.BindEventCallback("browse_game_dir", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList&) {
            std::string dir = kvas::PickFolderDialog(L"Select Game Directory (game_scarlett_master.exe)");
            if (!dir.empty()) {
                state.cfg.game_dir = dir;
                if (state.cfg.core_exe.empty()) {
                    state.cfg.core_exe = kvas::ProcessRunner::DiscoverCoreExe(state.launcher_dir, state.cfg.game_dir);
                    h.DirtyVariable("core_exe");
                }
                h.DirtyVariable("game_dir");
            }
        });

        ctor.BindEventCallback("browse_core_exe", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList&) {
            std::string exe = kvas::PickExeDialog();
            if (!exe.empty()) {
                state.cfg.core_exe = exe;
                h.DirtyVariable("core_exe");
            }
        });

        ctor.BindEventCallback("browse_cache_dir", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList&) {
            std::string dir = kvas::PickFolderDialog(L"Select Existing Shader Cache Directory (cache)");
            if (!dir.empty()) {
                state.cfg.cache_dir = dir;
                h.DirtyVariable("cache_dir");
            }
        });

        ctor.BindEventCallback("set_log_filter", [&state](Rml::DataModelHandle h, Rml::Event&, const Rml::VariantList& args) {
            if (!args.empty()) {
                state.log_filter = args[0].Get<Rml::String>();
                h.DirtyVariable("log_filter");
                state.RebuildVisibleLogs();
                state.ScrollLogsToBottom();
            }
        });

        ctor.BindEventCallback("clear_logs", [&state](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {
            state.all_logs.clear();
            state.RebuildVisibleLogs();
        });

        state.model_handle = ctor.GetModelHandle();
    }

    std::string rml_path = state.launcher_dir + "\\ui\\main.rml";
    state.document = context->LoadDocument(rml_path);
    if (!state.document) {
        state.document = context->LoadDocument("ui\\main.rml");
    }
    if (state.document) {
        state.document->Show();
    }

    state.runner.PushLocalLog("INF", "Kvas ready · " + state.hw_badge);

    bool running = true;
    bool ui_dirty = true;
    DWORD self_pid = GetCurrentProcessId();
    while (running) {
        bool proc_active = state.runner.IsRunning();
        running = Backend::ProcessEvents(context, nullptr, !proc_active);

        bool state_changed = false;
        if (proc_active != state.is_running) {
            state.is_running = proc_active;
            state.status_text = proc_active ? ((state.cfg.renderer == "native") ? "NATIVE" : "RUNNING") : "READY";
            if (state.model_handle) {
                state.model_handle.DirtyVariable("is_running");
                state.model_handle.DirtyVariable("status_text");
            }
            state_changed = true;
        }

        bool logs_changed = false;
        std::vector<kvas::LogEntry> batch;
        if (state.runner.DrainLogs(batch)) {
            state.AppendLogBatch(batch);
            state.ScrollLogsToBottom();
            logs_changed = true;
        }

        DWORD fg_pid = 0;
        if (HWND fg = GetForegroundWindow()) {
            GetWindowThreadProcessId(fg, &fg_pid);
        }
        bool focused = (fg_pid == self_pid);
        bool need_render = !proc_active || focused || ui_dirty || state_changed || logs_changed;
        if (need_render) {
            context->Update();
            Backend::BeginFrame();
            context->Render();
            Backend::PresentFrame();
            ui_dirty = false;
        }

        if (proc_active) {
            Sleep(focused ? 33 : 100);
        }
    }

    state.runner.StopGraceful();
    kvas::SaveConfig(state.config_path, state.cfg);

    Rml::Shutdown();
    Backend::Shutdown();
    return 0;
}
