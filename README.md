# 🛡️👁️ VIGIL — ARTEX 口袋值守终端 for CardputerZero

> 🚨 **AI 打工人半夜掀桌？别慌，把审批按钮揣进兜里！** 📟✨
>
> VIGIL 把 **M5Stack CardputerZero** 变成口袋里的 ARTEX 风控指挥官：**批准 / 拒绝高危操作、盯实时活动、翻 Findings、刷覆盖率雷达** —— 320×170 像素，一机在手，全局我有。🕹️

<p align="center"><img src="assets/vigil.png" width="180" alt="VIGIL icon"></p>

<p align="center">
  <img alt="License: MIT" src="https://img.shields.io/badge/License-MIT-yellow.svg">
  <img alt="Platform: CardputerZero" src="https://img.shields.io/badge/Platform-CardputerZero-6C5CE7">
  <img alt="Arch: arm64" src="https://img.shields.io/badge/Arch-aarch64-blue">
  <img alt="UI: LVGL 9.5 320x170" src="https://img.shields.io/badge/UI-LVGL%209.5%20320%C3%97170-00B894">
  <img alt="Package: .deb" src="https://img.shields.io/badge/Package-APPLaunch%20.deb-orange">
  <a href="https://github.com/sipjjeo/vigil-cardputerzero/releases/latest"><img alt="Release" src="https://img.shields.io/github/v/release/sipjjeo/vigil-cardputerzero?color=F87171"></a>
</p>

---

## 🎬 先看片！

📹 **真机演示视频**：[▶ VIGIL-CZ.mp4](https://github.com/sipjjeo/vigil-cardputerzero/releases/download/v1.0.0/VIGIL-CZ.mp4)

## 🖼️ 截图（真机 320×170 纯像素）

| 🏠 HOME | 📋 TASKS |
|---|---|
| ![home](assets/screenshots/01-home.png) | ![tasks](assets/screenshots/02-tasks.png) |
| ✅ APPROVALS | 📡 RADAR |
| ![approvals](assets/screenshots/03-approvals.png) | ![radar](assets/screenshots/05-radar.png) |

## 🤔 这玩意儿到底是干啥的？

VIGIL 是 **ARTEX**（跑在 Linux 主机上的 AI Agent 后台）的 **路由 B 口袋客户端**：

- 🧠 ARTEX 继续在主机上跑，重活累活归它；
- 📟 CardputerZero 只干最要命的那件事 —— **把"允许 / 拒绝"的按钮怼到你手边**；
- 🚇 地铁上、饭桌上、马桶上（嘘），AI 要动你的服务器？先过我这 320×170 这一关！😎

## ✨ 功能亮点

- ✅ **APPROVALS 审批流** —— 待处理列表上下翻，`Enter` 允许、`Backspace` 拒绝；`A` 连按两次（1.6 秒内）直接**始终允许**，手滑党慎用！⚠️
- 📋 **TASKS 任务列表** —— 浏览任务、进任务详情看实时活动 Feed；`P` 暂停/继续、`T` Turbo 加速、`E` 延长 10 分钟，一键拿捏。
- 📡 **RADAR 覆盖率雷达** —— 目标姿态 + 覆盖率一屏尽收；`R` 刷新覆盖率。雷达不转？再按一下！📶
- 🔍 **FINDINGS 发现列表** —— 每条 Findings 都能请求复测（`R`），详情页 3 个标签：Live Feed / Findings / Control。
- 🔐 **登录 & 会话** —— 支持自签证书；Host / User / Password / Token 全走 `~/.config/vigil/config`（chmod 600），Token 存在本地不上云。401 自动踢回登录页，绝不含糊。
- 🎮 **演示模式** —— `host=demo`（或 `VIGIL_HOST=demo`）离线畅玩全部界面，断网也能装逼。😏
- ⌨️ **CardputerZero 内置键盘深度适配** —— TCA8418 的 **SYM 符号层**直接读取官方 keymap；`F/X/Z/C` 当方向键用（登录输入时仍老老实实打字母 `f/x/z/c`）；`Aa` = Shift；Fn 层产生的 Delete / KP-Enter / PgUp / PgDn / End 全接住；长按 Esc 才退出，短按只退一级。
- 🖥️ **320×170 LVGL 9.5 GUI** —— 7 屏界面（HOME / TASKS / DETAIL×3 / APPROVALS / FINDINGS / RADAR / SETTINGS / LOGIN），中文 CJK 子集字体不糊不方。

## ⌨️ 按键速查（内置键盘）

| 按键 | 作用 |
|---|---|
| `1`–`6` | 切屏：Home / Tasks / Approvals / Findings / Radar / Settings |
| `F` / `X` | 上 / 下（选择、滚动） |
| `Z` / `C` | 首页等主界面左右切屏；Detail 里切 1/2/3 标签 |
| `Enter` | 进入 / 允许 / 确认 |
| `Backspace` | 拒绝（Approvals）/ 删除字符（登录） |
| `A` ×2 | 始终允许（1.6 s 内二次确认） |
| `R` | 刷新当前视图；Findings 页 = 请求复测 |
| `P` / `T` / `E` | 暂停继续 / Turbo / 延长 +10 分钟（Detail 的 Live / Control 标签） |
| `Tab` | 登录页切换字段；`Esc` 短按退一级，**长按 ≥0.7 s 退出回 APPLaunch** |
| `SYM` + 键 | 符号层：`!@#$%^&*()`、`+-/\{}[]`、`;:'",.?<>`、`_=|@#&*` 等原样输入 ✨ |
| `Aa` | Shift（联想 CapsLock，兼容大小写） |

> 🔍 Fn 层的方向/删除/翻页键也能识别，官方键位表有更新？VIGIL 启动时**自动读取**
> `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`，内置 32 项兜底表，删了文件也不怕。

## 📦 安装（真机 CardputerZero）

1. 去 [Releases](https://github.com/sipjjeo/vigil-cardputerzero/releases/latest) 下载最新的 `vigil_1.0.0-1_arm64.deb`
2. 用 scp 推上设备并安装：

```bash
scp vigil_1.0.0-1_arm64.deb daxiong@<cardputer-ip>:/tmp/
ssh daxiong@<cardputer-ip> "sudo dpkg -i /tmp/vigil_1.0.0-1_arm64.deb"
```

3. 在 **APPLaunch** 里找到 **VIGIL** 图标（那个长着大眼睛的盾牌 🛡️）点开即可。
   首次启动会引导你填 ARTEX 地址、账号、密码；也可以用 `host=demo` 先逛一圈。
   `postinst` 会尽力重启桌面用户的 APPLaunch 会话，新图标立刻可见。

也已在 **CardputerZero Application Store** 提交审核：[CardputerZero/packages#1719](https://github.com/CardputerZero/packages/pull/1719) 🛒

## 🛠️ 从源码构建

```bash
git clone --recursive https://github.com/sipjjeo/vigil-cardputerzero.git
cd vigil-cardputerzero

# 1) 依赖：mbedTLS 静态库（host x86_64 + 设备 aarch64）
tools/build_mbedtls.sh

# 2) 构建（需要 gcc 与 aarch64-linux-gnu-gcc）
make -j2 host      # 桌面仿真：build/vigil-host
make -j2 device    # 真机 AArch64：build/vigil

# 3) 打 .deb（含 wrapper / icon / 默认配置 / postinst）
tools/build_package.sh
# → build/applauncher-packages/vigil_1.0.0-1_arm64.deb
```

依赖版本：**LVGL v9.5.0**、**Mbed TLS 3.6.2**（均为 git submodule）。
改了中文文案或按键提示？跑一次 `tools/gen_fonts.sh` 重新生成 CJK 子集字体（需要 `lv_font_conv`，`cd tools && npm i`）。

真机冒烟：

```bash
sh tools/shot.sh home --demo      # 桌面仿真渲染一帧 → shots/home.png（需 python3 + Pillow）
```

## 🗂️ 仓库结构

```
src/             C 源码（LVGL UI / 网络 / TCA8418 键盘 / CJK 字体子集）
assets/          应用图标 + 4 张 320×170 商店截图
tools/           打包 / 字体 / mock ARTEX 服务 / 图标 & mbedTLS 构建脚本
docs/README.md   随 .deb 安装的用户文档
app-builder.json AppBuilder / Store 元数据（含权限、分享码 VIGL、多语言）
PUBLISH.md       发布记录（PR、CI、视频、校验和）
third_party/     lvgl、mbedtls 两个 submodule
```

## 🔌 对接的 ARTEX API

- `POST auth/login` · `GET auth/status` · `GET health`
- `GET tasks` · `GET tasks/{id}/coverage` · `POST tasks/{id}/control` · `PATCH tasks/{id}` · `POST tasks/{id}/extend`
- `GET intercept/pending` · `POST intercept/pending/{id}/decide` · `POST intercept/pending/{id}/always-allow`
- `GET exploration/activity?task=&since=` · `GET exploration/findings?task=&limit=` · `GET exploration/findings/stats` · `POST exploration/findings/{id}/retests`
- `GET target-gate/posture` · `POST chat?task=`

## ⚠️ 不做什么（路由 B 的边界）

报告、流量查看器、Workspace 文件、LLM/Skill/模型配置、数据源批量导入…… 这些重家伙继续留在 ARTEX 桌面 Web UI 上。VIGIL 不抢它们的活，只做"兜里的那一下"。🙅‍♂️

## 📜 License

[MIT](LICENSE) © 2026 Michael Wxh (sipjjeo) · 用 ❤️ 和 320×170 像素打造
