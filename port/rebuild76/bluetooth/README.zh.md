# SM-T733 的 WCN6750 蓝牙

## 已查到的接线

[bt_board.py](bt_board.py) 读取本机 T733XXS9DYF1 的三份原厂叠加树，按 phandle 核对
引脚、时钟、供电和无线节点。2026-12-23，三份的相关配置一致，输出在 `logs/t733-bluetooth-board.json`。
工具不打开主机的 USB 串口或板内 UART，不改变复位、时钟或供电。

- 四线高速串口候选是 `hsuart0`，对应 `qupv3_se7_4uart`，基址 0x99c000，长 0x4000。
  四个信号 CTS、RTS、TX、RX 对应 GPIO28、29、30、31。active 和 sleep 都用 qup07，
  default 和 shutdown 用 GPIO。三路 GCC 时钟 ID 为 82、102、103。
- 中断为 SPI 608，INTID 640。RX 同时用作 GPIO31 唤醒，驱动配置的唤醒字节为 0xfd。
  原厂内核按 hsuart 别名分配 ttyHS 端口。控制台 serial0 位于 0x994000。
  这些节点尚未证明蓝牙 HAL 已绑定 ttyHS0，也不能确定运行波特率。
- 蓝牙控制节点为 `/soc/bt_wcn6750`，BT_EN 对应 GPIO85，SW_CTRL 对应 GPIO86，
  WL_EN 对应 GPIO84。默认状态将 GPIO85 配置为低电平并下拉。Android 驱动依据
  WL_EN 判断是否需要额外等候放电。未在 iPadOS 上切换引脚。
- 三路资源同时由 Wi-Fi 引用。不能在无线工作期间单独套用安卓的蓝牙启停流程。
  下表是设备树的静态请求范围，没有读取或修改当前硬件电压。

| RPMh 资源 | 蓝牙消费者 | 同一资源的 Wi-Fi 消费者 | 范围（mV） |
| --- | --- | --- | --- |
| smpb7 | aon、dig、rfacmn、rfa-0p8 | vdd-cx-mx | 824 至 1120 |
| smpb1 | rfa1 | vdd-1.8-xo | 1872 至 2040 |
| smpb8 | rfa2 | vdd-1.3-rfa | 1256 至 1500 |
| ldob19 | io | 未在该无线节点发现 | 1800 至 2000 |
| smpc1 | ipa-2p2 | 未在该无线节点发现 | 2200 至 2210 |
| ldoc11 | asd | 未在该无线节点发现 | 2800 至 3544 |

## 系统日志

[process_history.py](../maintenance/process_history.py) 仅输出指定系统服务的统计，按 PID 和名称核对退出码，
分开计算进程退出与执行新程序后回收的旧对象。时间取主机串口收到该条完整消息的时刻，包含日志缓冲。
WPSS39 至 WPSS48 的 `bluetoothd` 启动中位间隔约 10 秒，见 `logs/wpss39-48-service-history.json`。
WPSS48 的 604068 字节快照有 320 次启动，320 次进程退出的状态和信号都为零。
其中一个 PID 的退出记录之后还有异常行。内核的退出日志写于 `proc_prepareexit`，
不能把零状态解释为每次启动都成功，也不能据此判为 USB 串口重连。

## 21H461 的蓝牙服务启动条件

2026-12-23，只读分析原厂系统镜像中的 `usr/sbin/bluetoothd` 和
`System/Library/LaunchDaemons/com.apple.bluetoothd.plist`。
启动配置为 `RunAtLoad=true`、`KeepAlive.SuccessfulExit=false`，声明了 14 个 Mach 服务。
十秒间隔无法单独确认再次启动的请求方。下面地址是该版本 ARM64 文件中的虚拟地址。

| 位置 | 静态行为 |
| --- | --- |
| 0x10009992c 至 0x10009a6d8（不含） | 主函数。0x100099c10 和 0x100099c20 依次尝试按名称查找 marconi-bt 和 bluetooth。还有环境变量及偏好等分支 |
| 0x10009abc0 至 0x10009aecc（不含） | 注册表查询。允许读取时用 IOServiceNameMatching 和 IOServiceGetMatchingService 取得服务，随后在 IODeviceTree 平面查找 local-mac-address，读取 6 字节 |
| 0x100099d44 至 0x100099d4c | 间接调用的返回值可令程序跳过下面两项检查，当前尚未确认这一分支在实机上的走向 |
| 0x100099d88 | 地址六字节全零时转到 0x10009a350，调用 0x100669ce0 生成地址无效的诊断 |
| 0x100099d8c 至 0x100099e00 | 先查 /dev/cu.bluetooth 和 /dev/uart.bluetooth 的存在性，然后按名称查找 marconi-bt 和 bluetooth。都找不到则转到 0x10009a65c，调用 0x100669c4c 生成串口缺失的诊断 |
| 0x10009a358 至 0x10009a374 | 上述两个失败分支汇合，调用 errx，退出码为 0。另一条路径可到 0x10009a324 的 CFRunLoopRun |

在内存中解析 WPSS47、48、49 的两个入口，共六份实际打包的 ADT。首项均有 24 个节点，
第二项均有 25 个节点。均无上述两个蓝牙节点。第二项仅 wlan 具有本地地址属性。
统计见 `logs/t733-bluetooth-21H461.json`，不含地址值。ADT 无法证明运行时没有动态发布的服务或设备节点。
这两种退出路径和已见零状态相符，尚无运行时诊断确定实际分支。不能用虚构地址或空设备占位。

上述函数边界按 LC_FUNCTION_STARTS 确认。分析记录和反汇编仅保存在本地。

## 实机核对范围

[recovery_uart.py](recovery_uart.py) 复用 [配对恢复环境核对代码](../sensors/recovery_dt.py)。
先比较 4 个节点中的 43 个属性，限定同一台平板、引导版本、恢复版本、USB 端口、设备号和本次启动。
通过 sysfs 的字符设备号、实际指向、驱动及节点核实 ttyHS0 是否由 msm_geni_serial 绑定至 SE7。
另行检查 btpower 字符设备及 bt_power 平台驱动。只做 stat 和读取 sysfs，不打开字符设备。
即使这些条件全部成立也仅能说明恢复环境已注册，仍需确认原厂 HAL 的实际选择。
截至 2026-12-23 04:22，已确认三份板级树的字段值相同，实机核对待回到 TWRP。

后续需通过原厂蓝牙配置确认传输、固件和流控，
与现有 Wi-Fi 所有者协调复位和共享电源，再处理 HCI 与系统接口。
不得从调试串口的收发成功推断板内蓝牙串口可用。

## 2026-12-23 同机型 ACPI 和原厂内核

[离线核对](uart_evidence.py) 使用原厂 boot.img 内的内核配置、三份原厂叠加树和
Aloha `9e6cb5f1249d` 的 `Platforms/KodiakPkg/Device/samsung-gts7fewifi/ACPI/DSDT.aml`。
本地解码为 `work/pen-refs/t733-aloha.dsl`。UAR8（12790 行）明确描述
QUP 0 SE 7 四线蓝牙，寄存器 0x99c000、长度 0x4000、中断 640、唤醒 GPIO31。
BTH0（21295 行）的 UART 资源为 115200、8N1、硬件流控，控制脚 GPIO85。
同机型 ACPI 将 GPIO31 配成下降沿，安卓原厂树为高电平，不能据此配置唤醒。

原厂内核有 `CONFIG_MSM_BT_POWER=m`、`CONFIG_MSM_GENI_SE=y`、
`CONFIG_SERIAL_MSM_GENI_HALF_SAMPLING=y`，未选 `CONFIG_BT_HCIUART`。
在相邻内核的 `drivers/tty/serial/msm_geni_serial.c` 第 2789 至 2828 行，
串口使用 16 倍采样。所选 `drivers/platform/msm/msm-geni-se.c` 第 1115、1178 行
按运行时可用时钟匹配。`drivers/clk/qcom/gcc-yupik.c` 第 909 行的 SE7 使用
第 767 行 SE2 频率表。静态表可用 7372800 Hz 除 4 再除 16 得到 115200。
同 SoC 的另一个机型在 Linux 7.0.14 `sm7325-nothing-spacewar.dts` 第 1371 行
也用 UART7，但其 3200000 波特在这份静态表中没有精确分频值。仍需核实动态
频率表与原厂 HAL。见 `logs/t733-bluetooth-{factory-config.log,uart.json}`。

Linux 7.0.14 `drivers/bluetooth/hci_qca.c` 第 1805、1965、2087 行在供电后
切换 BT_EN，读取版本再切工作速率。工作速率切换时控制流控（第 1481 行）。
`btqca.c` 第 795、826、856、926 行按控制器 ROM 区分 WCN6750 的补丁和配置。
本机三星驱动 `drivers/bluetooth/btpower.c` 第 411 至 562 行还根据 WL_EN
决定是否延长放电时间。暂不选择固件、不写控制引脚、不发送 UART 数据。

## 第二入口的只读观察

仅 `t733-bt-info=1` 时，由无线线程在申请电源前、进入扫描服务、确认清理后
分别提交阶段 0、1、2 的快照。启动中止或系统已关机时可能缺失部分阶段。
任何观察结果均不授予设备访问或重启权限。

- [引脚读取](T733BtPins.inc) 使用现有 TLMM 锁。位置 0 至 6 依次代表
  CTS、RTS、TX、RX、WL_EN、BT_EN、SW_CTRL。mux 每脚占 4 位，其余字段每脚占 1 位。
  不读四根串口数据和流控线的电平。后三脚仅在 GPIO 模式、无中断使能和注册者、
  两次读数相符时才有 valid 位。GPIO84、85 可复用为 USB PHY 信号。
  high 为输入电平，latch 仅表示输出使能脚的命令锁存。changed 表示采样期间变化。
- [时钟读取](T733BtVotes.inc) 只复用现有 GCC 映射中 0x52008 的位 6、7、17，
  依次报告 WRAP0 主 AHB、从 AHB 和 SE7 的 AP 请求。负一表示映射不可用，
  负二表示前后不一致。请求位不能证明实际时钟在运行。
- 未映射 SE7，不访问 UART FIFO 或中断控制器，不更改引脚、模式、时钟或供电。
  WPSS50、51 的 WRAP0 两路 AHB 请求为 1，SE7 请求为 0。WL_EN 和 SW_CTRL 在无线运行时为高，
  BT_EN 始终为低。见 `work/wpss51/logs/wpss51-board-final.json` 和 `wpss51-shutdown-live.log`。

## 2026-12-23 SE7 时钟配置

WPSS53 在上述三个阶段读两轮 GCC。WRAP0 两个 AHB 分支为 0x17004、0x17008，
SE7 分支为 0x1785c，根时钟的命令、配置、M、N 和 D 位于 0x17860 至 0x17870。
只取分支状态、自动门控、根时钟开关、更新标志、源与分频字段。
[t733_bt_se7_clock](T733BtVotes.inc) 在头尾再次确认表决，两次不一致时丢弃数值。
[主机侧](bt_history.py) 按阶段配对，按原厂时钟表匹配寄存器组合。
分频模式 2 的分母由低 16 位 N 取反再加 M 得到。停钟时仍可能保留分频值，
table_hz 只表示匹配到的表项，不能当作测量频率、实际波特率或 HCI 通信依据。

依据为相邻内核 `8d025943bccd` 的 drivers/clk/qcom/gcc-yupik.c 第 221、767、909、
2461、2649、2664 行，clk-branch.c 第 46 行和 clk-rcg2.c 第 25、235、277、449 行。

## 依据

- 相邻 Android 内核 `8d025943bccd`，`drivers/bluetooth/btpower.c`、
  `drivers/tty/serial/msm_geni_serial.c` 和 `include/dt-bindings/clock/qcom,gcc-yupik.h`。
- 本机 [XNU 退出类型记录](../../device/patches/t733-xnu/native-usb-exec-events.patch)
  与 [异常及退出状态](../../device/patches/t733-xnu/diagnostics/native-process-diagnostics.patch)。

## 2026-12-23 WPSS56 的供电地址和串口识别

WPSS53 至 55 的无线服务阶段，GPIO28 至 31 是普通输入，BT_EN 低，WL_EN 与
SW_CTRL 高。WRAP0 主从 AHB 有 AP 请求，从 AHB 为自动门控，SE7 的根和分支均关闭。

第二入口的 t733-bt-info=2 保留原先三个阶段，另在供电前两次解析同一只读命令数据库。
[T733BtRails.h](T733BtRails.h) 逐字节匹配 8 字节资源名，只合并地址一致的重复项。
smpb1、smpb7、smpb8 与 Wi-Fi 的资源核对。ldob19、smpc1 和 ldoc11 各自检查
对齐、地址归属和别名。rc 1 至 6 依次为数据库、边界、绑定、别名、缺项和两轮变化。
没有发送电源请求，未改变 BT_EN、WL_EN 或 SW_CTRL。

首轮被动扫描成功后，由原来的无线线程发起一次 [SE7 识别](T733BtVotes.inc)。
仅当 [引脚](T733BtPins.inc) 和时钟均与实机记录一致时，在现有 GCC 0x52008
暂时请求位 17，保留其他位。根和分支都运行后，按只读映射核对 0x99c000 的
GENI 主从协议、忙标志、FIFO 能力、DMA 模式及串行分频。结束后撤下这一位，
复核原有配置、分支及根时钟。串口保持原复用，未设置父时钟或波特率，未读写数据、
控制中断、请求复位或发 HCI 命令。两次稳定且时钟已恢复才输出控制器信息。

依据为相邻内核 8d025943bccd 的 include/linux/msm-geni-se.h 第 22、86、165、293 行、
drivers/platform/msm/msm-geni-se.c 第 166 行、drivers/clk/qcom/gcc-yupik.c
第 2461、2649、2664 行和 drivers/soc/qcom/cmd-db.c 第 25、154 行。协议编号 2
仅说明 GENI 已加载 UART 协议。蓝牙收发与实际线路连通仍需另行核实。

## WPSS56、57 实机与 WPSS58 交接

配对恢复环境已经核对 ttyHS0 绑定至 SE7 和 msm_geni_serial，未见电源字符设备或
对应平台驱动。见主根 `logs/wpss48-live-recovery_uart.json`。WPSS56、57 的实机记录
表明主从固件为 0x0204，均无活动命令，TX 16 字、RX 32 字，每字 32 位。两个时钟
寄存器分别为 0x11 和 0。时钟撤销成功。六个供电资源两次匹配。见各自隔离目录
中的 `logs/wpss56-board-final.json` 和 `logs/wpss57-board-live.json`。

WPSS58 的第二入口用 t733-bt-info=3。仅在上述 UART 协议、版本、空闲状态和
FIFO 能力匹配后，按两轮稳定读数报告 8N1 所需的格式、流控、门控、中断与队列计数。
不消费 FIFO，不发命令，不清中断。依据为同版 msm_geni_serial.c 第 32 至 93、
2647 至 2675、2826 至 2830 行和 msm-geni-se.h 第 86、184、265 至 305 行。

无线进入扫描服务后，原来的无线线程借用其已完成升档的 TCS1 位置 3 至 5。
仅在六个资源和地址与 WPSS56、57 相同、无线和 GPU 所有权仍有效时，向 0x42200、
0x42700、0x41400 和各自的 +4 地址发送 0x108 读取。顺序为电压后使能，同一电源
共用一个位置，要求应答变化、完成、清理和空闲复核。只取低 13 位和位 0。
保留位置 0 至 2 供无线降档，9 至 15 供笔电源使用。未触及 TCS0 或控制引脚。
读取的请求值既不能证明实际输出电压，也不能据此认定某个消费者独占了电源。
依据为同版 drivers/regulator/rpmh-regulator.c、drivers/soc/qcom/rpmh-rsc.c、
yupik-regulators.dtsi 第 385、404、777 行和本板现有的 RailCycle.h、PenSupply.h。

## 2026-12-23 WPSS58 结果和 WPSS60 修正

WPSS58 返回 gate=-16，时钟恢复成功。原判断直接比较了位于高 16 位的 FIFO 字段和
已移位的预期值。WPSS60 先右移 16 位，再比较 0x2010 和 0x2020。第一路电源读取
返回 -11，控制器空闲，未采用该值。旧版无法区分未变化的零应答和其他有效性错误。
见 `work/wpss58/logs/wpss58-board-final.json`。WPSS59 沿用这段判断，仅作离线构建。

WPSS60 每条目标读取前，在同一位置先读取 0x300b0 的 XO 参考值 3，使用已核对的
同一 DRV、同一所有者。只有回包发生变化且状态与清理两项均通过，才接受目标应答。
参考值不符为 -34，完成后原始应答未变为 -35，其他有效性失败为 -11。
零请求不能解释为供电实测为零。未调整电压、开关、模式或中断使能。

## 2026-12-23 WPSS60 结果与 WPSS61 串口设置

WPSS60 的主从协议为 0x204，两个收发字长均为 0。主时钟寄存器 0x11，从时钟为 0，
没有待处理的中断或 FIFO 字，时钟退出正常。六次 XO 核对均为 3，三路电源请求均为
0 且未使能。见 `work/wpss60/logs/wpss60-board-final.json`。

WPSS61 第二入口的 t733-bt-info=4 在 [原始状态](T733BtVotes.inc) 稳定且无线进入扫描服务后
尝试一次 [SE7 初始化和恢复](T733BtSerial.inc)。复用 A6xx 现有的 GPLL0 表决，先核对
锁定状态、L、alpha 和偶分频。300 MHz 经 M=384、N=15625 生成 7.3728 MHz，
串口时钟再除以 4，按 16 倍采样得到标称 115200。设置 8N1、4 字节低位在先、
自动 CTS/RFR，接收尾部等待 160 位。控制器保持空闲，无收发命令、FIFO 数据访问、
中断操作或 DMA。串口四线与 BT_EN 仍为 GPIO 输入，未切换蓝牙供电。

SER7 第一行是父时钟设置，第二行的 step 从 0 到 5 依次为前置条件、停串行时钟、
切换本地根时钟、配置格式、启动分频和两次核对。changed 为根时钟和格式寄存器的
写入掩码，pair 为核对时的主从时钟。verified 仅表示配置读回，restored 是串口和根
时钟设置恢复，UART7 的 restored 另行表示撤回分支表决。原有 UART7 数值取自设置前。
若父时钟不符则返回 -34，不更改分频。未证明分频后的实际速率、线路通信或 HCI。

依据为同一相邻内核的 drivers/clk/qcom/gcc-yupik.c 第 47、74、221、767、909 行、
clk-alpha-pll.c 第 125 行、clk-rcg2.c 第 25、110、444 行、
drivers/tty/serial/msm_geni_serial.c 第 106、2486、2647、2680、2789 行、
drivers/platform/msm/msm-geni-se.c 第 595 行以及 A6xx 的 NativeAdrenoA6xxPower.cpp 第 685 行。

## 2026-12-23 WPSS61 实机与 WPSS62 供电读取

WPSS61 确认 GPLL0 表决和锁定位均为 1，L=31，alpha=0x4000，偶分频编码 1。
设置开始前返回 -16，未改分频和格式。参见 `work/wpss61/logs/wpss61-board-final.json`。
WPSS62 保留原先的硬件门控位 20，仅设置 0x371f 掩码内的速率字段。
check=0 表示检查全部通过。1 至 9 分别为父时钟、SE7 时钟、隔离、空闲、格式、
串行时钟、字长或奇偶、根时钟快照、格式快照失败。10 至 13 依次为 M、N、D、CFG
初值不符。14 至 18 分别为串行时钟、关机、引脚、SE7 时钟和空闲的二次检查。

[全部供电引用](bt_supplies.py) 复核三份原厂树。除蓝牙和 Wi-Fi 的 12 个直接引用，
RTC6226 的 vdd、vio 分别接 ldoc11、ldob19，均与蓝牙请求下限相同，另有 5 项来自
已禁用的 SDHC1 及 PM8008。见主根 `logs/t733-bluetooth-supplies.json`。
在配对 TWRP 运行 [恢复环境读取](recovery_rails.py) 时只用 ADB 读取
设备树、驱动链接和 regulator 的固定 sysfs 属性。41 项匹配，未见调频收音机驱动绑定。
六路均未使能、用户数均为零。按 smpb1、smpb7、smpb8、ldob19、smpc1、ldoc11 顺序，
缓存设置为 1872、972、1272、1800、2190、2800 mV。见 `logs/wpss61-live-recovery_rails.json`。
相邻原厂内核 drivers/regulator/rpmh-regulator.c 第 888、1022、1111 行返回软件请求。
不能据此判定输出电压，也不能直接套用恢复环境的请求值来回退 iPadOS 中的请求。

WPSS62 保留前六项读取。在 W9021 供电已经核对为 3300 mV 且开启时，用同一所有者的
TCS1 第 3 至 5 位读取 ldoc13 电压作为对照。要求原始应答为 0x80000ce4，见
`work/wpss61/logs/wpss61-pen-final.json`。前六项继续以 XO 为对照。全部为读取，
不触及笔的命令位置、不设置电压或使能。BTREQ 的 flags 按顺序记录各目标应答位 31，
other 表示字段掩码和位 31 之外的位。编号 0 至 5 为 IO、IPA、ASD 各自的电压和使能。
6 至 8 为 IO、ASD、smpb8 的模式。9 至 11 为 smpb1、7、8 的电压，12 至 14 为其使能。
done 和 refs 只计后九项。-6 表示笔参考不可用，-33 表示额外返回位，-34 表示对照不符。
位 31 和数值分开记录，未将其解释为实际物理电压或单独所有权。

## 2026-12-23 WPSS62 实机与 WPSS63 内部回环

WPSS62 的 SE7 初值为硬件门控位 1，速率掩码内的 CFG、M、N、D 全为 0。
check=0，step=5，写入掩码为 0xf 和 0x1ff。主从时钟均读回 0x41，
配置、空闲、恢复、隔离和撤销时钟请求均通过。XO 的六次对照、笔电源的九次
对照均通过，15 项目标应答全零。见 `work/wpss62/logs/wpss62-board-final.json`。

WPSS63 的 `t733-bt-info=5` 在上述设置成功后调用 [内部回环](T733BtFifo.inc)。
只在原本空闲的 SE7 暂停主从中断路由，内部连接 TX/RX 和 CTS/RFR，接收水位为
16 个字，先开接收再开发送。使用固定五字节的 H4 版本查询帧格式，要求两个接收字、
最后一个字仅一字节有效且五字节完全匹配。GPIO28 至 31 始终为输入，BT_EN 保持低。
此过程没有与外设交换数据，不确认外部波特率或蓝牙芯片版本。

FIFO7 的 step=0 至 7 分别对应前置条件、路由、接收启动、发送启动、填充、等待、
读回、匹配。tx 为已提交字节数，rx 为已读取字节数。cancel 和 abort 的低两位分别
对应主从命令，changes 的低四位依次对应中断路由、回环、水位、发送长度。停机时仅
取消自己启动且仍活动的命令，恢复回环后清理该操作产生的事件，再还原中断路由。
output、gating、select 分别记录输出控制、局部门控和 CFG_REG80 的初始字段。
相邻内核 include/linux/msm-geni-se.h 第 86、190、258 行、
drivers/tty/serial/msm_geni_serial.c 第 32、897、1494、1823 行和
Linux 7.0.14 drivers/tty/serial/qcom_geni_serial.c 第 764、822 行给出寄存器和 FIFO 顺序。

## 2026-12-23 WPSS63 实机和 WPSS64 低电平复位

WPSS63 在 115200 8N1 配置下通过了内部回环。发送和接收均为 5 字节，两个接收字，
尾字有 1 字节有效，计数和内容完全相同。仅取消接收，未中止命令。空闲、配置恢复、
引脚隔离、时钟还原通过。输出控制 0x7f，局部门控 0x7f，CFG_REG80 为 0x31c。
见 `work/wpss63/logs/wpss63-board-final.json`。尚未连接外部 HCI。

WPSS64 的第二入口用 t733-bt-info=6。仅当 Wi-Fi 已在服务、内部回环和恢复通过、
15 项原始请求均为零，且同位置对照读取成功，才由原来的无线线程执行一次
[复位保护](T733BtReset.inc) 和 [L19B 供电请求](T733BtPower.h)。在 TLMM 原锁内保留
GPIO28 至 31 和 85。先预装低锁存，再用 2 mA、下拉、普通输出保持 BT_EN 低。
GPIO84 和 86 保持只读，四条串口线继续用输入。保持 50 ms 后，按 1800 mV、模式 7、
使能 1 顺序向 AP 活跃集合发请求。全部确认后观察 10 ms，按逆序撤销至请求值 0。
确认撤销完成后才把 85 恢复成原输入，继而还原原锁存和认领状态。全程不拉高 BT_EN。

TCS1 位置 3 为写入，位置 4 为独立读回，均在同位置先读非零对照。写入应答和对照
相同还需观察到新完成证据。只在独立读取值变化后检验数值。BTIO 的 step 0 至 5
依次指跳过、认领与复位、电压、模式、使能和保持。touched、confirmed、dropped 的位
0 至 2 分别为电压、模式和使能，分别记录已提交、已读回、已撤销。tagged 按上述位
标记申请读回的位 31，位 3 至 5 标记对应撤销的位 31。same、nonzero 同序标记写入
应答未变、非零。writes 和 checks 分别计写入和独立读回。若撤销失败，failed 为字段
编号加一，undo 保存错误。未证实取消使能时不再降低模式或电压，未释放时禁止内核
确认有序返回。此记录仅报告 AP 的请求，不能据此推断 PMIC 输出电压。

依据为相邻内核 8d025943bccd 的 drivers/regulator/rpmh-regulator.c 第 89、119、282、
360、979 行，yupik-regulators.dtsi 第 385 行和 drivers/bluetooth/btpower.c 第 411 行。
三份原厂设备树核对 pmic5-ldo、支持模式、阈值及限制。FM 的 IO 也用 L19B，
已禁用的 SDHC1 引用同一路。未写其他五路、笔电源命令位或 Wi-Fi 的降档命令位。

## 2026-12-23 WPSS64 实机

SE7 内部回环、格式还原和两类非零对照均通过。L19B 申请中，电压 1800 mV、
模式 7、使能 1 逐项读回。撤销时反向读回 0。六份独立读数的位 31 均为 1，
六次写入的应答均为 0。BT_EN 保持低电平，认领、还原、TCS 空闲、引脚释放均成功。
参见 `work/wpss64/logs/wpss64-board-live.json`。未释放复位或向外部控制器发命令。

## 2026-12-23 WPSS65 外部版本请求

仅第二入口的 `t733-bt-info=7` 启用。先做 WPSS63 隔离回环，复查全部 15 项 AP
基线、WLAN 通道以及 0x40100 的两份 CPR 项。三份原厂叠加树核对全部蓝牙供电和
GPIO 属性、19 个消费者、六组电压范围和模式控制。保持 WL_EN 与 SW_CTRL 为只读。
smpb1、smpb7、smpb8 由已在运行的无线系统维持，蓝牙线程不发这三路的请求。
这里读到的零是 AP 请求值，不能推断共享电压为零。

[供电状态机](T733BtPower.h) 由唯一的 WLAN 工作线程推进，依次为 L19B 申请
1800 mV、模式 7、使能，为 L11C 申请 2800 mV、模式 7、使能，为 S1C 申请
2200 mV 和使能。S1C 的原厂蓝牙范围是 2200 至 2210 mV，恢复环境缓存的
2190 mV 只作参考。DRV2 TCS1 位置 3 先读对照再提交，位置 4 先读对照再核实。
电压和使能用 XO=3，模式用已开启的笔电源。八次申请全部读到标记位和值后，
才允许 [TLMM](T733BtReset.inc) 释放复位。每次撤销都复读，失败时保护同一路
仍启用的电压和模式。完整撤销、释放和空闲状态决定能否交接。

原厂内核 `8d025943bccd` 的 `drivers/bluetooth/btpower.c` 第 102、210、411、
568、715、822 行规定供电次序及 WL_EN 高时的切换。供电建立后 BT_EN 低至少
50 ms，高至少 50 ms，归还前拉低至少 100 ms。等待期间继续轮询 GLINK。
[SE7](T733BtPort.inc) 本地屏蔽主从路由，按三份设备树配置 GPIO28 至 31，
关闭回环并保留自动流控。参照 `drivers/tty/serial/msm_geni_serial.c` 第 714、
1803、2726 行确认低有效 CTS、末字节长度和硬件流控。Linux 7.0.14
`drivers/bluetooth/hci_qca.c` 第 1805、1965 行在版本查询前切换 BT_EN，
WCN6750 跳过 WCN399x 的电源脉冲。只提交一次 FC00 子命令 19，不重试。

[版本解析](T733BtVersion.inc) 对照 `btqca.c` 第 16 至 88 行和 `btqca.h` 第 103 行。
固定 H4 Command Complete 共 21 字节，检查事件、长度、命令配额、操作码、
应答和子命令，跳过一个字节再取小端版本。要求 ROM 和 SoC 均非零。只记
通过校验和串口还原的版本字段及数量，不记原始字节或地址。仅终止本次命令，
撤下四线复用后清本控制器事件，再还原路由、分频和分支。HCI 查询结果与供电、
引脚及串口释放分开核对。这一步不下载固件，不启动发现，不配对。

## 2026-12-23 WPSS65 实机和 WPSS66 标准命令

WPSS65 在 115200 8N1、CTS 就绪、无回环的条件下发出一次版本查询。21 字节
Command Complete 为一组六字。产品 0x15，补丁 0x24c7，ROM 0x0101，SoC
0x40140110。取消本机接收，未中止命令，未丢弃数据。控制器、路由、时钟、
全部引脚均已还原。L19B、L11C 和 S1C 共八次申请和八次撤销全数读回，
位 31 全部置位。结果见 `work/wpss65/logs/wpss65-board-final.json`。
[主机解析](bt_history.py) 的修订 `a2b11fa` 允许完整的固定记录紧随其他输出，
继续逐项核对字段、记录尾、数量和相对顺序。

根据 Linux 7.0.14 `btqca.h` 第 51 行和 `btqca.c` 第 779 至 795 行，
0x0101 对应后缀 11。[原厂核对](../stock-config/fields.py) 扫描的两种位宽 QTI
蓝牙实现都引用 ttyHS0、btpower、UART 和 msbtfw，32 位实现还匹配 WCN6750。
vendor 目录列有 msbtfw11.mbn 与 msbtfw11.tlv。见
`logs/wpss64-live-recovery_config.json`。尚未确认 HAL 的加载分支或固件内容。

WPSS66 的模式 8 在四个版本字段完全匹配后继续使用同一条四线串口和接收命令。
[标准命令表](T733BtCapabilities.inc) 仅允许无参数的只读查询。表中每行对应
sent、done、skipped、available 的一位，从低位向高位排列。支持位是 64 字节
命令表中从 0 开始的位号。应答字节数含 H4 类型和事件头。

| 命令 | 支持位 | 成功应答字节 | 读取内容 |
| --- | --- | --- | --- |
| 0x1001 | 115 | 15 | 本地 HCI 和 LMP 版本 |
| 0x1002 | 116 | 71 | 命令支持表 |
| 0x1003 | 117 | 15 | 经典和低功耗功能标记 |
| 0x1005 | 119 | 14 | ACL 与同步缓冲区 |
| 0x2002 | 201 | 10 | 低功耗缓冲区 |
| 0x2003 | 202 | 15 | 低功耗功能 |
| 0x201c | 227 | 15 | 低功耗状态计数 |
| 0x202f | 283 | 15 | 低功耗最大数据长度和时间 |

支持位和格式依据 BlueZ 5.82 的 `monitor/packet.c` 第 9555 至 9569、9672 至 9677、
9743、9798 行，以及相邻内核 `include/net/bluetooth/hci.h` 第 1175 至 1215、
1350 至 1361、1577 至 1584 行。特性位见 BlueZ 同文件第 2666、2667、2679、
2714 至 2726 行。版本和命令表通过后才查询声明支持的项目。还要求对应的
BR/EDR 或 LE 模式，最后一项要求 LE 数据长度扩展。不得从跳过的命令推断零值。

每条命令前清除上一条主发送完成位，核对本次独立完成、操作码、事件类型、
状态、长度和后续命令额度。错误或非预期 Command Status 立即终止后续查询。
所有标准请求共用有限等待次数，不重试。原有 5 字节请求和 21 字节版本结果
单独统计。无设备地址、附近设备、广播、连接、密钥和固件访问。

## 2026-12-23 21H461 的 POSIX 传输

只读检查同一个 ARM64 `bluetoothd`。主函数判断串口存在与实际传输分开进行。
文件中 0x100925610 处的描述符指向 POSIX。相对偏移 0x18、0x28 和 0x30
分别指向初始化、关闭、发送。下表右边记录的是可达的静态行为，尚未在 T733 上
观察到初始化调用或实际选用的传输类型。

| 入口或位置 | 行为 |
| --- | --- |
| 0x1000dd9f0 | 打开 /dev/btwake，关闭函数为 0x1000dda74。它用于控制唤醒信号 |
| 0x10015fc40 | 先检查 BT_BAUDRATE，否则在 bluetooth 服务的 IODeviceTree 平面读 4 字节 transport-speed。常量位于 0x1008f9918，字符串在 0x1007a18a2 |
| 0x1000ddaa8 | 速度为零时使用 2400000。允许从传入的逗号分隔字符串取得控制器名和可选速度。未指定名称时用 com.apple.uart.sk.bluetooth |
| 0x1000ddbac 至 0x1000ddd04 | socket(32, 1, 2) 即 PF_SYSTEM、SOCK_STREAM、SYSPROTO_CONTROL。以 CTLIOCGINFO (0xc0644e03) 按名称取得 ID，使用 32 字节 sockaddr_ctl 连接 |
| 0x1000ddd20 至 0x1000dde64 | 仅当名称等于默认名时先设 IOAOSSKYSETCHANNELSPEC (0x800c5414，三个 32 位值 1024、63、63)，取 IOAOSSKYGETCHANNELUUID (0x40105412，16 字节)，创建 os_channel，再配置 kqueue。失败路径会关闭相关资源 |
| 0x1000ddd24 至 0x1000ddd80、0x1000de050 至 0x1000de0c8 | 两条正常路径都可到达。用级别 2 的套接字选项读 72 字节 TIOCGETA (0x40487413)，设 raw、速度和对应模式，再写 TIOCSETA (0x80487414) 并创建接收线程 |
| 0x1000de46c、0x1000de764 | 有 channel 时通过 TX/RX 环收发，否则在同一控制套接字上 write 和 read。直接读每次至多 4096 字节。没有证据说明默认名称建 channel 失败就能切换到直接读写 |
| 0x1002f1bcc | 该函数内的 tcgetattr、tcsetattr 和 ioctl 在 openpty 之后，不能据此要求板上串口支持这些直接调用 |

本地 XNU 对照为 `bsd/sys/{socket,sys_domain,kern_control,ttycom}.h`。不从这些代码
推断 WCN6750 的工作速率或设备地址，也不在系统中发布未接入真实硬件的节点。
本次记录在 `work/bluetooth-refs/transport-{context,threads}.asm`，函数边界分别见
`rea-starts-3146-7.json`、`rea-starts-4856-2.json` 和 `rea-starts-11397-4.json`。
反汇编工具报告一处编码警告，以上只记录实际解出的局部指令。

## 2026-12-23 WPSS66 实机与 WPSS67 初始化顺序

WPSS66 返回了全部 8 项标准查询。命令表取出的八位为 0xfd，实际完成为 0xff。
查询命令表自身无需依赖该表，不能把第二位为零解释为 0x1002 未执行。
应答合计 170 字节、8 组、45 个 FIFO 字。HCI 和 LMP 的版本号都是 11，
制造商字段为 29，子版本 0x24c7。288 个命令位、46 个经典功能位、26 个 LE 功能位和
42 个 LE 状态位置位。ACL 为 8 个 1024 字节，SCO 为 4 个 240 字节，
LE 为 16 个 251 字节。见 `work/wpss66/logs/wpss66-board-final.json`。

WPSS67 第二入口模式 9 在以上八个回复成功后检查厂商、版本、子版本、
前八个命令的支持位及 Reset 支持位。这里对蓝牙控制器发出一次 0x0c03，
仍在同一轮 BT_EN 周期内。它不同于平板的重启。后面仅允许三项无参数读取。
标准命令合计最多 12 个，沿用总等待上限，任何传输错误都停止后续发送。
这四项的 done 位为第 8 至 11 位，从 0 计数。跳过的字段不能按零解释。
Scan Enable 非零时不再继续发命令，照常释放控制器和电源。

| 操作码 | 支持位 | 成功 H4 回复字节 | 用途 |
| --- | --- | --- | --- |
| 0x0c03 | 47 | 7 | 控制器初始化，要求 Command Complete |
| 0x0c19 | 62 | 8 | 读取经典蓝牙的 inquiry scan 和 page scan 开关 |
| 0x0c66 | 184 | 8 | 读取流控模式 |
| 0x0c6c | 197 | 9 | 读取主机的 LE 支持配置和同时工作标志 |

参考 BlueZ 5.82 的 `monitor/packet.c` 第 9265、9310、9486、9499 行，
Linux 7.0.14 的 `drivers/bluetooth/btqca.c` 第 191 至 200 和 990 行，
以及同机型内核 `net/bluetooth/hci_core.c` 第 185 至 213 行。
仅复用了标准控制器命令，没有执行固件下载、写配置、读取设备地址或开始配对。

## 2026-12-23 系统传输的选择

`bluetoothd` 的静态分支记录在 `work/bluetooth-refs/transport-choice.asm`，
函数边界见 `rea-starts-4858-5.json`、`rea-starts-6130-6.json` 和
`rea-starts-4856-2.json`。以下是同版 21H461 的 ARM64 虚拟地址。

- 0x10015fd24 通过 dispatch_once 取值。0x10015fd64 先查 marconi-bt，再查
  bluetooth。0x10015fd98 在 IODeviceTree 平面找 0x1008f9938 指向的
  transport-encoding，读 4 字节到 0x100925d60。后者在原文件中的初值为 3。
- 0x1001d104c 在未指定环境传输时走 0x1001d115c 的读取路径。跳表在
  0x100722830，基址 0x1001d1184，逐字节取偏移乘 4。值 0 至 7 依次为 USB、
  H4、H4DS、H4BC、H5、BCSP（回退到 USB）、APPLEBT 和 PCIE Skywalk。
  不能据此认定实机启动到了选择传输的阶段。
- 值 1 的 H4 分支从 0x1001d11d4 到 0x1001d1240，分别选择 0x100925708 和
  0x100925608。前者为 H4，后者为 POSIX，名称指针均在结构偏移 8。
  H4 初始化函数从 0x1000df3c0 开始。已验证的 H4 串口还需实现
  com.apple.uart.sk.bluetooth 所需的通道和套接字接口。
- 已编内核具有 `ctl_register`、`kern_nexus_controller_register_provider` 和
  `kern_channel_get_next_slot` 等符号。XNU 的 `bsd/net/if_utun.c` 第 1182 至
  1420 行有绑定调用进程的 kernel pipe 生命周期示例。实际传输尚未注册。

## 2026-12-23 WPSS67 状态与 WPSS68 跨轮收发

WPSS67 返回的支持位允许 0x0c03、0x0c19 和 0x0c6c。0x0c66 未声明，未发送。
11 个标准命令全部完成，共收 194 字节，复位后 scan=0、lehost=0、simultaneous=0。
复位只改变控制器的易失状态。没有交付地址或注册系统通道。

WPSS68 第二入口选模式 10。T733BtPower.h 在启动和放电之间加入 Exchange 阶段。
T733BtVotes.inc 持有一份静态会话。只有持有 WLAN 资源的同一工作线程调用
t733_bt_hci_version 和 t733_bt_hci_poll。UART 资源归还、控制器返回码和供电归还
分别记账。退出 Serving 或请求停机时，同一线程先停止 SE7 和恢复引脚、分频及门控，
再拉低 BT_EN、等待放电和反向撤销本轮电源请求。

T733BtPort.inc 不在串口中睡眠等待。每轮只提交一个命令或处理一个有 RX_LAST 的组，
回复解析器保留到下次调度。前一次发送完成、有命令额度、CTS 允许且没有意外接收
才能送出下一条。版本查询前最多等 CTS 100 ms，每次提交或回复的等待上限为 150 ms，
总共不超过 6 秒。在 0x0c19 和 0x0c6c 之前各保留 1 秒接收窗口。每轮检查供电、
时钟、路由和 FIFO，无额外射频命令。BTPOLL 的 maxgap、elapsed、scan、host
均为毫秒，paused 仅包含实际送出的延迟命令位。bt_history.py 联合检查命令掩码、
延时、轮数和归还次序。仅收到电源请求时保留待完成状态。

## 2026-12-23 WPSS68 实机与 WPSS69 分页控制命令

WPSS68 在 2260 毫秒内由无线工作线程推进 204 轮，其中 180 轮处在保留接收的空闲窗口，
相邻轮次最大间隔 12 毫秒。0x0c19 和 0x0c6c 分别等待 1006、1010 毫秒才发送，
两次回复都正确。11 条标准命令共收 194 字节，取消接收命令后时钟、电源和引脚均归还。
见 `work/wpss68/logs/wpss68-board-live.json`。

WPSS69 的模式 11 增加带单字节参数的 H4 命令。在确认上一条独立完成、收发 FIFO
为空且仅从序列器在运行时，可切换 4、5 字节长度。只允许发送表内操作码和页号。
先检查控制器支持位、经典蓝牙及扩展特性位、已验证的启动序列和关闭的扫描开关。
任何错页、最大页变化或标记矛盾都中止后续请求。未读取的字段由 done 位区分。
没有写配对设置、变更发现开关或发起无线连接。

| 位 | 操作码 | 命令支持位 | 返回总长 | 校对内容 |
| --- | --- | --- | --- | --- |
| 12 | 0x1004 | 118 | 17 | 页 0 须与 0x1003 的 8 字节相同 |
| 13 | 0x1004 | 118 | 17 | 最大页允许时读取主机标志，对照 0x0c6c 的两项状态 |
| 14 | 0x1004 | 118 | 17 | 最大页允许时读取控制器 Secure Connections 支持 |
| 15 | 0x0c55 | 141 | 8 | 已支持 SSP 时只读本机简单配对模式，对照页 1 |
| 16 | 0x0c79 | 258 | 8 | 控制器支持时读取本机 Secure Connections 标志，对照页 1 |

格式依据为 `work/bluetooth-refs/bluez-5.82-packet.c` 第 2686 至 2709、6403 至 6420、
9449、9526、9564 行。txbytes 只算标准命令，以前的单次厂商版本请求仍另计。

WPSS69 实机 16 条标准命令全部完成，发出 67 字节，收到 261 字节。页 0、1、2 均符合预期，
控制器支持 Secure Connections，主机标志为 0，0x0c55 和 0x0c79 均读到关闭。
213 轮共 2372 毫秒，其中 179 轮为空闲接收，最大间隔 12 毫秒。两个延迟窗口为
1003 和 1009 毫秒。退出时 SE7、引脚和电源均已归还。见
`work/wpss69/logs/wpss69-board-final.json`。系统传输、配对和连接仍未接通。
