
SmartTaskbar++
=====

* SmartTaskbar++ is an ultra-lightweight utility that automatically switches the display state of the Windows Taskbar, manages monitor brightness, and applies global screen color effects.

Architecture
------------------

* **100% Pure C Win32**:
  * **Single Native Executable (`SmartTaskbarDaemon.exe`)**: Both the background tray daemon and the Settings UI are written in pure C Win32 with zero `.NET` runtime dependency (~1.1 MB on disk, ~2–3 MB RAM, 0% idle CPU, instant startup).
  * **Unified Native Tray Flyout**: Right-clicking the tray icon opens a custom dark/light-themed Win32 popup with live click-to-jump brightness sliders, Auto Mode & fullscreen toggles, Screen Effects submenu, Settings, and Exit.
  * **On-Demand Settings Window**: Created only when you open *Settings...* and releases its UI resources immediately when closed.
  * **PerMonitorV2 High-DPI**: Crisp native rendering on 4K and mixed-DPI multi-monitor setups with zero bitmap blur.

Features
-----

#### Auto Mode (SmartTaskbar)

* In Auto Mode, SmartTaskbar hides the Taskbar when the focused window intersects with it.
* Automatically ignores detached laptop screens when the lid is closed (clamshell mode).

#### Screen Effects (Integrated from NegativeScreen)
* Click the tray icon to instantly toggle active screen effects.
* Apply global color filters to your display, including:
    * **Negative Mode**: Classic color inversion.
    * **Night Mode (Negative Red)**: Inverted colors with a red filter for eye comfort.
    * **Smart Inversion**: Modern hue-shifting logic that preserves natural colors while inverting brightness.
    * Grayscale, Sepia, and more.

#### DDC/CI & Internal Brightness Control
* Control external monitor brightness over **DDC/CI** and laptop panel brightness over **WMI** directly from the tray menu or global shortcuts.
* **Custom Hotkeys & Per-Monitor Memory**: Bind global keyboard shortcuts per monitor or across all displays, with persistent nicknames and offline monitor memory (`%` or `pts`).
* **Click-to-Jump Sliders**: Click anywhere on a brightness slider to jump straight to that level, or drag smoothly.
* *Planned*: Contrast, volume, and additional DDC/CI controls.

Author
------

* [anmolbyte](https://github.com/anmolbyte)

Credits
----

This application is a combined work of three excellent utilities:

* **SmartTaskbar**: Original taskbar management logic by [ChanpleCai](https://github.com/ChanpleCai/SmartTaskbar).
* **NegativeScreen**: Global screen inversion and color matrix engine by [Melvyn Laïly](https://github.com/mlaily/NegativeScreen).
* **Twinkle Tray**: Brightness control and keybinding UI were heavily inspired by [Twinkle Tray](https://github.com/xanderfrangos/twinkle-tray).

License
----

This project is licensed under the **GNU General Public License v3.0** (GPL-3.0) due to the integration of NegativeScreen's core logic. 

* The original SmartTaskbar code by ChanpleCai was MIT licensed.
* The NegativeScreen code by Melvyn Laïly is GPL-3.0 licensed.
* As a derivative work, this combined application is distributed under GPL-3.0.

Build
-----
* Google Antigravity and OpenCode
