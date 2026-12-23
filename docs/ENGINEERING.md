# 2026-12-23 工程迁移记录

## 仓库边界

```mermaid
graph TD
    D[Kosiou/unixnu-sm-t733] -->|support/UniXNU.rev| C[Kosiou/unixnu-core]
    D -->|feeds.toml + unixnu.lock| S[Kosiou/unixnu-sm7325-common]
    D -->|support/Mu-Silicium.rev| U[Kosiou/unixnu-mu-silicium]
    D -->|gitlink + components.toml| M[14 个设备子模块]
    C --> K[20 个核心子模块]
    U --> F[UEFI 递归子模块]
    D --> B[port/rebuild76 机型源码]
```

日常提交从设备仓库开始。通用框架、SM7325 公共适配和固件分别由上图对应依赖维护。变更独立模块时先在该模块提交推送，再同时更新父仓库的 gitlink、组件表和清单。未修改依赖保留上游地址。Kosiou 仓库使用 origin，RigoLigoRLC 原作者仓库使用 upstream。日常开发分支为 `unixnu-sm-t733-integration`，验证完成前不改变默认分支。

[版本清单](../support/repositories.json) 中 `adaptation_commit` 对应适配仓库版本。设备仓库本身以当前 HEAD 为准。SM7325 同时锁在 [feeds.toml](../feeds.toml) 和 [unixnu.lock](../unixnu.lock)。组件选择以 [components.toml](../components.toml) 和 Git 树为准。历史分支及 76b 资料用于追溯。核心和 Adreno 适配起点与原默认分支历史分叉，切勿强推覆盖默认分支。

## 本次变更

* 保留设备仓库、驱动仓库的原有公开历史。修改过的 Adreno6xx、NativeGeniI2c、NativeMobileDisplay、NativeQcomSpmi 和 NativeUfs 已改为 Kosiou Fork。设备专属增量在主仓库维护。
* 系统板按顺序选择 SystemOS、Data 就绪后启用交换、WLAN 发现等补丁。新增补丁时同时更新所选 series 和对应清单。当前系统核对 93 项，平台核对不含 early-entry.list 的 86 项。
* CDC 增量仅记录行位置和自研插入内容，先核对原始 Git 对象再生成私有构建副本。原文件的 [NOTICE](../drivers/NativeUsbDebug/NOTICE) 继续有效。Linux、FreeBSD、Scion 仅在本地取用锁定版本，保留其许可。
* 运行时私有配置、配对摘要、一次性状态、串口原始数据和发布包均不得提交。已经安装的版本以本机可信记录为准，禁止只凭公开版本号部署。

## 审计与发布

```bash
git config core.hooksPath .githooks
git submodule status --recursive
python3 -B scripts/verify-dependencies.py
python3 -B scripts/check-public.py --range origin/unixnu-sm-t733-integration..HEAD
```

远端核验按精确提交获取 Git 树和子模块配置，包含完整 UEFI 依赖图。它不能证明所有二进制依赖有再分发许可，也不能替代编译。大型固件仓库可先用 `--uefi-only` 单独核查。普通 WPSS 构建只获取 UEFI 板型内存表。完整固件另在空目录按 [固定版本](../support/Mu-Silicium.rev) 递归检出。完整固件操作不属于日常 FAT 更新。

提交前检查覆盖暂存内容。推送前还要用本次起点至 HEAD 的范围检查中间提交，并人工复核新增文件、授权、设备指纹和日志。禁止提交 Apple 系统文件、厂商固件、身份、口令、密钥、返回令牌、配对文件和镜像。公开分支没有配对记录，不具备对特定设备直接执行更新的条件。

## 当前验收范围与路线

原工程的 WPSS87 单内核构建和上一个 WPSS86 实机结果分别记录。独立重建、双入口核对及实机结果分开验收。下一步依次核对 AFE 参数写入及回读、SSC 物理传感器、蓝牙系统接入、手写笔真实输入与电源管理。每次实机验证保留默认 76b 和恢复链路。
