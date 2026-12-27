#pragma once

#include <string>

namespace kvas {

struct KvasConfig {
    // Paths
    std::string game_dir;
    std::string core_exe;
    std::string cache_dir;
    std::string data_dir;
    std::string shader_replace_dir;

    // Launch mode
    std::string renderer = "normal";   // "normal" | "native"
    std::string console_mode = "series-s"; // "series-s" | "series-x"
    std::string prepare_mode = "full"; // "fast" | "balanced" | "full"
    bool skip_intro = true;

    // Hardware tuning (defaults tuned for Ryzen 5 7500F / RTX 3070m 8GB / 16GB RAM / 1080p)
    int stream_budget_mb = 0;          // 0 = auto (~7209 MB budget on 8 GB VRAM)
    int card_budget_mb = 0;            // 0 = auto
    int host_ram_floor_mb = 2048;      // Protects 16 GB system RAM from pagefile thrashing
    int kept_mips_mb = 256;            // 0 = auto
    int subrender_workers = 6;         // 0 = auto, 6 = physical cores on Ryzen 5 7500F

    // Upscaler & quality
    std::string resolution = "1920x1080";
    std::string dlss_preset = "K";     // K recommended for Ampere (M/L too heavy)
    std::string rr_preset = "auto";
    std::string game_language = "auto";

    // Performance & compatibility toggles
    bool resizable_bar = false;        // Toggleable (false = LARP_RESIZABLE_BAR=off)
    bool opt_release_held = false;     // LARP_OPT_RELEASE_HELD=1
    bool opt_view_mirror = false;      // LARP_OPT_VIEW_MIRROR=1
    bool async_compute = true;         // false => LARP_ASYNC_COMPUTE=0
    bool rain_fix = true;              // LARP_RAIN_FIX=1
    bool allow_tearing = true;         // false => LARP_NO_TEARING=1
    bool vsync = false;                // true => LARP_VSYNC=1
    bool lazy_pipelines = false;       // LARP_LAZY_PIPELINES=0
    bool disable_ecoqos = false;       // LARP_DISABLE_ECOQOS=1

    // Extra user overrides (KEY=VALUE per line)
    std::string custom_env;
};

// Loads config from <base_dir>/kvas-config.json (returns defaults if missing).
KvasConfig LoadConfig(const std::string& config_path);

// Atomically saves config to <base_dir>/kvas-config.json via yyjson.
bool SaveConfig(const std::string& config_path, const KvasConfig& cfg);

// Applies curated defaults for Ryzen 5 7500F + RTX 3070m 8GB + 16GB RAM + 1080p.
void ApplyHardwareDefaults(KvasConfig& cfg);

} // namespace kvas
