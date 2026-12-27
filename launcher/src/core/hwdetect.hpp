#pragma once

#include "config.hpp"

#include <windows.h>
#include <dxgi.h>
#include <d3d12.h>
#ifndef __D3D12_FEATURE_DATA_D3D12_OPTIONS16_DEFINED__
#define __D3D12_FEATURE_DATA_D3D12_OPTIONS16_DEFINED__
// Fallback enum/struct if mingw-w64 d3d12.h predates Agility SDK Options16
struct KvasD3D12Options16 {
    BOOL DynamicDepthBiasSupported;
    BOOL GPUUploadHeapSupported;
};
#endif


#include <cstdio>
#include <string>

namespace kvas {

struct HardwareInfo {
    std::string gpu_name = "Unknown GPU";
    int vram_mb = 8192;
    int ram_mb = 16384;
    int logical_cores = 12;
    int screen_w = 1920;
    int screen_h = 1080;
    bool rebar_supported = false;
};

inline std::string WideToUtf8Hw(const wchar_t* w) {
    if (!w || !*w) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), len - 1, nullptr, nullptr);
    return out;
}

inline HardwareInfo DetectHardware() {
    HardwareInfo info;

    // 1. RAM
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        info.ram_mb = static_cast<int>(mem.ullTotalPhys / (1024ULL * 1024ULL));
    }

    // 2. CPU logical threads
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    if (si.dwNumberOfProcessors > 0) {
        info.logical_cores = static_cast<int>(si.dwNumberOfProcessors);
    }

    // 3. Screen resolution
    int sx = GetSystemMetrics(SM_CXSCREEN);
    int sy = GetSystemMetrics(SM_CYSCREEN);
    if (sx > 0 && sy > 0) {
        info.screen_w = sx;
        info.screen_h = sy;
    }

    // 4. GPU + VRAM via DXGI + ReBAR check via D3D12_FEATURE_D3D12_OPTIONS16
    IDXGIFactory1* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory) {
        IDXGIAdapter1* best = nullptr;
        SIZE_T best_vram = 0;
        for (UINT i = 0; ; ++i) {
            IDXGIAdapter1* ad = nullptr;
            if (factory->EnumAdapters1(i, &ad) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(ad->GetDesc1(&desc))) {
                if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && desc.DedicatedVideoMemory > best_vram) {
                    if (best) best->Release();
                    best = ad;
                    best_vram = desc.DedicatedVideoMemory;
                    info.gpu_name = WideToUtf8Hw(desc.Description);
                    info.vram_mb = static_cast<int>(desc.DedicatedVideoMemory / (1024ULL * 1024ULL));
                    continue;
                }
            }
            ad->Release();
        }

        if (best) {
            ID3D12Device* dev = nullptr;
            if (SUCCEEDED(D3D12CreateDevice(best, D3D_FEATURE_LEVEL_12_0, __uuidof(ID3D12Device), reinterpret_cast<void**>(&dev))) && dev) {
                KvasD3D12Options16 opt16{};
                if (SUCCEEDED(dev->CheckFeatureSupport(static_cast<D3D12_FEATURE>(46), &opt16, sizeof(opt16)))) {
                    info.rebar_supported = (opt16.GPUUploadHeapSupported != FALSE);
                }
                dev->Release();
            }
            best->Release();
        }
        factory->Release();
    }

    return info;
}

inline void ApplyAutoHardwareTuning(KvasConfig& cfg, const HardwareInfo& hw) {
    cfg.resolution = std::to_string(hw.screen_w) + "x" + std::to_string(hw.screen_h);
    cfg.resizable_bar = hw.rebar_supported;

    // VRAM tiering
    if (hw.vram_mb <= 9216) {
        cfg.console_mode = "series-s";
        cfg.dlss_preset = "K";
        cfg.kept_mips_mb = 256;
        cfg.stream_budget_mb = 0; // auto (~7209 MB on 8GB)
    } else {
        cfg.console_mode = "series-x";
        cfg.dlss_preset = "K";
        cfg.kept_mips_mb = 384;
        cfg.stream_budget_mb = 0;
    }

    // System RAM protection (16GB vs 32GB+)
    cfg.host_ram_floor_mb = (hw.ram_mb <= 18432) ? 2048 : 0;

    // Physical cores estimate (clamp 5..8 per vodka-continued config.rs)
    int phys = hw.logical_cores / 2;
    if (phys < 5) phys = 5;
    if (phys > 8) phys = 8;
    cfg.subrender_workers = phys;

    cfg.async_compute = true;
    cfg.rain_fix = true;
    cfg.allow_tearing = true;
    cfg.vsync = false;
    cfg.skip_intro = true;
}

inline std::string FormatHwBadge(const HardwareInfo& hw) {
    char buf[192];
    std::snprintf(
        buf, sizeof(buf),
        "%s · %dGB VRAM · %dGB RAM · %dx%d · ReBAR %s",
        hw.gpu_name.c_str(),
        (hw.vram_mb + 512) / 1024,
        (hw.ram_mb + 512) / 1024,
        hw.screen_w,
        hw.screen_h,
        hw.rebar_supported ? "ON" : "OFF"
    );
    return buf;
}

} // namespace kvas
