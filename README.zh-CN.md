# Aoko Client

[![Release](https://img.shields.io/github/v/release/naczo5/aoko-client?style=flat-square&color=ffbf91&labelColor=211931)](https://github.com/naczo5/aoko-client/releases/latest)
[![Minecraft](https://img.shields.io/badge/Minecraft-1.8.9%20%26%2026.1%E2%80%9326.4.1-ffbf91?style=flat-square&labelColor=211931)](https://naczo5.github.io/aoko-client/getting-started/#compatibility)
[![Downloads](https://img.shields.io/github/downloads/naczo5/aoko-client/total?style=flat-square&color=ffbf91&labelColor=211931)](https://github.com/naczo5/aoko-client/releases)
[![Stars](https://img.shields.io/github/stars/naczo5/aoko-client?style=flat-square&color=ffbf91&labelColor=211931&logo=github)](https://github.com/naczo5/aoko-client/stargazers)
[![License](https://img.shields.io/github/license/naczo5/aoko-client?style=flat-square&color=ffbf91&labelColor=211931)](https://github.com/naczo5/aoko-client/blob/main/LICENSE)

[English](README.md) | **简体中文**

[下载 Aoko](https://github.com/naczo5/aoko-client/releases) · [文档](https://naczo5.github.io/aoko-client/getting-started/) · [加入 Aoko Discord](https://discord.gg/tHyupG5GQm)

Aoko 是一款免费开源的 Minecraft 注入式辅助客户端，支持 Windows 与 Linux。

## 展示

![展示模块设置、搜索与自定义功能的 Aoko 桌面 GUI](website/public/screenshots/gui.gif)

[展示视频（已过时）](https://www.youtube.com/watch?v=eR7QKAWw8D4)

## 当前状态

- 支持版本：**26.4.1**、**26.3**、**26.2**、**26.1** 与 **1.8.9**。
- 主要测试环境：**[OneClient](https://github.com/Polyfrost/OneLauncher)**
- 其他可能可用但未经官方测试的客户端：
  **Lunar Client**、**Badlion**、**Feather**、**Prism** 以及 **原版**（1.8.9 使用 Forge 或 OptiFine，现代版本使用 Fabric）。

## 安全与杀毒软件提示

点击 **Connect** 后，Aoko 会向 Minecraft 进程加载原生库以读取游戏状态并绘制 HUD。Aoko 还会监听快捷键，启用的模块可以模拟鼠标点击和键盘输入。

进程注入和输入监听可能触发杀毒软件警报（包括误报）。[查看 Aoko 的工作方式及所处理的数据](docs/client-security.md)。

**账号隐私。** 账号管理器支持浏览器 Cookie 导出文件与 Microsoft 刷新令牌。已保存的访问令牌和刷新令牌会以**未加密**形式存储在 `accounts.json` 中，请妥善保管该文件与导出的 Cookie。

## 模块

- **Combat** — AutoClicker, Right Click, Aim Assist, Triggerbot, Auto Rod, Throwpot, AutoHeal, Hit Delay Fix, Jump Reset
- **Render** — Nametags, Nick Hider, Fight Status, Chest ESP, Block ESP, BedPlates, Fireball Warning, Closest Player, Radar, Player ESP, Pointers, Fullbright, Freecam, Base Finder, Mascots, Trajectories, TNT Timer, Hit Particles, Jump Circles, Break Progress, HUD Editor, AntiDebuff
- **Utility** — SpeedBridge, Sprint, GTB Helper, Pixel Party Assist, Chest Stealer, Refill, AutoTool, Block In, Clutch, Panic
- **Risky** — Backtrack, Reach, Velocity

[模块指南](https://naczo5.github.io/aoko-client/)。

## 游戏内效果

![游戏内 HUD](website/public/screenshots/gameplay.jpg)

## 环境要求

- Windows 10/11 x64 或 [Linux x86_64](docs/linux.md)
- 上述任意环境下的 Minecraft，不限制特定启动器。
- Rust 1.100.0（由 `rust-toolchain.toml` 锁定）与 Node 22 + npm（仅构建需要）
- MinGW-w64 + JDK 17 头文件（仅构建原生桥接库需要）

## 快速开始

1. 从 [GitHub Releases](https://github.com/naczo5/aoko-client/releases) 下载 Windows x64 或 Linux x86_64 压缩包并完整解压。
2. 启动 Minecraft，然后从解压目录运行 `Aoko.exe`（Windows）或 `./Aoko`（Linux）。
3. 点击 **Connect**，如有提示则选择你的游戏窗口。

_请在进入服务器或存档后再连接，以确保各模块正常初始化。_

## 使用 Scoop 安装与更新

安装 [Scoop](https://scoop.sh/) 后，添加 bucket 并安装 Windows 稳定版：

```powershell
scoop bucket add aoko https://github.com/naczo5/aoko-client
scoop install aoko
```

更新前请先关闭 Aoko，然后运行：

```powershell
scoop update aoko
```

如需卸载，运行 `scoop uninstall aoko`。Scoop 仅更新程序文件，配置文件保留在 `%AppData%\Aoko`。

## 构建

### Windows（完整打包 + 原生桥接库）

```powershell
npm --prefix ui ci
node scripts/build-release.mjs --out dist/Aoko --zip dist/Aoko.zip
```

### Linux（`x86_64`）

```sh
npm --prefix ui ci
scripts/package-linux.sh
```

热重载开发（`npm --prefix ui run dev` + `cargo run -p aoko-tauri`）、单独构建桥接库脚本以及测试命令请参见 [AGENTS.md](AGENTS.md#build-commands)。

## 贡献

欢迎提交用于修复 bug 或添加新模块的 Pull Request。

- 反馈问题时，请先清除个人信息和令牌，仅分享 `logs` 中的相关日志行，切勿附带 `accounts.json`。

## 支持

[Ko-fi](https://ko-fi.com/naczo5) · ETH `0x04166c3bec4e2e28799AdFa0b336b0159d90c699`

## 第三方资源

- Manrope 字体（`McInjector/assets/Manrope-Medium.ttf`），采用 SIL Open Font License 1.1 许可。许可文本随附于 `McInjector/assets/Manrope-OFL.md`。两个文件与桥接 DLL 一起分发并按字体名加载，`scripts/package-windows.mjs` 会将它们复制到每个发行包中。
