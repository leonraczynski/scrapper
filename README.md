# ![Scrapper](assets/scrapper-readme-heading.svg)

![Core: C++20](https://img.shields.io/badge/Core-C%2B%2B20-2b5b84?style=flat&logo=cplusplus&logoColor=white) ![Platform: Windows 11 x64](https://img.shields.io/badge/Platform-Windows%2011%20x64-0068a8?style=flat) ![API: Win32](https://img.shields.io/badge/API-Win32-087e83?style=flat) ![Build: PowerShell](https://img.shields.io/badge/Build-PowerShell-9b4d26?style=flat) ![Toolchain: MSVC](https://img.shields.io/badge/Toolchain-MSVC-6e4695?style=flat) ![Installer: Inno Setup](https://img.shields.io/badge/Installer-Inno%20Setup-305992?style=flat)

Author: Leon Raczyński

Scrapper is a lightweight Windows 11 x64 app that displays CPU, RAM, and GPU usage directly on the taskbar. It shows each metric on a separate line in the available space on the left side of the main taskbar. The GPU line appears when the graphics driver provides usage data.

The overlay lets clicks pass through to the taskbar. It hides when there is insufficient space, the taskbar is hidden, or the active window is in full-screen mode. The text uses the bundled Inter Regular font. You can exit Scrapper from the menu on its system tray icon.

## Building

Use PowerShell with the MSVC x64 build tools and the Windows SDK installed.

~~~powershell
.\build.ps1
~~~

This builds `build\Scrapper.exe` with the application icon embedded. To build a release with an installer, run `.\build.ps1 -Installer` with Inno Setup 6.3 or newer. For a portable copy of Inno Setup, pass its compiler path with `-InnoSetupCompiler <path-to-ISCC.exe>`.

Set `ScrapperVersion` in `installer\Scrapper.iss` and document changes since the previous version in `changelogs\X.Y.Z.md`. The release build writes `Scrapper-X.Y.Z-Setup.exe` and copies the release notes as `changelog.md` into `build\releases\Scrapper-X.Y.Z`.

## Installation

Download `Scrapper-X.Y.Z-Setup.exe` from **Releases** on GitHub or use a locally built installer. Run it to install Scrapper for your Windows account.

The installer lets you choose the destination folder. When upgrading, it suggests the folder used by the previous installation. The installer uses Polish when the Windows display language is Polish and English otherwise. **Run the application at system startup** is selected by default. **Create a desktop shortcut** is cleared by default. After installation, **Scrapper** is available in the Start menu.

If you enabled autostart for the portable version, disable it from that copy before switching to the installer. During an upgrade, the installer closes a running instance of Scrapper and launches the new version after a successful installation.

## Running the portable version

~~~powershell
.\build\Scrapper.exe
~~~

Scrapper runs one instance per Windows session. To close it, run `.\build\Scrapper.exe --stop`.

## Autostart for the portable version

Enable autostart from the folder where you intend to keep the executable. The command creates a shortcut in your Windows Startup folder. Scrapper will start the next time you sign in.

~~~powershell
.\build\Scrapper.exe --enable-autostart
~~~

If you plan to move the executable, run `.\build\Scrapper.exe --disable-autostart` first, then enable autostart again from the new location.

## Measurements

Scrapper samples usage once a second. CPU usage is the share of time the processor is active. RAM usage is the share of physical memory in use. GPU usage is the utilization of the busiest engine across all available graphics adapters. Brief spikes between samples may be less visible. Dashes next to CPU or RAM indicate that a valid sample is unavailable.

## License

Scrapper's source code and releases are distributed under the [Scrapper Noncommercial License](LICENSE.md). It allows free use, modification, and redistribution for noncommercial purposes. Selling Scrapper, charging for access, and other commercial uses require separate written permission from the copyright holder.

The Inter font is distributed under the [SIL Open Font License 1.1](assets/fonts/Inter-OFL.txt).
