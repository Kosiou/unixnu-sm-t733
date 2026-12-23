# UniXNU-SM-T733

本仓库是 Kosiou 维护的 Samsung Galaxy Tab S7 FE Wi-Fi 移植工程入口。目标机型仅限 SM-T733（gts7fewifi、SM7325），目标系统为 iPadOS 17.7.11（iPad7,1、21H461）。这是开发中的实验项目。它需要自备系统、原厂固件和本机数据。

**2026-12-23 的实机基线为默认 76b 和可选 WPSS86。** WPSS87 在原开发树已构建，尚未实机验证。当前工程化分支为 `unixnu-sm-t733-integration`。默认分支暂保留上游快照。请从 [Linux 构建、调试与恢复](docs/WPSS.md) 开始。

```bash
git clone --branch unixnu-sm-t733-integration https://github.com/Kosiou/unixnu-sm-t733.git
cd unixnu-sm-t733
T733_INPUTS="$HOME/t733-inputs" scripts/build-wpss.sh
```

此命令只构建单内核候选镜像。它不会刷写设备。请勿用该镜像覆盖已安装的双入口 FAT。

## 硬件进展

| 功能 | 状态 | 已有证据和限制 |
| --- | --- | --- |
| 系统、CPU、内存 | 已实机启动 | 进入桌面，八核运行，调频和温度服务可用。日常稳定性仍需评估 |
| UFS、Data | 已实测 | 系统卷读取、持久化 Data、FUA 与同步。保留原有种子和身份 |
| GPU、显示 | 部分完成 | Metal 合成、DPU 扫描和部分 GPU 命令通过。转译兼容性、卡顿与功耗仍需优化 |
| 触摸、按键 | 已实测 | FT8203、HID 和实体键可操作。持续跟踪休眠唤醒后状态 |
| 电池与电源 | 部分完成 | 电量、插拔、ADC7 温度采样和有序返回有实机记录。充电控制和深度休眠未全面验证 |
| USB 与串口 | 部分完成 | CDC 日志、命令、UEFI 菜单和配对返回。常规 USB 外设功能未验收 |
| Wi-Fi | 部分完成 | WPSS64 两次关联并取得 IPv4。扫描和双向收发有实测。外网访问与长时间重连待验证 |
| 蓝牙 | 实验性 | SE7 和 HCI 标准命令有实测。系统配对及音频尚未接通 |
| 手写笔 | 实验性 | W9021 供电、引脚和 HID 已接入。真实笔压、悬停和抬笔未经完整实测 |
| 传感器 | 实验性 | ADSP、GLINK、SSC 服务发现与元数据读取有实测。尚未取得物理传感器采样 |
| 音频 | 实验性 | APR 与 AFE 已应答。WPSS86 读取配置失败，WPSS87 新路径待实测。播放和录音未实现 |

[逐版驱动证据](docs/DRIVERS.md) · [依赖与分支](docs/GITHUB_REPOSITORIES.md) · [构建及风险](docs/WPSS.md) · [工程变更](docs/ENGINEERING.md)

## 源码布局

| 位置 | 用途 |
| --- | --- |
| `board*.toml`、`configs/`、`dts/`、`package/` | 机型配置、板级服务、原始 ABI 与固定布局 |
| `drivers/`、`kits/` | 已有 Git 子模块及历史设备驱动 |
| `port/rebuild76/` | 机型专用无线、手写笔、电池、音频、传感器和恢复逻辑的维护位置 |
| `scripts/`、`tools/`、`port/` | 构建入口、USB 采集、部署保护和离线检查 |
| `patches/`、`support/` | 补丁选择、源版本与上游对照 |
| `build/`、`.cache/`、`port/work/` | 忽略的构建、输入链接和临时文件 |

传统 76b 工程资料保留在 [重建说明](docs/REBUILDING.md) 和 [原构建说明](docs/BUILDING.md) 中。相应固件和全盘部署步骤不适用于日常候选更新。

## 输入与许可

Apple 输入固定为 `iPad7,1 / j120ap / iPadOS 17.7.11 / 21H461`。原始 Apple 系统、Samsung 固件、密钥、Data 和设备备份由使用者自行取得，清单见 [proprietary-files.txt](proprietary-files.txt)。

仓库原有许可见 [LICENSE](LICENSE)，各模块保留自己的许可与版权声明。[来源记录](support/SOURCES.md) 列出对应上游和基线。NativeUsbDebug 的原作者保留所有权利，文件头与 NOTICE 记录直接来源及缺少明确上游许可的事实；设备仓库的 BSD 许可不适用于该导入部分。
