# 从公开源码构建与恢复 SM-T733

## 构建边界

默认命令从 GitHub 获取锁定源码，构建平台绑定内核、系统内核、驱动归档和菜单，生成单内核 FAT。外部目录只接收工具链、可校验的公开源码包和有权在本机使用的个人或专有输入。无需旧版 WPSS 工作树。固定 Data、与 GPU 插件版本配套的信任缓存及插件包属于部署基线，禁止在维护现有设备时自动替换。干净构建不包含重新生成整个 iPadOS 系统分区、UEFI 或恢复分区的过程。

## Linux 环境

使用 glibc Linux、Bash、Git、Python 3.12 或以上（含 venv、pip）、Clang/LLVM、LLD、Make、Ninja、CMake、tcsh、unifdef、dtc 套件、mtools、dosfstools、curl、patch、xz 和编译开发包。工具链依赖可由核心脚本的 `--print-packages` 列出。不要在含空格的目录编译。LLVM 首次编译需要另外预留磁盘空间。临时目录应能解包公开的第三方源码。

```bash
git clone https://github.com/Kosiou/unixnu-sm-t733.git
cd unixnu-sm-t733
export T733_INPUTS="$HOME/t733-inputs"
umask 077
mkdir -p "$T733_INPUTS"
git config core.hooksPath .githooks
```

若还没有匹配的 Linux 工具链，可在首次构建前执行以下步骤。宿主依赖需已安装。临时目录请放在空间充足的文件系统。

```bash
bash scripts/bootstrap-base.sh port/core
python3 port/core/scripts/linux/setup-toolchain.py --check
python3 port/core/scripts/linux/setup-toolchain.py "$T733_INPUTS/toolchain" --package-manager none --local-shims -j 3
```

已有同一版本工具链可以设置 `UNIXNU_TOOLCHAIN` 为它的安装前缀。不要把使用绝对路径生成的包装脚本搬到新前缀。构建入口自动准备隔离 Python 环境，依赖见 [requirements.txt](../port/requirements.txt)。

## 外部输入

以下路径均相对于 `T733_INPUTS`。不要把该目录放入仓库。输入应来自本人备份或合法取得的对应版本。不可使用另一台设备的身份、种子、配对文件或已个性化的镜像。

| 路径 | 准备方式 |
| --- | --- |
| `local.toml` | 恢复原 `[hardware]` 下的 `unique_chip_id`。保留原软件密钥与 UUID |
| `kernelcache.decompressed` | 由 21H461 的 iPad7,1、j120ap 恢复镜像提取并解压 |
| `policies/` | 从同一 OS 和 SystemOS 根镜像生成的 VerifiedRoot 策略，参见 [生成代码](../scripts/prepare-root-policies.py) |
| `data.dbr` | 与现有持久化 Data 配套的原始固定种子。不要用新种子代替 |
| `trust.bundle`、`system.addon` | 与当前系统匹配的本地信任缓存与 GPU 插件包。离线封装源码见 [插件](../port/rebuild76/plugin.py) 和 [封装](../port/rebuild76/addon.py) |
| `vendor/T733XXS9DYF1/` | 使用 [原厂提取清单](../proprietary-files.txt) 导入厂商固件，保留 vendor、apnhlos 子目录与校验清单 |
| `dtb`、`dtbo.img` | 同版 vendor_boot 中的设备树和完整 DTBO。脚本核对 PMK8350 再合成三套板型 |
| `radio/T733XXS9DYF1/` | WPSS 分段、元数据、板级数据与监管数据库，保留 firmware、etc 和本地 SHA256SUMS，见 [无线输入](../port/rebuild76/wifi/stock_inputs.py) |
| `radio/adsp/` | 选定的原厂 ADSP 分段与元数据，见 [分段约束](../port/rebuild76/sensors/adsp_image.py) |
| `radio/sensors/` | 原厂 vendor/etc/sensors 下的 hals.conf 与 config，见 [注册表读取](../port/rebuild76/sensors/sensor_board.py) |
| `local/usr/`、`archives/` | 可选的主机工具前缀和下载缓存。公开包及校验值见 [ath11k](../port/rebuild76/wifi/build-ath11k.py) 与 [桥接层](../port/rebuild76/wifi/build-bridge.py) |

## 构建与核对

```bash
T733_JOBS=4 scripts/build-wpss.sh
git status --short
git submodule status --recursive
```

入口在 [构建脚本](../scripts/build-wpss.sh)。已存在不匹配的依赖、未提交源码、缺少输入或同名板级目录都会使构建停止。使用新目录重新验证，保留有价值的失败日志。每版在本地以构建号和主仓库提交打标签，避免把老二进制归于新提交。

1. 核对主仓库、核心、SoC 和 UEFI 提交，递归核对设备及核心子模块。UEFI 用于读取板级内存表，构建完整固件须另行完整检出。
2. 应用 ARM64、SM7325、OS、设备四层清单。平台板选 86 项，系统板另含 7 项早期诊断，共 93 项。基准为 [21H461 清单](../support/patches-21H461.json)。
3. 从当前源码重新编译平台绑定内核，继而用系统板本次 XNU 生成的编译记录构建 Wi-Fi、笔、ADSP 和 ADC7 库，完成预链接、菜单和 FAT 封装。
4. 核对 `build/wpss87/logs/` 中的 inputs.json、resolution.json 和各阶段日志。实际补丁位于 `build/wpss87/gts7fewifi/ipados-17.7.11-21H461/gts7fewifi/tree/.cache/xnu-patch-selection.json`。同级工作目录下的 `payload/payload.img` 是 512 MiB 的单内核候选。返回密钥由每次构建私下生成，不能以镜像逐字节相同作为跨构建条件。

## 单内核配对和实机限制

当前源码只封装 WPSS87，使用默认 `xnu` 入口。菜单协议中的 `STOCK` 指向该入口。所有配对文件、密钥和镜像留在本机。此版封装和实机流程尚未验收，请勿直接部署。

* 在 `port/` 下加载 `source env.sh`，串口规则为 `71-t733-*.rules`。可通过 `t733-usb-status.py` 检查采集情况，原始日志仅保存在本机。
* 保留原始设备身份、密钥、Data 种子、配对站点地址、`private/return-keys/` 和一次性操作记录。私有目录权限为 0700，文件权限为 0600。`private/pairing.json` 中 `installed_fat` 用于核对预期的现装区域，当前版本键用于独立核对候选镜像。缺少可信记录时停止，不得从待写设备自动采信。
* [单内核封装](../port/rebuild76/wifi/mainline.py) 使用本次构建的内核、组件记录和 WLAN 设备树，生成私有 `mainline.img`。它排除安装和 Data 重置入口。[一次性包](../port/rebuild76/wifi/auto-kit.py) 要求当前提交、干净工作树、设备配对与离线回读一致。
* 更新仅限 userdata 偏移 8948 MiB 的 512 MiB FAT 区域。禁止改写 BOOT、RECOVERY、持久化 Data 或分区表。写入异常时停止在 TWRP，不自动回写旧镜像或重启。不要重放已开始的任务。
