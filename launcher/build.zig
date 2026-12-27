const std = @import("std");
const rmlui_sources = @import("rmlui_sources.zig");

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{
        .default_target = .{
            .cpu_arch = .x86_64,
            .os_tag = .windows,
            .abi = .gnu,
        },
    });
    const optimize = b.standardOptimizeOption(.{
        .preferred_optimize_mode = .ReleaseFast,
    });

    const exe = b.addExecutable(.{
        .name = "kvas",
        .root_module = b.createModule(.{
            .target = target,
            .optimize = optimize,
            .link_libc = true,
            .link_libcpp = true,
        }),
    });
    exe.subsystem = .windows;

    const ft_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    ft_mod.addIncludePath(b.path("src/ftconfig"));
    ft_mod.addIncludePath(b.path("vendor/freetype/include"));
    ft_mod.addCSourceFiles(.{
        .root = b.path("vendor/freetype"),
        .files = &.{
            "src/autofit/autofit.c",
            "src/base/ftbase.c",
            "src/base/ftbbox.c",
            "src/base/ftbitmap.c",
            "src/base/ftdebug.c",
            "src/base/ftglyph.c",
            "src/base/ftinit.c",
            "src/base/ftmm.c",
            "src/base/ftstroke.c",
            "src/base/ftsynth.c",
            "src/base/ftsystem.c",
            "src/cff/cff.c",
            "src/psaux/psaux.c",
            "src/pshinter/pshinter.c",
            "src/psnames/psnames.c",
            "src/raster/raster.c",
            "src/sfnt/sfnt.c",
            "src/smooth/smooth.c",
            "src/truetype/truetype.c",
        },
        .flags = &.{
            "-DFT2_BUILD_LIBRARY",
            "-DFT_CONFIG_MODULES_H=<ftmodule.h>",
            "-fno-sanitize=undefined",
        },
    });
    const freetype_lib = b.addLibrary(.{
        .name = "freetype",
        .linkage = .static,
        .root_module = ft_mod,
    });

    const yyjson_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
    });
    yyjson_mod.addIncludePath(b.path("vendor/yyjson/src"));
    yyjson_mod.addCSourceFiles(.{
        .root = b.path("vendor/yyjson/src"),
        .files = &.{"yyjson.c"},
        .flags = &.{ "-std=c99", "-DYYJSON_DISABLE_NON_STANDARD=1" },
    });
    const yyjson_lib = b.addLibrary(.{
        .name = "yyjson",
        .linkage = .static,
        .root_module = yyjson_mod,
    });

    const rml_flags: []const []const u8 = &.{
        "-std=c++17",
        "-DNDEBUG",
        "-DRMLUI_STATIC_LIB",
        "-DWIN32_LEAN_AND_MEAN",
        "-DNOMINMAX",
        "-DUNICODE",
        "-D_UNICODE",
    };

    const rml_mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libc = true,
        .link_libcpp = true,
    });
    rml_mod.addIncludePath(b.path("vendor/RmlUi/Include"));
    rml_mod.addIncludePath(b.path("vendor/RmlUi/Backends"));
    rml_mod.addIncludePath(b.path("vendor/freetype/include"));
    rml_mod.addIncludePath(b.path("src/ftconfig"));
    rml_mod.addCSourceFiles(.{
        .root = b.path("vendor/RmlUi"),
        .files = rmlui_sources.files,
        .flags = rml_flags,
    });
    const rml_lib = b.addLibrary(.{
        .name = "rmlui",
        .linkage = .static,
        .root_module = rml_mod,
    });

    exe.root_module.addIncludePath(b.path("src"));
    exe.root_module.addIncludePath(b.path("vendor/RmlUi/Include"));
    exe.root_module.addIncludePath(b.path("vendor/RmlUi/Backends"));
    exe.root_module.addIncludePath(b.path("vendor/yyjson/src"));
    exe.root_module.addCSourceFiles(.{
        .root = b.path("src"),
        .files = &.{
            "main.cpp",
            "core/config.cpp",
            "core/process.cpp",
        },
        .flags = rml_flags,
    });

    exe.root_module.linkLibrary(rml_lib);
    exe.root_module.linkLibrary(freetype_lib);
    exe.root_module.linkLibrary(yyjson_lib);

    const win_libs = [_][]const u8{
        "d3d11", "d3d12", "dxgi", "d3dcompiler_47", "imm32",
        "gdi32", "user32", "shell32", "ole32",
        "advapi32", "comdlg32", "uuid",
    };
    for (win_libs) |lib| {
        exe.root_module.linkSystemLibrary(lib, .{});
    }

    b.installArtifact(exe);
    b.installDirectory(.{
        .source_dir = b.path("ui"),
        .install_dir = .bin,
        .install_subdir = "ui",
    });
}
