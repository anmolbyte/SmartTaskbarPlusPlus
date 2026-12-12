# SmartTaskbar++ 2.3.1 — Windows 11 Bugfixes & Performance Optimizations 🛠️

## 🌟 What's Fixed & Improved in 2.3.1

### 1. Windows 11 Taskbar Auto-Hide & Context Menu Fixes
* **Right-Click Menu & Shell Flyout Detection**: Recognizes Windows 11 XAML popups (`Xaml_WindowedPopupClass` scoped to Explorer's PID), `#32768` classic menus, `GUI_INMENUMODE`, tray overflow flyouts (`TopLevelWindowForOverflowXamlIsland` / `NotifyIconOverflowWindow`), Start/Search/Quick Settings, and SmartTaskbar++'s own flyout/submenu — preventing the hidden taskbar from collapsing while a menu is open, while checking `DWMWA_CLOAKED` so dismissing a menu with `Esc` never leaves the taskbar stuck open.
* **350 ms Hide Grace Period**: Bridges the floating ~8–12 px gap between the Windows 11 taskbar and its menus/thumbnail previews so moving the cursor onto a popup does not trigger an instant hide.
* **Per-Tick Rect Refresh & 0x05D1 Deduplication**: Refreshes taskbar geometry every tick and throttles duplicate `0x05D1` show/hide messages within 500 ms during Explorer's XAML slide animations.
* **DPI-Safe Geometry Detection**: Widened alignment and off-screen tolerances in `compute_geometry_scored()` for Windows 11 125%–200% DPI scaling.

### 2. CPU, RAM, Disk I/O & Power Optimizations
* **Event-Driven Engine + Adaptive Timer**: Added `SetWinEventHook` (`EVENT_SYSTEM_FOREGROUND`, `MOVESIZEEND`, `MINIMIZESTART`/`END`, `OBJECT_DESTROY`) and `O(1)` foreground/stack fast-path checks before `EnumWindows`. Engine timer runs at `0 ms` when Auto Mode is off or the session is locked (`wtsapi32.dll`) / suspended (`WM_POWERBROADCAST`), `125 ms` during active transitions/hover, and `500 ms` when idle.
* **Dynamic `winhttp.dll` Loading**: `winhttp.dll` is now loaded only inside the update check worker thread and unloaded immediately afterward (no persistent WinHTTP/TLS stack in idle RAM, no `winhttp` link dependency).
* **On-Demand Settings UI & Flyout Resources**: Deferred `InitCommonControlsEx` until first UI/flyout open, shared a single target-ID table across hotkey cards, allocated Settings UI row/card arrays dynamically on open and trimmed working set on close, and cached GDI pens in `flyout.c`.
* **Cached Settings/Log Paths & Log Rotation**: Cached `settings_get_path()` via `InitOnceExecuteOnce`, cached the `daemon.log` path with a 256 KB cap, and gated verbose trace logging behind `#ifndef NDEBUG` (errors/crashes always log via `daemon_log_error`).
* **Size-Optimized Release Builds**: Added `/Os /GL /DNDEBUG` + `/LTCG /OPT:REF /OPT:ICF` (MSVC) and `-Os -DNDEBUG -flto -ffunction-sections -fdata-sections -Wl,--gc-sections -s` (GCC).

---

# SmartTaskbar++ 2.3.0 — Multi-Monitor, DDC/CI Extended Controls & Custom Matrices 🖥️

## 🌟 What's New in 2.3.0

### 1. Independent Multi-Monitor Auto-Hide
* **Secondary taskbars** (`Shell_SecondaryTrayWnd`) are now tracked and managed independently alongside the primary taskbar.
* Each monitor's taskbar only hides when a window intersects *its own* taskbar — windows on Monitor 2 no longer affect Monitor 1's taskbar, and vice versa.
* Preserves per-taskbar hiding stacks and foreground window state independently for each display.

### 2. Extended DDC/CI Hotkeys — Contrast, Speaker Volume & Power Mode
* Hotkey rules in the **Brightness** tab now expose a **Feature** selector: **Brightness**, **Contrast**, **Speaker Volume**, and **Power Mode**.
* **Contrast** (`VCP 0x12`): Increase/Decrease/Set contrast directly on external DDC/CI monitors.
* **Speaker Volume** (`VCP 0x62`): Control built-in monitor speaker volume on displays with HDMI/DP audio.
* **Power Mode** (`VCP 0xD6`): Instantly put external monitors into **Standby** or turn them **Off** via a keyboard shortcut — no waiting for Windows power timeout.
* All new features use the same event-driven hotkey engine — zero background CPU cost when idle.

### 3. Custom Color Matrix Presets
* The **Color Effects** tab now has **New**, **Clone**, and **Delete** buttons for managing user-defined color matrix presets.
* Each custom preset exposes a live **5×5 editable cell grid** — directly enter float values for each matrix element, then hit **Save**.
* Compatible with presets created in Melvyn Laïly's `ColorMatrixViewer` tool. Great for custom accessibility filters (Daltonization, high-contrast, custom tints).
* Custom matrices are stored in `settings.json` alongside built-in presets and persist across restarts.

### 4. Import / Export Settings (New Tab)
* A dedicated **"Import / Export"** tab in Settings lets you back up and restore your full configuration.
* **Export**: Saves all settings — including monitor nicknames, hotkey rules, custom matrices, and preferences — to a portable `.json` file via a standard Save dialog.
* **Import**: Loads a previously exported file and applies it live, triggering a full daemon reload.
* **Reset to Defaults**: One-click reset of all settings back to factory defaults.
* **Open Settings Folder**: Opens the `%APPDATA%\SmartTaskbar` directory in Explorer for direct file access.

---

# SmartTaskbar++ 2.2.0 — 100% Pure C Win32 Rewrite ⚡

SmartTaskbar++ 2.2 rewrites the **entire application** — including the Settings UI, JSON persistence, startup integration, and GitHub updater — in **pure C Win32**. Zero `.NET` runtime required.

---

## 🌟 What's New in 2.2.0

### 1. Entire App Rewritten in Pure C Win32 (Single ~1.1 MB Executable)
* **No `.NET` Dependency**: `SmartTaskbarDaemon.exe` now contains both the background daemon and the native Win32 Settings window in a single self-contained binary.
* **Instant Settings Launch**: Clicking *Settings...*, double-clicking the tray icon, or re-launching the desktop shortcut opens the native Win32 Settings window immediately in-process, and releases its UI resources on close.
* **Full Feature Parity**: General, Color Effects, Brightness (live/offline monitors, nicknames, custom hotkey recorder), and automatic `WinHttp` GitHub release checks.

### 2. Click-to-Jump Brightness & Threshold Sliders
* Clicking anywhere along a slider bar (in both the tray right-click menu and the Settings window) now **jumps directly to that position** instead of stepping in increments, with smooth click-and-drag tracking.

### 3. Concurrency, JSON & Reliability Hardening
* Replaced `strstr` JSON scanning with a full UTF-8 recursive-descent JSON parser/serializer supporting `\uXXXX` escapes, Windows paths, and nested monitor/hotkey structures.
* Added separate hardware (`g_physLock`) and state (`g_cs`) locking with generation-checked DDC/CI handle cleanup to prevent handle races during display refresh/sleep/wake.
* Added `DWMWA_CLOAKED` detection in the taskbar auto-hide engine to ignore cloaked UWP/virtual-desktop windows.

---

## 🌟 Previous Highlights (from v2.1.0)

### 1. DDC/CI Hardware Brightness Control
* Controls **external monitor brightness over DDC/CI** (VCP code 0x10) using the Windows `Dxva2` API — no OSD required.
* Falls back to **WMI (`WmiMonitorBrightnessMethods`)** for internal laptop panels.
* Handles edge-case monitors that return a zero physical handle (fixed via `has_physical_handle` guard).
* Physical monitor handles are **re-acquired on every write** to survive sleep/wake and hotplug events.
* Brightness state is persisted in `AppSettings` and survives daemon restarts.

### 2. Global Hotkeys for Brightness
* Define any number of brightness shortcuts in `settings.json` via the `BrightnessShortcuts` JSON array.
* Supports full accelerator-string parsing: `Ctrl`, `Alt`, `Shift`, `Win` + any key.
* Default bindings: **Ctrl+Alt+Down** (dim) / **Ctrl+Alt+Up** (raise) in 10% increments.
* Registered via `RegisterHotKey` on daemon startup; unregistered cleanly on exit.
* Hotkey status displayed live in the Settings → Brightness tab.

### 3. Unified Native Win32 Right-Click Menu
* The entire tray right-click experience is now a **single custom Win32 popup window** — no HMENU, no system-drawn menu.
* **Live brightness slider** appears at the top of the menu on first click (no submenu needed).
* Screen Effects, Auto Mode, Hide when Fullscreen, Settings, and Exit — all in one dark/light-themed panel.
* Windows 11 **rounded corners** and DPI-aware sizing.
* Screen Effects opens as a native **cascading submenu flyout**.

### 4. Desktop & Process Reliability Fixes
* Daemon explicitly opens `WinSta0\Default` at startup (`OpenDesktopW` + `SetThreadDesktop`) — tray icon registers correctly even when launched by Task Scheduler or non-interactive callers.
* Double-clicking the desktop shortcut when the daemon is already running now **opens the Settings window** instead of silently exiting.
* Settings process is launched with `lpDesktop = "WinSta0\\Default"` — always visible on the user's desktop.
* `daemon.log` written to `%APPDATA%\SmartTaskbar\daemon.log` for diagnostics.

---

## 🌟 Also in this release (from v2.0.0)

SmartTaskbar++ 2.0 is a complete architectural transformation designed for **ultimate lightweightedness, native performance, and 4K display fidelity**.

---

## 🌟 Major Highlights & New Features

### 1. Split Daemon Architecture (Pure C Background Daemon + On-Demand C# UI)
* **Background Daemon (`SmartTaskbarDaemon.exe`)**:
  * Rewritten in **pure C Win32**.
  * Sits in your system tray at an astonishing **~1.5 MB of RAM** (down from ~35 MB) and **0.0% CPU**.
  * Instant cold start in **< 35 milliseconds** on Windows boot.
  * Handles the 125ms taskbar auto-hide loop, screen color effects, and quick-toggle icon clicks natively without loading the .NET CLR.
* **On-Demand Settings Companion (`SmartTaskbarSettings.exe`)**:
  * The rich C# WinForms settings window runs **ONLY** when you click *"Settings..."* from the tray menu.
  * When closed, the process **completely terminates and unloads 100% of its memory from RAM**, returning your system to the ~1.5 MB daemon.
  * Single-instance enforcement: clicking *"Settings..."* while already open restores and brings the existing window to the front.

### 2. High-DPI & 4K Fix (Crisp Native Pixels, Zero Blur)
* Integrated embedded application manifests with **`PerMonitorV2` High-DPI Awareness**.
* Windows will **never bitmap-stretch** the window. Text, borders, and controls now render directly to native hardware pixels on 4K, 1440p, and mixed-DPI multi-monitor setups.

### 3. Native Win32 System Tray Menu
* The right-click tray menu is now a 100% native Win32 popup menu (`TrackPopupMenuEx`).
* Transient memory: menu resources are created on demand and destroyed (`DestroyMenu`) the microsecond you click away.
* Full menu access to Auto Mode toggles, Fullscreen auto-hide overrides, Screen Effects (Negative, Smart Inversion variations, Night Red, Grayscale, Sepia), and Settings.

### 4. Smart Display Detection (Clamshell / Lid Closed Support)
* The daemon now cross-references internal laptop panels with `EnumDisplayDevices` (`DISPLAY_DEVICE_ATTACHED_TO_DESKTOP`).
* When your laptop lid is closed (or when using *"Second screen only"*), the inactive internal screen is automatically hidden from menus and brightness controls.
* Opening the lid instantly restores the panel via `WM_DISPLAYCHANGE`.

### 5. Multi-Threaded Concurrency & Race Condition Hardening
* **Dual-Channel Named Event Synchronization**: Dedicated channels (`SmartTaskbar_ReloadSettings` and `SmartTaskbar_UIReloadSettings`) prevent AutoReset event listener competition between the daemon and UI.
* **Atomic JSON Storage**: Settings are written to `.tmp` files and swapped via atomic filesystem replacements (`MoveFileExW` / `File.Move`), eliminating partially read configurations.
* Stress-tested with 8 concurrent OS threads performing 400 simultaneous operations with 0 errors or lock collisions.

---

## 📦 What's Included

* **`SmartTaskbar_v2.0.0_Setup.exe`**: Inno Setup installer that registers the C daemon for Windows startup.
* **`SmartTaskbarDaemon.exe`**: The standalone pure C background daemon (~900 KB).
* **`SmartTaskbarSettings.exe`**: The standalone on-demand C# settings companion.
