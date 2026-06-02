# EndLauncher

[中文](#中文) | [English](#english)

---

## 中文

EndLauncher 是一个面向 **《明日方舟：终地》** 的 Windows 启动器与模组管理实验项目。它使用 C++20、Win32、Direct3D 11 和 Dear ImGui 构建，目标是把游戏启动、运行参数、EFMI/XXMI 模组链路、GameBanana 模组目录、已安装模组管理，以及渠道/账号配置档切换整合到一个本地工具里。

> 项目仍处于早期阶段。请在理解风险后使用，并在修改游戏目录、加载器目录或账号数据前做好备份。

### 主要功能

- 启动面板：配置 `Endfield.exe` 路径、启动参数，并可选择是否经由 XXMI/EFMI 模组链路启动。
- 模组工坊：同步 GameBanana 上的 Endfield 模组列表，支持搜索、分页、封面缓存、下载与安装。
- 模组管理：查看已安装模组，启用/禁用本地模组载荷，应用配置，清理不需要的模组。
- 加载器状态：下载并部署 EFMI Package、XXMI Libs Package 与 XXMI Launcher，检查核心文件、运行库、目录结构和清单状态。
- 渠道/账号切换：支持官方国服、Bilibili 国服、国际服、Google Play 等渠道配置档，支持账号快照捕获、切换与启动后应用。
- 配置页面：支持游戏路径、启动参数、强制 DX11、开机自启、关闭行为、下载限速和语言切换。
- 托盘后台：可配置关闭窗口时最小化到系统托盘或直接退出。
- 本地化：内置英文回退文本，并提供简体中文语言包 `assets/locales/zh-CN.json`。

### 目录结构

```text
.
├── assets/                 # 字体、图片和语言包
├── external/imgui/         # Dear ImGui 源码和 Win32/DX11 后端
├── src/                    # 启动器核心源码
│   ├── main.cpp            # Win32 入口、窗口、托盘菜单
│   ├── d3d11_context.*     # Direct3D 11 渲染上下文
│   ├── imgui_layer*        # UI、配置、启动、模组、管理、切换页面
│   ├── mods_service.*      # GameBanana、EFMI/XXMI、模组缓存/安装
│   └── switch_service.*    # 渠道与账号快照切换逻辑
├── EndLauncher.sln         # Visual Studio 解决方案
├── EndLauncher.vcxproj     # Visual C++ 项目文件
└── LICENSE                 # GPL-3.0 许可证
```

### 环境要求

- Windows 10 或更新版本。
- Visual Studio 或兼容的 MSVC 工具链，项目文件当前使用 `PlatformToolset v145`。
- Windows 10 SDK。
- C++20 支持。
- Direct3D 11 运行环境。
- `nlohmann/json` 头文件依赖。当前源码通过 `<nlohmann/json.hpp>` 引用，建议使用 vcpkg 或项目本地 include 路径提供。

### 构建

使用 Visual Studio：

1. 打开 `EndLauncher.sln`。
2. 选择 `x64` 和 `Release` 或 `Debug`。
3. 确认 `nlohmann/json.hpp` 可被编译器找到。
4. 构建解决方案。

使用 Developer PowerShell：

```powershell
msbuild .\EndLauncher.sln /p:Configuration=Release /p:Platform=x64
```

### 使用

1. 启动 `EndLauncher.exe`。
2. 在 `CONFIG / 设置` 页面选择 `Endfield.exe`。
3. 如需使用模组，在 `MODS / 模组` 页面选择 EFMI 目标目录并安装加载器链路。
4. 在模组工坊中同步、搜索并下载模组。
5. 在 `MANAGEMENT / 管理` 页面启用或禁用已安装模组，并应用配置。
6. 如需切换渠道或账号配置档，在 `SWITCH / 切换` 页面先捕获当前账号快照，再进行切换。
7. 回到 `LAUNCH / 启动` 页面启动游戏。

### 配置与缓存

- `endlauncher-config.ini`：启动器运行配置，如游戏路径、启动参数、语言、关闭行为等。
- `endlauncher-layout.ini`：ImGui 窗口布局。
- `mods-cache/`：GameBanana 页面缓存、封面缓存、下载归档、模组安装标记、EFMI/XXMI 相关文件。
- `%LOCALAPPDATA%/EndLauncher`：账号/渠道切换快照数据优先保存位置；无法解析环境变量时会退回到工作区内的 `switch-data/`。

### 免责声明

- EndLauncher 是非官方项目，与 Hypergryph、GRYPHLINE、GameBanana、SpectrumQT、EFMI、XXMI 或相关游戏/工具作者没有从属、授权或背书关系。
- 本项目不会也不能保证模组、第三方加载器或外部下载内容的安全性、兼容性、合法性或持续可用性。
- 使用模组、修改游戏目录、注入/加载第三方运行库、切换账号数据或自动终止游戏进程都可能导致数据丢失、游戏异常、账号风险或违反相关服务条款。
- 在执行渠道/账号切换、安装加载器、应用模组配置前，请自行备份游戏目录、配置目录和账号相关数据。
- 项目按 GPL-3.0 许可证以“现状”提供，不附带任何明示或暗示担保。使用者需自行承担使用风险。

### To-dos

- [ ] 完善发布流程，区分源码包、运行时包和缓存/构建产物。
- [ ] 补充更完整的安装、升级和故障排查文档。
- [ ] 增加英文、繁体中文等更多语言包，并完善本地化覆盖率。
- [ ] 为模组安装、启用/禁用、删除和应用配置增加更明确的回滚机制。
- [ ] 增加账号快照校验、冲突提示和恢复向导。
- [ ] 增加单元测试或集成测试，覆盖缓存解析、下载状态、配置保存和切换逻辑。
- [ ] 增加日志导出、错误报告和诊断面板。
- [ ] 优化网络请求策略，包括超时、重试、限速和离线模式。
- [ ] 支持代码签名和更清晰的安全提示。
- [ ] 整理第三方依赖版本与许可证归属。

### 许可证

本项目基于 [GPL-3.0](LICENSE) 发布。第三方依赖和资源遵循各自许可证。

---

## English

EndLauncher is an experimental Windows launcher and mod-management tool for **Arknights: Endfield**. It is built with C++20, Win32, Direct3D 11, and Dear ImGui, and aims to bring game launch settings, runtime arguments, the EFMI/XXMI mod chain, the GameBanana mod catalog, installed mod management, and channel/account profile switching into one local desktop tool.

> This project is still early-stage software. Please understand the risks and back up your game, loader, and account-related data before using destructive or state-changing features.

### Features

- Launch panel: configure the `Endfield.exe` path, launch arguments, and optional XXMI/EFMI routed launch.
- Mod workshop: sync the Endfield mod catalog from GameBanana with search, paging, cover caching, download, and install flows.
- Mod management: inspect installed mods, enable or disable local payloads, apply loadouts, and remove unwanted entries.
- Loader status: download and deploy EFMI Package, XXMI Libs Package, and XXMI Launcher, then verify core files, runtime files, folders, and manifests.
- Channel/account switching: supports official CN, Bilibili CN, global, and Google Play channel profiles with account snapshot capture and switching.
- Configuration panels: manage game path, launch arguments, forced DX11 mode, auto-start, close behavior, bandwidth limiting, and language.
- System tray mode: choose whether closing the window minimizes the launcher to the tray or exits the process.
- Localization: English fallback text is built into the UI, with a Simplified Chinese locale pack at `assets/locales/zh-CN.json`.

### Project Layout

```text
.
├── assets/                 # Fonts, images, and locale packs
├── external/imgui/         # Dear ImGui sources and Win32/DX11 backends
├── src/                    # Launcher source code
│   ├── main.cpp            # Win32 entry point, window, tray menu
│   ├── d3d11_context.*     # Direct3D 11 render context
│   ├── imgui_layer*        # UI pages for launch, config, mods, management, switch
│   ├── mods_service.*      # GameBanana, EFMI/XXMI, mod cache/install logic
│   └── switch_service.*    # Channel and account snapshot switching logic
├── EndLauncher.sln         # Visual Studio solution
├── EndLauncher.vcxproj     # Visual C++ project
└── LICENSE                 # GPL-3.0 license
```

### Requirements

- Windows 10 or newer.
- Visual Studio or a compatible MSVC toolchain. The project currently targets `PlatformToolset v145`.
- Windows 10 SDK.
- C++20 support.
- Direct3D 11 runtime.
- `nlohmann/json` headers. The source includes `<nlohmann/json.hpp>`; provide it through vcpkg or an include path available to the project.

### Build

With Visual Studio:

1. Open `EndLauncher.sln`.
2. Select `x64` and `Release` or `Debug`.
3. Make sure `nlohmann/json.hpp` is available to the compiler.
4. Build the solution.

With Developer PowerShell:

```powershell
msbuild .\EndLauncher.sln /p:Configuration=Release /p:Platform=x64
```

### Usage

1. Start `EndLauncher.exe`.
2. Open `CONFIG` and select `Endfield.exe`.
3. To use mods, open `MODS`, select the EFMI target directory, and install the loader chain.
4. Sync, search, and download mods from the workshop.
5. Open `MANAGEMENT` to enable or disable installed mods and apply the loadout.
6. To switch channels or account profiles, capture the current account snapshot in `SWITCH` before applying changes.
7. Return to `LAUNCH` and start the game.

### Configuration And Cache

- `endlauncher-config.ini`: launcher runtime settings such as game path, arguments, language, and close behavior.
- `endlauncher-layout.ini`: ImGui layout state.
- `mods-cache/`: GameBanana page cache, cover cache, downloaded archives, install markers, and EFMI/XXMI files.
- `%LOCALAPPDATA%/EndLauncher`: preferred storage for channel/account switch snapshots. If the environment path cannot be resolved, the launcher falls back to `switch-data/` in the workspace.

### Disclaimer

- EndLauncher is an unofficial project and is not affiliated with, authorized by, or endorsed by Hypergryph, GRYPHLINE, GameBanana, SpectrumQT, EFMI, XXMI, or any related game/tool authors.
- This project cannot guarantee the safety, compatibility, legality, or availability of mods, third-party loaders, or external downloads.
- Using mods, modifying the game directory, loading third-party runtime libraries, switching account data, or terminating game processes may cause data loss, game issues, account risk, or violations of applicable terms of service.
- Back up your game directory, configuration directories, and account-related data before applying channel/account switches, installing loaders, or applying mod loadouts.
- The project is provided under GPL-3.0 on an "as is" basis, without any express or implied warranty. Use it at your own risk.

### To-dos

- [ ] Improve the release workflow and separate source packages, runtime packages, and generated cache/build artifacts.
- [ ] Add fuller installation, upgrade, and troubleshooting documentation.
- [ ] Add more locale packs, including English and Traditional Chinese, and improve localization coverage.
- [ ] Add clearer rollback flows for mod install, enable/disable, removal, and loadout application.
- [ ] Add account snapshot validation, conflict warnings, and recovery guidance.
- [ ] Add unit or integration tests for cache parsing, download state, config saving, and switching logic.
- [ ] Add log export, error reporting, and diagnostics panels.
- [ ] Improve network behavior with timeouts, retries, throttling, and offline mode.
- [ ] Add code signing and clearer security prompts.
- [ ] Document third-party dependency versions and license attribution.

### License

This project is released under [GPL-3.0](LICENSE). Third-party dependencies and assets remain under their respective licenses.
