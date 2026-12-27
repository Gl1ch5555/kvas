# Kvas

Облегчённый нативный форк с собственным C++ лаунчером (**RmlUi 6.3 `Win32_DX11` + Zig `x86_64-windows-gnu` + FreeType + `yyjson`**) и автоматической подстройкой под железо при старте.

## Возможности
- **Вес лаунчера**: ~2.9 МБ одним `.exe`, без WebView2, Chromium и VC++ Redistributable.
- **Автонастройка при первом запуске**: определяет GPU/VRAM (DXGI), объём ОЗУ, число физических ядер, разрешение экрана и статус **Resizable BAR** (D3D12 `GPUUploadHeapSupported`).
- **Совместимость со старыми шейдерами**: укажи существующую папку кэша в поле `Shader Cache Dir` — перекомпиляция с нуля не нужна.
- **Режимы Standard и Native**: поддержка `kvas-core.exe` (и фоллбэк на `vodka-continued.exe` / `larp.exe`) и `native/kvas-native.exe` (`vodka-native.exe`).

## Быстрый старт
1. Скачай готовый архив из **Releases** или **Actions → Artifacts**.
2. Распакуй папку и запусти `kvas.exe`.
3. Выбери папку игры (`game_scarlett_master.exe`) и, при желании, папку со старым кэшем шейдеров.
4. Нажми **PLAY**.
