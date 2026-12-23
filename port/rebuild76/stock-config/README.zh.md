# SM-T733 原厂音频、蓝牙和传感器配置

使用 `--sensors-only` 仅核对 vendor 的传感器启动文件、注册表配置名称、
协议定义和原厂服务中的固定依赖标志。具体文件范围见 [筛选表](sensor_fields.py)。
不挂载分区，不加载设备端程序，不读取持久化文件、标识或校准。
主机上只保留布尔值、计数及预先限定的出厂文件名。

[recovery_config.py](recovery_config.py) 用配对恢复环境的 ADB 和主机 libext2fs 提取配置摘要。
运行前应已核对设备处于 TWRP 主界面。主机须安装 C 编译器、libext2fs 及其头文件。

```bash
source env.sh
export UNIXNU_RECORD_HASHES=0
umask 077
python3 -B rebuild76/stock-config/recovery_config.py
```

- 只读 T733XXS9DYF1 的 vendor 和 odm 两个逻辑分区。用 sysfs 核对映射名称、原始 super 设备和大小。
  每次获取块时确认恢复环境的启动编号、USB 设备号和映射。前后再核对配对、端口与本次启动。
  分区尺寸依据 `logs/wpss48-recovery-sensors.log`。不会挂载、推送文件或打开其他分区。
- [FactoryFs.c](FactoryFs.c) 在主机编译为临时库。按需读取 4096 字节对齐的块。
  主机内存缓存按卷最多 16 MiB，不保存原始块或 XML。仅支持状态正常且无需日志回放的 ext 文件系统。
  不跟随符号链接。仅打开 [fields.py](fields.py) 选中的配置文件和蓝牙实现，单个上限 1 MiB。
  对固件、内核模块和服务清单只记录白名单内的目录项名称，listed 也可能是链接。
- ALSA mixer 仅提取 QUAT TDM 的采样率、声道、位宽、槽数、格式，以及左右功放的 ASP 槽位。
  控件名及枚举见相邻 Samsung SM7325 内核 `8d025943bccd` 的
  `techpack/audio/asoc/lahaina.c` 第 778、4872、4984、5074、5107、5119 行和
  `sound/soc/codecs/cs35l45.c` 第 971 至 982 行。各路径独立列出，0 为根节点默认值。
  仅在一个节点中三项齐全且一致时给出推算时钟。未展开嵌套路径引用，未确认运行时选择。
- 蓝牙按配置的非注释行以及原厂 HAL 的只读非执行加载段分别记录固定字串的有无。
  只解析 ARM 与 AArch64 的小端 ELF，范围限于蓝牙 1.0、1.1 实现和服务、libbt-vendor。
  结果区分 /dev/ttyHS0 和带格式占位符的设备名，另列 /dev/btpower、WCN6750、UART、
  msbtfw 与 CRTSCTS。字符串不能说明是否执行到了对应分支，编译成位掩码的流控设置
  也可能完全不含 CRTSCTS 字符串。缺少匹配段和不支持的文件单列为 skipped。
- Linux 7.0.14 的 drivers/bluetooth/btqca.c 第 795、826 至 862 行按 ROM 版本生成
  WCN6750 的 msbtfw 两位十六进制版本名，优先 mbn，找不到再使用 tlv。
  只核对 firmware、firmware/bluetooth 和 firmware/qca 目录的相应名称。
  尚未证明三星 HAL 采用同样的路径或加载顺序。不会保存二进制文件、任意字符串或固件。
  不取地址文件、NVM、校准、设备唯一标识或网络资料，不进行播放、录音、总线访问或 HCI 交互。

现有 WPSS 启动、返回及部署流程均不依赖本工具。参考
[音频板级核对](../audio/README.zh.md) 和 [蓝牙板级核对](../bluetooth/README.zh.md)。

## 2026-12-23 QTI 蓝牙接口来源

`--transport-only` 只查 vendor 的 lib/hw、lib64/hw 和 bin/hw 中已经确认存在的三个
QTI 蓝牙 1.0 实现和服务。按只读且不可执行的 ELF 加载段统计固定属性名、厂商接口、
流控标记和四种十进制波特率文本是否出现。不会解析标记后的参数，也不会解引用文件名、
调用库或查询这些属性。匹配只能说明包含字串，未匹配不能排除程序合成字符串、
运行时配置、整数常量或其他路径。沿用原来的设备、分区和会话核对。

## SSC 元数据定义和启动条件

用 --sensor-protocol 只核对 vendor 的六份协议、两份初始化声明和 sns_reg_config。
[固定字段表](sensor_protocol.py) 只输出指定消息的字段类型、序号、枚举值，
以及原厂启动文件中操作的先后顺序与预设路径类别。不返回原文、属性值或参数。
不读取可执行文件或配置中引用的文件。初始化命令只作静态分类，不执行任何一条。

## 双功放路径

用 --audio-routes 只核对 [固定表](audio_routes.py) 中的六份 vendor/etc XML。
混音器路径按引用顺序解析，最多 16 层，每个起点最多访问 256 个节点。相互冲突的
值不会作为已知参数返回。路径 0 是全局默认值，在各条路径中不另作合并。只输出
选定的 TDM、DSP 与功放开关、来源、槽位，及有明确路由提示的方向。平台部分按同一
条目的标签分类，策略部分只认主模块中指向扬声器的 PCM 输出。均不展开外部文件。
音频 HAL 策略允许的格式不等于 TDM 硬件的实际格式。

控件依据为原厂内核 8d025943bccd 的 sound/soc/codecs/cs35l45.c 第 507 至 540、
736 至 742、963 至 1009 行和 techpack/audio/asoc/lahaina.c 的 QUAT TDM 控件。
没有读取增益、保护系数或校准文件，没有加载固件或调用控制命令。
