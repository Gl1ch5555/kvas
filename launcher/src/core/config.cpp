#include "config.hpp"

#include <windows.h>
#include "yyjson.h"

#include <cstdio>
#include <string>

namespace kvas {

namespace {

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

void ReadStr(yyjson_val* obj, const char* key, std::string& dst) {
    yyjson_val* v = yyjson_obj_get(obj, key);
    if (v && yyjson_is_str(v)) {
        dst = yyjson_get_str(v);
    }
}

void ReadInt(yyjson_val* obj, const char* key, int& dst) {
    yyjson_val* v = yyjson_obj_get(obj, key);
    if (v && yyjson_is_int(v)) {
        dst = static_cast<int>(yyjson_get_int(v));
    }
}

void ReadBool(yyjson_val* obj, const char* key, bool& dst) {
    yyjson_val* v = yyjson_obj_get(obj, key);
    if (v && yyjson_is_bool(v)) {
        dst = yyjson_get_bool(v);
    }
}

} // namespace

void ApplyHardwareDefaults(KvasConfig& cfg) {
    cfg.renderer = "normal";
    cfg.console_mode = "series-s";
    cfg.prepare_mode = "full";
    cfg.skip_intro = true;

    cfg.stream_budget_mb = 0;
    cfg.card_budget_mb = 0;
    cfg.host_ram_floor_mb = 2048;
    cfg.kept_mips_mb = 256;
    cfg.subrender_workers = 6;

    cfg.resolution = "1920x1080";
    cfg.dlss_preset = "K";
    cfg.rr_preset = "auto";

    cfg.resizable_bar = false;
    cfg.opt_release_held = false;
    cfg.opt_view_mirror = false;
    cfg.async_compute = true;
    cfg.rain_fix = true;
    cfg.allow_tearing = true;
    cfg.vsync = false;
    cfg.lazy_pipelines = false;
    cfg.disable_ecoqos = false;
}

KvasConfig LoadConfig(const std::string& config_path) {
    KvasConfig cfg;
    yyjson_doc* doc = yyjson_read_file(config_path.c_str(), YYJSON_READ_ALLOW_BOM, nullptr, nullptr);
    if (!doc) {
        return cfg;
    }

    yyjson_val* root = yyjson_doc_get_root(doc);
    if (root && yyjson_is_obj(root)) {
        ReadStr(root, "gameDir", cfg.game_dir);
        ReadStr(root, "coreExe", cfg.core_exe);
        ReadStr(root, "cacheDir", cfg.cache_dir);
        ReadStr(root, "dataDir", cfg.data_dir);
        ReadStr(root, "shaderReplaceDir", cfg.shader_replace_dir);

        ReadStr(root, "renderer", cfg.renderer);
        ReadStr(root, "consoleMode", cfg.console_mode);
        ReadStr(root, "prepareMode", cfg.prepare_mode);
        ReadBool(root, "skipIntro", cfg.skip_intro);

        ReadInt(root, "streamBudgetMb", cfg.stream_budget_mb);
        ReadInt(root, "cardBudgetMb", cfg.card_budget_mb);
        ReadInt(root, "hostRamFloorMb", cfg.host_ram_floor_mb);
        ReadInt(root, "keptMipsMb", cfg.kept_mips_mb);
        ReadInt(root, "subrenderWorkers", cfg.subrender_workers);

        ReadStr(root, "resolution", cfg.resolution);
        ReadStr(root, "dlssPreset", cfg.dlss_preset);
        ReadStr(root, "rrPreset", cfg.rr_preset);
        ReadStr(root, "gameLanguage", cfg.game_language);

        ReadBool(root, "resizableBar", cfg.resizable_bar);
        ReadBool(root, "optReleaseHeld", cfg.opt_release_held);
        ReadBool(root, "optViewMirror", cfg.opt_view_mirror);
        ReadBool(root, "asyncCompute", cfg.async_compute);
        ReadBool(root, "rainFix", cfg.rain_fix);
        ReadBool(root, "allowTearing", cfg.allow_tearing);
        ReadBool(root, "vsync", cfg.vsync);
        ReadBool(root, "lazyPipelines", cfg.lazy_pipelines);
        ReadBool(root, "disableEcoqos", cfg.disable_ecoqos);

        ReadStr(root, "customEnv", cfg.custom_env);
    }

    yyjson_doc_free(doc);
    return cfg;
}

bool SaveConfig(const std::string& config_path, const KvasConfig& cfg) {
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    if (!doc) return false;

    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);

    yyjson_mut_obj_add_str(doc, root, "gameDir", cfg.game_dir.c_str());
    yyjson_mut_obj_add_str(doc, root, "coreExe", cfg.core_exe.c_str());
    yyjson_mut_obj_add_str(doc, root, "cacheDir", cfg.cache_dir.c_str());
    yyjson_mut_obj_add_str(doc, root, "dataDir", cfg.data_dir.c_str());
    yyjson_mut_obj_add_str(doc, root, "shaderReplaceDir", cfg.shader_replace_dir.c_str());

    yyjson_mut_obj_add_str(doc, root, "renderer", cfg.renderer.c_str());
    yyjson_mut_obj_add_str(doc, root, "consoleMode", cfg.console_mode.c_str());
    yyjson_mut_obj_add_str(doc, root, "prepareMode", cfg.prepare_mode.c_str());
    yyjson_mut_obj_add_bool(doc, root, "skipIntro", cfg.skip_intro);

    yyjson_mut_obj_add_int(doc, root, "streamBudgetMb", cfg.stream_budget_mb);
    yyjson_mut_obj_add_int(doc, root, "cardBudgetMb", cfg.card_budget_mb);
    yyjson_mut_obj_add_int(doc, root, "hostRamFloorMb", cfg.host_ram_floor_mb);
    yyjson_mut_obj_add_int(doc, root, "keptMipsMb", cfg.kept_mips_mb);
    yyjson_mut_obj_add_int(doc, root, "subrenderWorkers", cfg.subrender_workers);

    yyjson_mut_obj_add_str(doc, root, "resolution", cfg.resolution.c_str());
    yyjson_mut_obj_add_str(doc, root, "dlssPreset", cfg.dlss_preset.c_str());
    yyjson_mut_obj_add_str(doc, root, "rrPreset", cfg.rr_preset.c_str());
    yyjson_mut_obj_add_str(doc, root, "gameLanguage", cfg.game_language.c_str());

    yyjson_mut_obj_add_bool(doc, root, "resizableBar", cfg.resizable_bar);
    yyjson_mut_obj_add_bool(doc, root, "optReleaseHeld", cfg.opt_release_held);
    yyjson_mut_obj_add_bool(doc, root, "optViewMirror", cfg.opt_view_mirror);
    yyjson_mut_obj_add_bool(doc, root, "asyncCompute", cfg.async_compute);
    yyjson_mut_obj_add_bool(doc, root, "rainFix", cfg.rain_fix);
    yyjson_mut_obj_add_bool(doc, root, "allowTearing", cfg.allow_tearing);
    yyjson_mut_obj_add_bool(doc, root, "vsync", cfg.vsync);
    yyjson_mut_obj_add_bool(doc, root, "lazyPipelines", cfg.lazy_pipelines);
    yyjson_mut_obj_add_bool(doc, root, "disableEcoqos", cfg.disable_ecoqos);

    yyjson_mut_obj_add_str(doc, root, "customEnv", cfg.custom_env.c_str());

    std::string tmp_path = config_path + ".tmp";
    bool ok = yyjson_mut_write_file(tmp_path.c_str(), doc, YYJSON_WRITE_PRETTY, nullptr, nullptr);
    yyjson_mut_doc_free(doc);
    if (!ok) return false;

    std::wstring wtmp = Utf8ToWide(tmp_path);
    std::wstring wdst = Utf8ToWide(config_path);
    if (!MoveFileExW(wtmp.c_str(), wdst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(wtmp.c_str());
        return false;
    }
    return true;
}

} // namespace kvas
