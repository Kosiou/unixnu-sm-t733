# SM-T733 驱动状态与后续清单

更新于 2026-12-23。默认启动项保留 76b，第二项用于本机无线和 USB 验证。
各版本的实机结果按日期记录在下方，当前安装状态见 [移植交接](WPSS.md)。
2026-10-27 的 `system-gpu-bo-54` 和 `memory-input-display-46` 为 BO map 改善时的组合。

历史记录中的提交号对应当时的开发树。迁移后请按照文中的源码链接定位当前实现。历史待办以最新的同项实测结果为准。版本号指第二启动项，默认 76b 未加入这些实验功能。

## 当前可用功能

| 功能 | 当前状态 | 设备仓库源码 |
| --- | --- | --- |
| CPU、中断与时钟 | 八核在线，每核 timer 和 IPI 已有实际计数 | [ArmCpu](../drivers/ArmCpu/ArmCpu.cpp) |
| 内存 | 46b 原生 profile 记录总物理内存 4548722688 字节，约 4.236 GiB | [DarwinBoot](../drivers/DarwinBoot/DarwinBootPkg/Driver/DarwinBoot.c)、[ADT](../scripts/make-gts7fewifi-adt.py) |
| 物理按键 | SPMI v5/PDC 中断与三键 HID，已记录完整 DOWN/UP | [SPMI](../drivers/NativeQcomSpmi/NativeQcomSpmi.cpp)、[按键](../drivers/NativePmicKeys/NativePmicKeys.cpp)、[板级配置](../package/T733PmicKeys.cpp) |
| CPU 调频与异构调度 | 45e 已实测 E0/P1/prime P2 八核上线、perfcontrol 通知和 27 路有效温度，45f 保留并修复 UFS 入队超时 | [调频 worker](../package/T733CpuPower.cpp)、[调度回调](../package/T733CpuPowerStartup.c)、[温度限制](../package/T733Thermal.cpp) |
| 系统存储 | 原生 UFS 读取系统卷，96 GiB Data 可写并跨重启恢复，已有 FUA 和 flush | [NativeUfs](../drivers/NativeUfs/NativeUfs.cpp)、[Data 持久化](../drivers/NativeRamBlock/PersistOverlay.h)、[固定布局](../package/data-layout.toml) |
| 桌面与显示 | 系统Metal合成与DPU持续直接扫描；54用户确认明显流畅，首次打开界面和重复手势仍有小卡顿，map平均56.4 us | [NativeLegacyDisplay](../drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp)、[DPU扫描](../drivers/NativeMobileDisplay/NativeDpuSurface.cpp)、[54实测](GPU_BO_54.md) |
| GPU 命令与离屏渲染 | 50c内核和用户态CP回读成功、faults=0；Turnip填充1024字、计算1024字、三角形512像素，VkResult=0、退出0 | [Adreno6xx](../drivers/Adreno6xx/README.md)、[硬件启动](../drivers/Adreno6xx/NativeAdrenoService.cpp)、GPU实施证据 |
| 触屏 | FT8203 固件上传、真实触点和 HID 已接通，可操作设置及桌面 | [触屏 worker](../package/T733Touch.cpp)、[HID](../package/T733TouchHid.cpp)、[FT8203](../drivers/NativeFocaltechTouch/Fts8203.c)、[GENI SPI](../drivers/NativeGeniSpi/GeniSpi.c) |
| 电池 | SM5714 电量、电压、电流及充满状态；充电插拔图标立即更新 | [电池服务](../package/T733Battery.cpp)、[电量计](../package/T733FuelGauge.cpp) |
| USB 调试 | CDC 日志、命令、指定进程线程栈采样；内存日志与启动日志保存 | [CDC](../drivers/NativeUsbDebug/native_usb_debug.c)、[日志](../drivers/NativeUsbDebug/native_usb_log.c)、[线程采样](../drivers/NativeUsbDebug/native_usb_thread_snapshot.c)、[BootLog](../package/BootLog.c) |
| 第二项 Wi-Fi | WCN6750 已实测扫描、两次关联、DHCP、非链路本地 IPv4 和双向收发。外网访问待确认 | [控制器](../port/rebuild76/wifi/AthController.c)、[BSD 接口](../port/rebuild76/wifi/AthIfnet.c)、[实机记录](../port/rebuild76/wifi/README.zh.md) |
| 平台启动 | PMGR 服务满足当前启动依赖，系统已通过 Setup 进入桌面 | [平台电源服务](../package/ShengPlatformPower.cpp)、[watchdog 启动策略](../package/BootWatchdogPolicy.c) |

38a 中设置首页和关于本机最终均能打开，仍有加载延迟。当前软件绘制省略
部分 CoreImage 形状滤镜和 blendOver 效果。GPU命令执行、Turnip Vulkan离屏渲染、
系统Metal合成和DPU扫描已接通；显示性能、正常关机和完整电源管理继续记录。
设置延迟按实际用户线程采样继续定位。

UEFI MSC 已能更新启动 FAT。MSC 实现和错误恢复属于独立 UEFI 仓库；
日常驱动更新只替换 FAT，保留系统卷和现有 Data，写入及同步完成后完整
重启固件。仍有端点错误恢复缺口，不调用 eject。

## 1. 公共 GPIO 中断、物理键和触屏

- [x] ~~将 TLMM INTID240 移到公共 GPIO 中断控制器，提供按 pin 注册、触发、屏蔽、应答和重新使能。~~ 2026-10-24，`package/T733Tlmm.cpp`，39b 已构建部署。
- [x] ~~将电池 GPIO54 迁到公共接口，保留 worker 读清 SM5714 状态后重新使能的顺序。~~ 2026-10-24，39b 初始化与采样成功。
- [x] ~~将触屏 GPIO81 的 1 ms 锁存轮询改为中断唤醒，保留 SPI 读取、触点释放和 HID 提交。~~ 2026-10-24，39b 已记录 GPIO81 交付和 HID DOWN/UP。
- [x] ~~记录触控与本轮充电插拔同时工作时的实际结果。~~ 2026-10-24，用户确认都正常；GPIO54 delivered=1、GPIO81 delivered=60。
- [x] ~~实现 SPMI PMIC arbiter 事务、版本识别、PPID/APID 与所有权处理。~~ 2026-10-24，46b 实际 v5、321 次事务零错误，NativeQcomSpmi。
- [x] ~~接入 PMK8350 PON 电源键/音量下、PM7325 GPIO6 音量上，完成去抖、按下/释放、HID 和 PDC INTID513 路径。~~ 2026-10-24，46b 记录 20 条完整按下/抬起报告，NativePmicKeys 与 T733PmicKeys。

公共 ISR 按 pin 屏蔽和交付，worker 完成设备事务后重新使能。GPIO81
保留屏蔽期间的边沿锁存，GPIO54 在低电平清源后重新使能。
XNU 三键已交付 HID，电源键对应的真实面板熄屏按第二批继续。

## 2. 亮度、熄屏和显示/触控恢复

- [x] ~~实现 DSI FIFO、MAX77816 I2C、系统 brightness-nits 与原始 swap 亮度入口、触屏睡眠及恢复源码并构建部署。~~ 2026-10-24，46b/46c；NativeQcomDsi、NativeGeniI2c、T733Display 和 NativeLegacyDisplay。
- [x] ~~在继承的视频链中发送 DCS `0x51/0x53` 并核对系统调暗与熄屏请求。~~ 2026-12-23，[DSI FIFO](../drivers/NativeQcomDsi/QcomDsi.c) 和 [亮度控制](../package/T733Display/DisplayPower.cpp)。WPSS44 的 11 个亮度请求从 122 降到 0，跨过模式切换阈值 14，均返回 0。没有 DCS 超时记录。
- [ ] 管理面板 GPIO44、buck GPIO96/97 和 PMIC 电源引用，协调触控共享供电。
- [x] ~~确认面板和触控休眠、按键唤醒、触控固件重载和后续触点交付。~~ 2026-12-23 复核 12 月 22 日 WPSS39。两次电源键按下后均有固件校验、触控唤醒、MAX77816 电压配置和面板唤醒成功记录。随后 HID 报告 345 至 411、1097 至 1160 分别出现触点和释放，DPU 继续翻帧。见 [触控](../package/T733Touch.cpp)、[按键](../package/T733PmicKeys.cpp) 和 本地记录。WPSS39 和 WPSS44 的对应源码及驱动版本一致。
- [x] ~~定位启动和触控恢复时的空帧。~~ 2026-12-23，[离线记录](../port/rebuild76/maintenance/touch_history.py) 复核 14 次启动，23 个空帧中有 22 个在开始扫描或唤醒后立即记录，IRQ81 为高。另一个在 WPSS30 已交付触点后发生，IRQ81 为低，HID 出现一次抬手后又交付同一触点。
- [ ] 核对仍有多指按下时休眠的全触点释放与唤醒后的状态。
- [ ] 接通亮度滑条、电源键锁屏后的真实熄灯及唤醒画面/触控。
- [x] ~~定位成功空白交换后背光持续开启的情况。~~ 2026-12-23，WPSS45 的 01:52:29、02:03:33 两次 GPU 记录各完整拼接 198 段。21 帧内容后第 22 帧为 `BlankCompletion`，状态 0，GPU 提交 15 次全部完成。01:51 和 02:03 的显示读数均为 `awake=1 brightness=125 applied=125 boost=1`，全程没有亮度变化记录。见 [显示交换](../drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp)、[离线复核](../port/t733-usb-status.py) 和 本地记录。
- [x] ~~接入已完成空白交换的延时背光控制。~~ 2026-12-23，[显示驱动](../drivers/NativeMobileDisplay/NativeLegacyDisplay.cpp) `7f0c04a` 区分清空全部图层与普通 IOSurface。[面板控制](../package/T733Display/DisplayPower.cpp) `4809fa8` 在 `t733-blank-boost=1` 时延迟 1500 毫秒关闭背光升压，下一次正常显示立即安排恢复。只保留目标亮度，面板、触控和共享供电不因这条路径休眠。
- [x] ~~复核延时关灯与系统正常休眠共存。~~ 2026-12-23，WPSS46 的 [面板控制](../package/T733Display/DisplayPower.cpp) 启动延时线程。02:19:26 触控与面板按原路径休眠，随后 `blank=1 epoch=3 awake=0 level=0 boost=0 gated=0`。02:24:52 读回亮度和升压均为零。
- [ ] 分别实测无亮度回调时的背光关闭与重新点亮，排除正常降亮度和面板休眠。
- [x] ~~保持空白帧关灯期间收到的非零亮度请求，拦截关机和已过期的恢复。~~ 2026-12-23，后续 [面板控制](../package/T733Display/DisplayPower.cpp) `ed04477` 在内容到达时先应用最新 PWM，随后恢复升压。[离线记录](../port/t733-usb-status.py) `3cd6524` 核对 GPIO98 输出锁存和升压尝试次数。四个对象独立编译，联合链接通过。WPSS46 至 48 的空白帧回调均晚于亮度归零和面板休眠。尚未上机。

本批先处理显示与触控的局部电源循环，整机休眠依赖后续存储、USB 和 CPU 恢复。

## 3. UFS 与 USB 持续运行

- [x] ~~UFS 接入 INTID297、有界队列、每槽 DMA 和超时任务 abort。~~ 2026-10-24，39b 实机峰值在途 2、13841 次完成且失败 0。默认 31 个普通槽，slot 0 留给 panic；超时失败隔离仍可能 DMA 的内存。
- [x] ~~Data 非重叠页范围并发，保留数据 FUA、位图提交及 flush 屏障。~~ 2026-10-24，39b 实机 Data 峰值并发 3。
- [ ] 补齐链路/控制器复位和时钟、PHY、HCE 独立初始化，记录实际恢复结果。
- [x] ~~接通 UFS PM/HIBERN8、Data/BootLog 停写排空、flush/SSU 与 PSCI 前完成检查。~~ 2026-10-24，40c 已构建部署，`NativeUfs/PowerLifecycle.h`、`package/ShengPlatformPower.cpp`。
- [ ] 记录正常关机、休眠/恢复和 Data 保留的实际结果。
- [x] ~~减少启动保留日志在空闲时的重复写入，核对关机前计数。~~ 2026-12-23，离线 [BootLog](../package/BootLog.c) `b147848` 和 [保留槽复核](../port/rebuild76/wifi/boot_window.py) `502025b` 继续使用 SHLOG001，仅在串口和内核消息均未变化时跳过普通轮次。保留定期 GPT 检查和完整的关机排空。WPSS37 至 47 有 2433 个空串口槽，旧记录无法区分逐轮内核消息变化。独立 ARM64 编译有两条新增的缓冲区警告，57 个对象可重定位链接通过。
- [x] ~~对照排空前统计和最终保留头，复核空闲轮次、写入失败、串口重叠及两轮卸载。~~ 2026-12-23，WPSS50 共 63 槽，空闲跳过 14 次、收尾写入 2 槽，写错误 0。281405 字节全部相同。见 本地记录 和 `wpss50-retained-usb.json`。
- [ ] 独立 UEFI MSC 完成 BOT reset、失败传输和端点重新配置，处理旧完成事件。
- [x] ~~实现 CDC 端点停止、控制器停止/复位和 worker 重连。~~ 2026-10-24，40c 已构建部署并从新启动取得日志。
- [ ] 记录 CDC 拔插恢复，补完整 panic backtrace 的发送收尾。
- [x] ~~将 CDC 日志读指针改为按控制器完成长度推进。~~ 2026-12-23，后续 [EP3 驱动](../port/rebuild76/usb-return02/cdc-edits.json) `f5f8b42`、[主机离线核对](../port/t733-usb-status.py) `a108fb2`。短传输保留余段，断开时单列未确认的字节，紧急输出优先最后 16 KiB。独立 ARM64 编译有警告，除仅声明的返回密钥外 67 个引用在参考内核有定义。没有装入 WPSS49，尚无新计数实测。
- [x] ~~实现 CDC ECM 和 NativeUsbNetwork ifnet，接通 USB 网络。~~ 2026-10-24，41a 起部署；Mac 已枚举 en9，设备 unet0 attach=0、link=1；44b 已建立真实 LLDB 会话。
- [x] ~~接通 addon 安装、helper 监听和连接 FD 直接 exec debugserver。~~ 2026-10-24，44b 实际收到 vAttachOrWait，随后系统进程 task-port 授权被 AMFI 拒绝。
- [x] ~~实现本地 lockdown 开关设置及开发签名 debugserver。~~ 2026-10-24，44d 已统一构建并完整写入 512 MiB FAT、sync 成功。开发副本保留原权限，仅加 task_for_pid-allow，并使用独立 category 5 trust-cache 条目；输入与签名过程见 [BUILDING.md](BUILDING.md)。
- [x] ~~记录 44d 正常 lockdown API 开关读回，以及实际附加系统进程、全线程栈和 detach。~~ 2026-10-24，helper 第三次 confirmed=1；LLDB attach SpringBoard PID27，thread backtrace all 含原始库与 ObjC 方法名，detach 成功、quit 退出0。工作区证据为 logs/t733-lldb-system-native-debug-44d.txt，本次符号目录为 out/t733-lldb-symbols。
- [x] ~~取得原生 lockdown 未配对状态和首次配对拒绝的具体原因。~~ 2026-10-24，44d 返回 paired=false、17.7.11、iPad7,1；普通 DevicePublicKey 请求即返回 GetProhibitedError。原始 21H461 的普通 Pair 和 PairCU 最终共同要求 type1/type5，现有 ECM TCP 为 type3。EnableWifiConnections 已完成网络接入，完整配对需另外接入真实 USB mux 或 RSD 传输。
- [ ] 完成真实 USB mux 或 RSD 的首次配对授权，接通受配对保护的系统日志、崩溃报告及后续 Xcode 服务。原生 debugserver/LLDB 已完成，CPU profiling 继续沿该入口实施。
- [ ] 在 SM5714 PD/CC、VBUS 和 PHY 控制就绪后接 USB host，明确停止 DMA、切换角色及恢复 device 日志的顺序。

UFS 与 USB 可以分别开发，合并后统一构建。USB host 与 CDC 使用同一 DWC3
控制器，需要明确所有权和角色切换。

## 4. 温度、充电和 watchdog

- [x] ~~接 SoC TSENS 温度采样和 CPU 温度限制。~~ 2026-10-24，45e 已取得 27 路有效温度并解除初始限制，实际过温触发和冷却解除待记录，见第 7 节。
- [x] ~~核对 PMK8350 ADC7 的三个热敏电阻通道并编译换算代码。~~ 2026-12-23，[板级配置](../port/rebuild76/adc7/adc_board.py) 和 [换算](../port/rebuild76/adc7/Adc7Curve.cpp) 对应 `20c9c11`。三份原厂树均选择电芯 0x14b、充电 0x14a、blkt 0x14c。引脚引用为 GPIO3、2、4，不能按通用头文件推断实际接线。见 [温度记录](../port/rebuild76/adc7/README.zh.md) 和 本地记录。
- [x] ~~确认 ADC7 的所有者、初始选路和本端引脚使能。~~ 2026-12-23，WPSS51 的 [只读观察](../port/rebuild76/adc7/Adc7Observe.cpp) 确认 APID 101 命令和中断属于 EE0，状态 1、SID 1、通道 0x44。GPIO2 已使能，GPIO3 未使能，GPIO4 属于 EE2，未读取。
- [x] ~~核对 EOC 上升沿、两路实际转换和控制器恢复。~~ 2026-12-23，WPSS52 的 [ADC7 驱动](../port/rebuild76/adc7/Adc7Sample.cpp) 在 10 次请求后收到 10 个新中断并恢复设置。电芯 20.2 °C，与恢复环境 20.0、20.4 °C 接近。
- [x] ~~消除 0x14a 充电器表值约 30 °C 的偏差。~~ 2026-12-23，WPSS54 按 [原厂引脚配置](../port/rebuild76/adc7/adc_board.py) 在转换期间暂时隔离 GPIO2。结果从 50.8 °C 回到 21.1 °C，恢复环境缓存 21.6 °C。异时读数不能证明测量精度。
- [ ] 核实 blkt 的位置和电源策略，未确认前不接入控制。
- [ ] 依据温度、供电源和原厂限制控制 SM5714 输入限流、充电电流/电压及故障处理。
- [ ] 完善 I2C 串行化、超时与恢复，新增 GENI I2C 时保留现有电池读数和插拔事件。
- [x] ~~独立编译 SM5714 专用开漏主机并复核以往电池记录。~~ 2026-12-23，`build/fuel-board-01` 的 [电量计](../package/T733FuelGauge.cpp) 和 [TLMM](../package/T733Tlmm.cpp) 在 GPIO12/13 保持 50 kHz，电池、笔和显示的可重定位链接仅有一份 [I²C 库实现](../drivers/NativeGeniI2c/NativeGeniI2c.cpp)。[电池服务](../package/T733Battery.cpp) 首次发布要求同次电量和充电状态有效。尚未上机。
- [x] ~~复核 10 个会话的电池采样与共享中断。~~ 2026-12-23，[离线解析器](../port/rebuild76/maintenance/battery_history.py) 读取 WPSS39 至 48 已打印的 350 份采样和 11 行中断状态，均有效。未打印的采样没有累计错误数可供复核。
- [x] ~~核对显示和手写笔的 I²C 记录，独立编译 FIFO 和 GPIO 错误处理。~~ 2026-12-23，WPSS39 至 48 的 14 次 MAX77816 寄存器读回均为 0x78，WPSS46 与 47 的 6 条 NACK 均为 W9021。新 [控制器](../drivers/NativeGeniI2c/NativeGeniI2c.cpp) `808a643` 检查尾字节、取消和中止完成，GPIO 失去仲裁后保持释放。[显示板](../package/T733Display/DisplayI2c.cpp) `37affce` 可打印缓存计数。独立显示和笔库的 281 个外部引用均在参考内核有定义。无新实机结果。见 [离线复核](../port/rebuild76/maintenance/board_history.py) 与 本地记录。
- [ ] 实现 SM7325 硬件 watchdog 和 IOWatchdog 用户态接口，完成启动、停止、超时与喂狗后启用 watchdogd。
- [x] ~~在系统开始关机时通知无线和手写笔线程。~~ 2026-12-23，独立分支 `build/shutdown-board-01` 的 [板级入口](../port/rebuild76/wifi/AthBoard.inc) 和 [笔线程](../port/rebuild76/pen/T733Pen.cpp) 已编译并与其他驱动共 55 个对象联合生成 ARM64 可重定位目标。回调不等待硬件和用户态，不改 UFS 与返回条件。
- [x] ~~核对 WPSS40 至 47 的两轮卸载和返回方式。~~ 2026-12-23，[离线复核](../port/rebuild76/wifi/review_shutdown.py) 核对一次本机关机与七次 USB 返回，全部保留槽记录均确认两轮卸载完成。USB 返回记录中有三次未收到最后一条结束记录。
- [x] ~~独立编译触屏与电池的关机通知和收尾。~~ 2026-12-23，设备 `0e08c78` 的 [两个工作线程](../package/T733WorkerStop.h) 只在系统关机时结束。各自屏蔽已归属的 GPIO81 和 54，触屏释放已接受的触点。笔接入 `6afbb54`、私有源 `9f29ba5`。55 个对象联合链接通过。旧日志不含新回调结果。
- [ ] 实测正在扫描时的本机关机。分别核对优先通知、无线排空与 PAS 6、笔电源归还、触屏与电池线程结果、两轮卸载和 UFS 同步后的平台复位。

当前电量显示可用，充电策略尚未接管。当前 PMGR 服务和暂停 watchdogd
解决了启动依赖，硬件电源后端与 watchdog 驱动仍按本清单推进。

- [x] ~~实测新 GPIO 电量计主机和关机通知。~~ 2026-12-23，WPSS50 以 50 kHz 运行，24 次采样无缺项。关机时触屏与电池线程在卸载之前均完成中断屏蔽。见 本地记录 和 `wpss50-retained.log`。

## 5. Wi-Fi 与蓝牙

- [x] ~~准备无线切换时的旧队列回收和丢包计数。~~ 2026-12-23，后续分支 `25dd6ea` 的 [队列](../port/rebuild76/wifi/AthNet.c) 等待收发回调完成后再清空旧槽。[接口](../port/rebuild76/wifi/AthIfnet.c) 分开报告链路关闭、无效长度或空指针、队列已满和过期报文。16 个桥接对象均已独立编译，298 个外部引用可解析。尚未上机，未确认地址分配失败的原因。
- [x] ~~按收发方向和失败原因区分地址报文交付。~~ 2026-12-23，[无线收发](../port/rebuild76/wifi/AthNet.c) 与 [状态解析](../port/rebuild76/wifi/wifi_status.py) 对应私有源 `e249227`。16 个桥接对象已编译，最长记录 216 字节。69 份历史快照中，WPSS39 有七份已关联，均无成功交付，旧计数没有区分方向。WPSS41 至 47 有 57 份接口已启用、双协议挂接，均未选网。见 本地记录，尚无新分类实测。
- [ ] WCN6750 Wi-Fi：电源/RPMh、WPSS 固件、SMEM/SMP2P、QMI/QRTR、SMMU/MSI 和数据队列。
- [ ] 接 XNU 网络数据路径和 WLAN 扫描、连接、认证及状态接口，保留本机校准输入。
- [x] ~~对照三份设备树核对蓝牙高速串口候选和共享资源。~~ 2026-12-23，[板级记录](../port/rebuild76/bluetooth/README.zh.md) 和 [解析工具](../port/rebuild76/bluetooth/bt_board.py)。hsuart0 为 SE7，CTS、RTS、TX、RX 为 GPIO28 至 31。BT_EN、SW_CTRL、WL_EN 对应 GPIO85、86、84。蓝牙和 Wi-Fi 都引用 smpb7、smpb1、smpb8。
- [x] ~~核对系统蓝牙服务的重复退出。~~ 2026-12-23，[进程记录](../port/rebuild76/maintenance/process_history.py) 复核 WPSS39 至 WPSS48。WPSS48 前 604068 字节中，320 次 `bluetoothd` 启动对应 320 条状态和信号均为零的进程退出记录，间隔中位数为 10.039 秒。一次异常发生在同 PID 的退出日志后。见 本地记录，实际退出原因待查。
- [x] ~~定位 21H461 蓝牙服务对地址和串口的检查。~~ 2026-12-23，[启动分支](../port/rebuild76/bluetooth/README.zh.md) 及 本地记录。常规路径在地址全零或串口与服务均缺失时可以状态 0 退出。WPSS47 至 WPSS49 的两个入口均无蓝牙设备树节点，实机所走分支待证实。
- [ ] 核实 WCN6750 蓝牙的 HCI 传输与启动顺序，接总线、流控、复位、睡眠、唤醒及系统接口。
- [x] ~~核对同机型的蓝牙串口描述和可用时钟组合。~~ 2026-12-23，[静态核对](../port/rebuild76/bluetooth/uart_evidence.py) 读取 Aloha `9e6cb5f1249d` 的三星 gts7fewifi DSDT、原厂内核配置和三个叠加树。BTH0 指向 UAR8，即 SE7，115200、8N1、硬件流控，GPIO85、31，INTID640。唤醒方式有差异。未确认实际 HCI 速率或协议。
- [x] ~~独立编译蓝牙控制脚和 AP 时钟表决的只读观察。~~ 2026-12-23，蓝牙 `22975d2` 的 [TLMM](../port/rebuild76/bluetooth/T733BtPins.inc) 和 [GCC](../port/rebuild76/bluetooth/T733BtVotes.inc) 复用设备 `67e2c38` 的现有映射。[无线线程](../port/rebuild76/wifi/AthBoard.inc) `012913a` 在三个阶段取样。未操作 SE7、供电和复位。见 本地记录，实机待核对。
- [ ] 协调 Wi-Fi 与蓝牙共用的供电和控制信号。

本机 Android 已识别 WCN6750，Wi-Fi 使用 ICNSS2 路径。第二项已在实机完成
固件启动和扫描。WPSS39 曾在用户选择开放网络后完成关联，未获 IPv4。
WPSS64 记录到两次本机选网，两次都关联并取得 IPv4。第一次观察到完整的 DHCP
发现、提供、请求和确认，第二次观察到请求和确认。外网可达性尚未验证。

## 6. S Pen、传感器与音频

- [x] ~~核对 W9021 接线和正常模式数据。~~ 2026-12-23，T733XXS9DYF1 的三份叠加树均为 SE13、`0x56`、GPIO52/53、低电平 IRQ39，GPIO38 为固件模式选择。见 [板级记录](../port/rebuild76/pen/README.zh.md) 与 [来源](../port/rebuild76/pen/NOTICE)。
- [x] ~~核对 TWRP 中的总线、设备节点和供电状态。~~ 2026-12-23 02:11，`a94000.i2c` 绑定 `i2c_geni`，`27-0056` 为未绑定驱动的 `w90xx`。三份叠加树里 `ldoc13` 唯一的 supply 引用为 `wacom_avdd-supply`。该次恢复环境于第 33.760190 秒关闭 `pm8350c_l13`，读数为 disabled、3300000 µV、0 用户。该值是电压配置，无法据此判断 iPadOS 交接时电压。
- [x] ~~编译正常地址读取、独立手写笔 HID、休眠与抬笔。~~ 2026-12-23，[W9021](../port/rebuild76/pen/W9021.cpp)、[笔线程](../port/rebuild76/pen/T733Pen.cpp)、[板级引脚](../port/rebuild76/pen/PenPins.inc) 和 [HID](../port/rebuild76/pen/T733PenHid.cpp) 对应 `a4766e6`。[I²C](../drivers/NativeGeniI2c/NativeGeniI2c.cpp) `3069b59` 提供开漏路径。七个 ARM64 对象的 283 个外部符号均在 WPSS45 参考内核中有定义。保留传感器原固件，未访问更新地址。
- [x] ~~实测引脚交接及地址无应答时回退。~~ 2026-12-23，WPSS46 的 [引脚检查](../port/rebuild76/pen/PenPins.inc) 报告 SE13 空闲、GPIO38 低、IRQ 和两线均高。FT8203 注册。笔的三次 32 字节纯读均在 `0x56` 收到 NACK，`error=-6 bus=3 hid=0`。两线已恢复，未写电源、FWE 或固件。
- [x] ~~核对 iPadOS 下的手写笔上电、量程和 HID 注册。~~ 2026-12-23，WPSS49 在使能 210.449 毫秒后首次读到 W9021。范围 26596 × 16622，压力 4095，双轴倾角 63，距离 255，IOHIDEventDriver 和 IRQ39 就绪。
- [ ] 实测真实笔输入的 IRQ、悬停、压力、倾斜、抬笔和笔迹效果。
- [x] ~~交叉核对笔用的实机 DT 和供电状态。~~ 2026-12-23 02:39，恢复环境中五个节点的 28 项属性与三份原厂叠加树逐项相同。`wacom_avdd-supply` 正确指向 `pm8350c_l13`，实际启用状态 disabled、模式 fast、0 用户，最小和最大均为 3300000 µV。见 本地记录 与 [资源读取](../port/rebuild76/pen/PenSupply.h)。
- [x] ~~核对本机传感器型号和原厂总线配置。~~ 2026-12-23，配对恢复环境报告 LSM6DSO 加速度及陀螺仪、AK09918 磁力计、VEML3235 主副光线。原厂 `kodiak_lsm6dso_0.json` 指定实例 1、静态地址 `0x6b`、I3C 地址 10、IRQ 103、轴向 `-Y,+X,+Z`。
- [x] ~~核对 ADSP 的板级资源并编译只读共享内存观察模块。~~ 2026-12-23，[传感器记录](../port/rebuild76/sensors/README.zh.md)、[设备树解析](../port/rebuild76/sensors/sensor_board.py) 及 [观察模块](../port/rebuild76/sensors/AdspSmem.cpp) 对应私有提交 `17576ed`。三份原厂叠加树均指向 `lcx.lvl` 和 `lmx.lvl`，内存起点 0x84700000，长度 0x4800000。两个 ARM64 对象尚未链接进候选镜像。见 本地记录 与 本地记录。
- [x] ~~核对只读固件目录中的 ADSP 装载布局。~~ 2026-12-23，[程序头核对](../port/rebuild76/sensors/recovery_adsp.py) `8b3a6cc` 从配对恢复环境的原厂只读挂载得到 36 个程序头。34 个装载段可重定位，32 个有数据的分片长度匹配。跨度 72 MiB，段间无重叠，预留区内入口有效。未确定实际变体或启动 DSP。
- [x] ~~用原厂签名固件完成 ADSP 启动、就绪确认、停止应答和平台释放。~~ 2026-12-23，WPSS76 的 [PAS 启停](../port/rebuild76/sensors/AdspPas.h) 和 [SMP2P](../port/rebuild76/sensors/AdspSmem.cpp) 为 `ff607f4`。同次启动中见双向内核条目和 16 KiB 接收队列。
- [x] ~~确认 ADSP 的 GLINK 版本协商、IPCRTR 通道和 SSC 服务公告。~~ 2026-12-23，WPSS77 的 [版本握手](../port/rebuild76/sensors/AdspLink.h) 与 WPSS78 的 [目录](../port/rebuild76/sensors/AdspDirectory.h) 确认版本 1、意向复用和唯一的 SSC 主版本 1。
- [ ] 核实 DSP 服务和采样通道，在 iPadOS 获取实际加速度，验证方向与自动旋转。
- [x] ~~核对原厂传感器服务声明、SUID 编号和注册配置入口。~~ 2026-12-23，WPSS79 返回后由 [只读筛选器](../port/rebuild76/stock-config/sensor_fields.py) `37c29a6` 确认 vendor 中的 sscrpcd 服务、传感器域、sns_reg_config 和 512/768 编号。
- [x] ~~核对左右功放、复位、控制总线及 QUAT TDM 接线。~~ 2026-12-23，[音频板级解析](../port/rebuild76/audio/audio_board.py) 和 [恢复环境核对](../port/rebuild76/audio/recovery_audio.py) 对应独立提交 `e36bdd6`。三份叠加树的 95 项属性已离线核对。I²C 18 上的 0x30 和 0x31 共用 GPIO6 和 55。RX、TX 端口为 36912 和 36913，实际槽数仍需核查原厂 mixer。见 [音频记录](../port/rebuild76/audio/README.zh.md) 和 本地记录。
- [ ] 双 CS35L45 扬声器：控制总线、功放固件/校准、LPASS/TDM、所需 ADSP/APR 服务与系统 PCM 输出。
- [ ] 按本机实际 codec 和录音路径接麦克风。

传感器型号以本机和原厂配置交叉核对。共用设备树中 disabled codec 节点不能证明本机已绑定该器件。板级输入入口为 [stock-hardware.toml](../package/stock-hardware.toml)
和 [firmware-inputs.toml](../package/firmware-inputs.toml)。

## 7. 异构调度、调频与整机休眠

- [x] ~~接三域 EPSS LUT、SDPM 投票、LMH 限制和 200 ms 在线 CPU 负载调频。~~ 2026-10-24，40c，实际频率和硬件周期计数一致。
- [x] ~~接 XNU perfcontrol 的每核 QoS、运行状态和调度延迟，由单一 EPSS worker 调整频率。~~ 2026-10-24，45c 构建、部署完成；[回调](../package/T733CpuPowerStartup.c)注册 v6 `oncore`、`csw` 和 `state_update`，只记录原子数据。[worker](../package/T733CpuPower.cpp)每 10 ms 消费需求，保留每 200 ms 更新一次的负载目标，等待本轮启动后的频率响应实测。
- [x] ~~修改 ADT、ArmCpu 和 XNU 集群配置，使用 Edge 建立 E0(CPU0..3)、P1(CPU4..6)、P2 prime(CPU7) 三调度集。~~ 2026-10-24，45c 构建、部署完成，三个 EPSS 域保持独立；实际线程放置与迁移待本轮启动采集。
- [x] ~~接 TSENS 温度限制并与硬件 LMH 上限合并。~~ 2026-10-24，[NativeQcomTsens](../drivers/NativeQcomTsens/NativeQcomTsens.cpp)与[T733Thermal](../package/T733Thermal.cpp)随 45c 部署，温度限制触发与解除待实测。
- [ ] 接 idle 和 CPU 上下线，完善 SM7325 PMGR 后端。
- [ ] 显示、触控、UFS 和 USB 各自恢复就绪后，接系统 suspend/resume、PDC 唤醒及驱动恢复顺序。

调频 worker 按实际运行 CPU 所属的 EPSS 域汇总需求，短峰保留约 30 ms，普通降频等待约 300 ms。
负载目标只在 200 ms 采样时重新计算；每次 10 ms 周期将它与调度需求取较高值，再应用 LMH 和温度上限。
`dvfs` 输出每核 class、QoS、延迟与域请求，同时输出 TSENS 温度和限制状态。

温度 worker 每 200 ms 采样。原厂 CPU trip 为 E 域 110 C、P 域 108 C，解除温度为 100 C；
本移植在达到 trip 时请求最低合法普通 LUT 档。初始化缺少有效温度、连续 1 秒无完整传感器覆盖时也请求最低档，
解除限制要求相关传感器全部有效且达到解除温度。共享 APC1 温度限制同时作用于 P1 和 prime 域。

45c 首次启动暴露 Edge 在目标调度簇尚未注册时访问空指针，45e 加入启动簇回退后进入用户空间。
八核已按 4+3+1 注册，perfcontrol 通知持续增加，两组 TSENS 有效掩码为 `7fff/0fff`。
该轮 CPU 分组温度最高 46.1/46.1/48.8 C，初始温度限制解除，实际过温尚未发生。
45e 随后出现软件入队期限混用导致的 UFS 超时；45f 已五阶段构建并完整写入 536870912 字节、sync 成功。
45f 实机累计完成 1213669 次 UFS 请求、失败和两类超时均为 0、峰值在途 16。
原生 debugserver 已完成 30 秒 CPU/线程/内存采集并正常 detach，产物为工作区 `out/t733-native-profile-45f/`。
运行证据见工作区 `notes/CPU_POWER_IMPLEMENTATION.md`、`notes/THERMAL_IMPLEMENTATION.md` 和 `notes/UFS_IMPLEMENTATION.md`。

## 8. GPU 和其余外设

- [x] ~~Adreno 642L供电/时钟、GMU/HFI和A660固件启动，GPU及LPAC独立SMMU context与启动页映射。~~ 2026-10-25，50a实机通过；Adreno6xx/NativeAdrenoA6xxPower.cpp、NativeAdrenoA6xxGmu.cpp、NativeAdrenoGpuContext.cpp。
- [x] ~~CP消费ME_INIT、PAS13认证、退出secure mode，以及内核scratch写入和fence回读。~~ 2026-10-25，50a记录RPTR12/12、14/14，scratch=0x6421cafe、fence1/1；NativeAdrenoService.cpp、NativeAdrenoA6xxZap.cpp。
- [x] ~~用户态经NativeAdrenoGpuPublished分配/映射BO、提交CP_MEM_WRITE、等待fence和回读。~~ 2026-10-25，50a四个值全部匹配、faults=0、t733-adreno退出0；tools/gpu/t733-adreno.cpp、NativeAdrenoUserClient.cpp。
- [x] ~~Turnip Vulkan离屏填充、计算着色器和三角形渲染。~~ 2026-10-25，50c记录fill_words=1024、compute_words=1024、triangle_pixels=512、other_pixels=0，stage=0、VkResult=0、compute_stage=0、render_stage=0、进程退出0；DeviceInfo flags=1、UBWC=3、swizzle=6、macrotile=0，见GPU实施证据。
- [x] ~~接NativeMetal与系统Metal合成。~~ 2026-10-25，51e实际提交，51j采样1509批全部完成；Adreno6xx/NativeAdrenoAccelerator.cpp、公共AdrenoMetal插件。
- [x] ~~接DPU直接扫描IOSurface，完成fence、双缓冲和vblank切换。~~ 2026-10-25，51j持续flip1200，用户确认无闪烁；NativeMobileDisplay/NativeDpuSurface.cpp、NativeLegacyDisplay.cpp。
- [x] ~~重构 BO 地址与物理范围管理、增量更新页表并复用完成的 BO。~~ 2026-10-27，54实测13,294次map平均56.4 us，单页58.4 us，用户确认明显流畅；[实现和数据](GPU_BO_54.md)。
- [x] ~~删除 GPU 提交、完成回收、DPU present 和一致性页表的驱动 CPU 缓存维护，普通 BO 统一 WB 硬件一致性。~~ 2026-10-28，源码实施见[删除记录](GPU_CPU_CACHE_REMOVAL_60.md)；构建状态单列，尚无本轮设备运行结果。
- [ ] 改善小 BO 复用、集中回收及首次 pipeline 创建。
- [ ] 改善Metal提交和显示等待开销，记录稳定帧率及正常关机结果。
- [ ] 摄像头和其他外设按实际使用需求分别实施。

50c实机证据为工作区 本地记录；
逐轮结果见GPU实施，LPAC与ZAP故障调查见
首次取指复核。
普通更新复用固定Data种子、容量和位置。

## 76b 本地独立测试版

- [x] ~~从第二项的 iPadOS 桌面经 USB 请求有序重启并回到 TWRP。~~ 2026-12-22，usbreturn02 完成一次实机验证。Data 卸载后，同端口 TWRP 的 ADB 预检通过，PMK8350 重启原因读回为 0。原版第一项未加入此功能。工作区源码见 [Return.h](../port/rebuild76/usb-return02/Return.h)、[本地组件生成脚本](../port/rebuild76/usb-return02/prepare.py) 和 [主机工具](../port/t733-return.py)。剩余 APFS 计数差异及 NVRAM 同步提示见 [实测记录](WPSS.md)。
- [x] ~~无线固件确认原厂频段规则与默认板级文件并发出初始化通知。~~ 2026-12-22，WPSS20 的 14 段应答和一次 FW_INIT_DONE 通过，停机及供电恢复后自动回到 TWRP。代码见 [BoardSession](../port/rebuild76/wifi/BoardSession.h)、[IPCRTR](../port/rebuild76/wifi/Ipcrtr.h)、[自动化](../port/rebuild76/wifi/cycle.py)。尚未验证射频、扫描和连接。
- [ ] 2026-12-22，WPSS21 从第二项启动后回到 UEFI，尚无可归因的系统日志。已停止重试，保留最后一次启动记录。常驻无线驱动和 USB 有序返回已通过离线联合链接及模拟，尚未注册实机启动入口。仍需核验 DMA 路由所有权、无线固件校准、被动扫描和本机选网。见[无线驱动状态与复现步骤](../port/rebuild76/wifi/README.zh.md)。

### 2026-12-22 SM-T733 菜单返回 TWRP

- [x] ~~通过 UEFI 主菜单 USB 串口请求进入 TWRP。~~ 延时读回版已完成一次 TWRP → UEFI → TWRP。USB 同端口、配对、启动会话变化、PMK8350 重启原因清零、原 RECOVERY 和 512 MiB 启动区读回均已核实。实现见工作区 core/package/UniXNUPkg/Library/UniXNULib/T733Recovery.c 和 T733UsbMenu.c。
- [ ] 实体菜单末项 Reboot to TWRP 独立实测及多轮稳定性验证。前一版曾返回菜单，原因尚未确定。

### 2026-12-22 WPSS22 和 WPSS23

- [x] ~~USB 接管后核验应用 SMMU 的全部 77 个路由槽。~~ WPSS22 两遍符合预期。Data 和 SpringBoard 启动，有序返回 TWRP，重启原因归零。串口首条 ufs 没有匹配应答，另行查验状态后才返回。见 [USB 观察器](../port/rebuild76/wifi/UsbRouteAudit.h) 和 [实测记录](WPSS.md)。
- [ ] WPSS23 只读核验 CB10 和 GPIO18/19。12:14:29 菜单重新枚举，无系统串口，已停止实测。通过菜单 USB 返回配对 TWRP 后只读取到 WPSS22 的日志。新菜单增加了只读 LAST 查询，尚未实机验证。无线资源分配、扫描、选网和联网仍待实机验证。

- [x] ~~验证 WPSS23 停测后的有序返回。~~ 在新版 LAST 菜单上启动原 WPSS23，CB10 根寄存器非零触发保护，确认系统和 UFS 正常后自动返回 TWRP。未运行 GPIO 采样或无线固件。见 [记录](WPSS.md)。

### 2026-12-22 WPSS24

- [x] ~~读取未路由的 CB10 至 CB12 及 GPIO18/19。~~ [观察器](../port/rebuild76/wifi/UsbWlanSurvey.h) 三次稳定。三个上下文未启用翻译且 VA64 为零，六个根寄存器均有非零低位。两个引脚都是低电平。未修改路由，未启动无线固件。
- [x] ~~电脑端延后关闭菜单串口，实测返回 TWRP 和启动第二项。~~ [主机脚本](../port/t733-menu.py) 和 [对照记录](WPSS.md)。未确定此前复位的唯一原因。USB 有序返回后核验 TWRP 和重启原因成功。
- [ ] 继续核验地址空间标识和映射所有权。无线扫描及本机选网仍待验证。

### 2026-12-22 WPSS25

- [x] ~~核实 USB 就绪和显示接管的顺序。~~ [三轮观察](../port/rebuild76/wifi/UsbWlanOwners.h) 在显示驱动接管前完成，不能用早期零使能掩码推断运行时无其他使用者。确认 UFS 采样锁忙后另行核对完整状态并有序返回。见 [实机记录](WPSS.md)。
- [ ] 核实显示接管后的已用上下文、USB/UFS 预留以及无线缓冲池。未验证射频、扫描、选网和联网。

### 2026-12-22 WPSS26

- [x] ~~显示接管后的上下文核对、USB/UFS 预留、无线私有缓冲区与页表准备及释放。~~ 三次读数一致，CB4 和 ASID 5 符合 DPU 配置。接管后首次核验并释放 44 MiB 内存池及 24 个表页。自动回到配对 TWRP，重启原因清零。见 [晚期采样](../port/rebuild76/wifi/UsbWlanLate.h)、[内存验证](https://github.com/Kosiou/unixnu-sm-t733/blob/fd52df133619c1bf373415d742e5ca830af62704/port/rebuild76/wifi/dma_dry.py) 和 [实测记录](WPSS.md)。
- [ ] CB10 未启用时根寄存器仍非零。需要核实转换格式和可恢复性，尚未把私有池接给无线设备，未验证扫描、关联和联网。

### 2026-12-22 WPSS27 停测及回退

- [x] ~~异常时停止并恢复已验证的 WPSS26。~~ 已回配对 TWRP，WPSS26 全量读回通过，BOOT、RECOVERY 均未变化。见 [恢复记录](WPSS.md)。
- [ ] CB10 切换后无法确认格式完整恢复。WPSS27 禁止再次部署。当前 ID0 仅支持一级转换，旧的汇总报告无法唯一确定失败字段。[离线复现](https://github.com/Kosiou/unixnu-sm-t733/blob/fd52df133619c1bf373415d742e5ca830af62704/port/rebuild76/wifi/WlanFormatTest.c) 及 [比较逻辑](../port/rebuild76/wifi/FormatReview.h) 已覆盖三种同码情形。无线芯片尚未接入 DMA，尚未实测扫描、选网和联网。

### 2026-12-22 WPSS28 读回差异

- [x] ~~隔离 CB10 初始化时的 TCR2 差异。~~ 三次预检通过，在未写 TTBR、未路由、无线处理器未启动时捕获到两个 TBI 位差异。存储复查通过后正常回到配对 TWRP。见 [记录](WPSS.md)。
- [ ] 验证独占 CB10 安装和释放映射后的状态，随后测试真实无线扫描及本机选网。

### 2026-12-22 WPSS29 映射周期

- [x] ~~独占 CB10 映射建立、停用及有序返回 TWRP。~~ 两个 TBI 位按实机读回严格校验，路由撤销后保留合法的一级停用格式，清空两根。USB、显示和存储通过检查。见 [记录](WPSS.md) 和 [测试实现](https://github.com/Kosiou/unixnu-sm-t733/blob/fd52df133619c1bf373415d742e5ca830af62704/port/rebuild76/wifi/BankCycle.inc)。
- [ ] 无线固件使用实际页表、被动扫描、本机选网和网络连通性仍需实测。

### 2026-12-22 WPSS30 停测

- [x] ~~固件和应用 SMMU 在同一次实机启动中完成初始化及无线映射发布。~~ PAS 1/2/5 返回成功，驱动启动了总线。没有证据表明数据包已成功收发。
- [ ] **禁止再次启动 WPSS30 第二项。** 启动中出现 EPROTO，未确认队列停止、PAS 停机、降档或解映射。请正常关机，勿强制重启。参见 [实机记录](WPSS.md)。扫描、选网、关联、DHCP 均未通过。
- [x] ~~离线复现启动中收到 OFF 后过早退出。~~ 完成队列握手的仿真和 ARM64 链接通过。实测仍需确认。参见 [停机流程](../port/rebuild76/wifi/AthRunner.h)。

### 2026-12-22 WPSS31 离线候选

- [x] ~~修订启动异常的排空分支，加入不记录原始消息的错误分类，完成离线构建与逐文件核验。~~ 详见 [离线记录](WPSS.md)。
- [ ] 等待 WPSS30 正常关机并重新进入配对 TWRP 后验证。尚无 WPSS31 实机结果。
- [x] ~~2026-12-22 完成 WPSS31 六种启动和停止时序的离线回放，以及启动失败后的只读清理记录复核。~~ 见 ../../rebuild76/wifi/AthProvisionTest.cpp 和 ../../rebuild76/wifi/review_stop.py。WPSS30 实机记录仍无法确认排空和停机，未新增实机通过项。
- [x] ~~2026-12-22 修正扫描列表重复读取时测量时间不变的问题，离线站点层及 IO80211 测试通过。~~ 见 ../../rebuild76/wifi/AthStation.c、AthStationTest.c、AthAppleTest.inc。仅后续构建使用，未写入 WPSS31。

### 2026-12-22 WPSS32 实机与 WPSS34 离线候选

- [x] ~~验证无线启动失败后的有序停机。~~ WPSS32 在 HTC 握手时报告至少 8 次未知访问和 EPROTO，随后排空队列、完成 PAS 6、恢复供电并解除映射。见 [启动流程](../port/rebuild76/wifi/AthRunner.h) 和 [记录复核](../port/rebuild76/wifi/review_stop.py)。未达到扫描阶段。
- [x] ~~定位返回 TWRP 时 launchd 异常。~~ WPSS32 在首轮卸载 Data 后卸载 SystemCryptex，PID 1 缺页并触发 panic。见 [关机复核](../port/rebuild76/wifi/review_shutdown.py)。[系统卷补丁](../patches/t733-xnu/native-t733-systemos-shutdown.patch) 已加入 `series`、`additions.list` 并进入 WPSS34 构建。
- [x] ~~完成 WPSS34 离线核验。~~ 包含 [WCN6750 队列重绑定](../port/rebuild76/wifi/ath11k-t733.patch)、[configd 受限读取](../port/rebuild76/wifi/DISCOVERY-21H461.zh.md) 和 [只读无线状态](../port/rebuild76/wifi/wifi_status.py)。WPSS33 仅离线构建。保留默认 76b。
- [ ] 验证 HTC 握手、扫描、本机选网、关联、IP 配置、实际联网和两轮卸载。以 [实机记录](WPSS.md) 为准。

### 2026-12-22 WPSS35 离线候选

- [x] ~~修复 Wi-Fi 关联期间断开请求被拒绝的问题。~~ [AthStation.c](../port/rebuild76/wifi/AthStation.c) 对未派发和执行中的关联请求分别处理。标准和扩展 SET 22、取消及再次连接的模拟通过。
- [x] ~~将无线停止报告排在 USB 返回确认之前。~~ 见 [AthCycle.h](../port/rebuild76/wifi/AthCycle.h) 和 [AthBoard.inc](../port/rebuild76/wifi/AthBoard.inc)。WPSS35 已构建并离线读回。WPSS34 未刷写。
- [x] ~~验证无线服务与有序返回。~~ 2026-12-22，在 WPSS37 建立实际无线服务后完成，见下文。

### 2026-12-22 WPSS36 启动阶段

- [x] ~~确认 WPSS30 和 WPSS32 在挂载 Data 之前打开交换文件失败。~~ 两次均在第 47 秒报告只读错误。见 [日志复核](../port/rebuild76/wifi/review_swap.py)。
- [x] ~~在可写 Data 的挂载验证结束后才允许创建交换文件和探测临时文件。~~ [XNU 补丁](../patches/t733-xnu/native-t733-defer-swap-until-data.patch) 已加入 `series` 和 `additions.list`。已核对 WPSS36 实际清单、目标文件与离线镜像。WPSS35 未刷写。
- [x] ~~实机复核早期错误、无线扫描和两轮卸载顺序。~~ 2026-12-22，在 WPSS37 上复核，见下文。

### 2026-12-22 WPSS37 无线并发与关机复核

- [x] ~~允许状态读取期间断开，保护正在枚举的扫描结果。~~ 见 [AthApple.c](../port/rebuild76/wifi/AthApple.c) 和 [并发回放](../port/rebuild76/wifi/AthAppleTest.inc)。
- [x] ~~修正快速重连通知次序，断开时等接收与发送回调退出。~~ 见 [AthNet.c](../port/rebuild76/wifi/AthNet.c) 和 [队列回放](../port/rebuild76/wifi/AthNetTest.c)。两组并发回放各通过 150 轮 ASan/UBSan 和 20 轮 ThreadSanitizer。
- [x] ~~复核 92 项 XNU 补丁、ARM64 目标文件和离线镜像。~~ 保留 76b 默认项。WPSS36 未刷写。[关机复核](../port/rebuild76/wifi/review_shutdown.py) 另列卸载失败次数、忙重试与超时。
- [x] ~~实机从 WPSS32 更新并读回完整启动区。~~ 2026-12-22，启动区 512 MiB 读回通过。TWRP、UEFI 和 XNU 在同一端口枚举，主机接口授权为 1，串口可用。见 [安装和采集](../port/rebuild76/wifi/cycle.py)。
- [x] ~~确认 HTC、被动扫描和设置页列网。~~ 2026-12-22，首轮扫描在 20 个信道发现 15 个接入点。用户确认能列网，选择免密码热点时提示无法加入。此版仅支持 WPA2-PSK。见 [硬件记录](../port/rebuild76/wifi/README.zh.md)。
- [x] ~~确认早期只读错误未复现，实机有序返回 TWRP。~~ 2026-12-22，交换文件挂载前后均未见创建错误。无线正常停机。保留日志 273 个完整槽，零写错误，确认 Data 在第一轮卸载，SystemCryptex 在挂起 PID 1 后第二轮卸载。两轮均结束，无失败、超时或启动进程崩溃，重启原因清零。见 [保留日志检查](../port/rebuild76/wifi/last-boot.py)。
- [ ] 尚未确认实际换页 I/O。另有一次 gamed 异常发生在无线驱动启动前，之后该进程重新启动。

### 2026-12-22 WPSS38 普通开放网络

- [x] ~~处理开放热点的 SET 20 和 GET 2，检查安全类型。~~ [本机请求](../port/rebuild76/wifi/AthApple.c) 和 [站点](../port/rebuild76/wifi/AthStation.c) 对已交付的热点复核安全类型、身份和信道。拒绝将加密网络当作普通开放网络。
- [x] ~~适配关联帧与授权，验证错误清理。~~ [驱动补丁](../port/rebuild76/wifi/ath11k-t733.patch) 和 [离线回放](../port/rebuild76/wifi/station-fixture.py) 覆盖开放和 WPA2-PSK 两条路径。只读报告加入请求次数、最近完成的阶段和 errno。见 [当前记录](WPSS.md)。
- [x] ~~核对 92 项 XNU 补丁、31 个组件及双入口镜像。~~ 设备标签 `build/wpss38` 对应 `ad3dc84`，私有无线源码快照为 `e1d459a`。默认 76b 保留。
- [x] ~~实机更新并验证扫描和存储状态。~~ 2026-12-22，512 MiB 启动区读回正常，BOOT、RECOVERY 保持不变。20 个信道发现 18 个接入点。首次 UFS 只读查询提示锁忙，后续独立快照健康。启动时未复现早期交换文件和 gamed 异常。见 [实机记录](../port/rebuild76/wifi/README.zh.md)。
- [x] ~~实机定位选网同步拒绝并复核有序返回。~~ 2026-12-22，最后一次 SET 20 在查找时返回 EADDRNOTAVAIL。同名接入点触发拒绝，关联尚未排队。实机返回配对 TWRP 后复核了 509 个完整保留槽，两轮卸载均结束，未见失败、超时或 panic。见 [无线记录](../port/rebuild76/wifi/README.zh.md)。

### 2026-12-22 WPSS39 同名网络

- [x] ~~修复未指定 BSSID 时一律拒绝多个同名接入点。~~ [AthStation](../port/rebuild76/wifi/AthStation.c) 从同代已返回结果中选择一台信道和安全类型匹配的接入点。显式 BSSID 保留。[本机请求](../port/rebuild76/wifi/AthApple.c) 和 [只读状态](../port/rebuild76/wifi/wifi_status.py) 可区分查找、认证和关联结果。
- [x] ~~修复创建和绑定信道失败时读取空指针。~~ [驱动补丁](../port/rebuild76/wifi/ath11k-t733.patch) 经 [主机回放](../port/rebuild76/wifi/StationFrameTest.c) 复现及复核。接口、收发并发和 ARM64 链接检查通过。
- [x] ~~核对 WPSS39 双入口镜像与组件。~~ 设备标签 `build/wpss39` 对应 `ad3dc84`，无线源码快照为 `2ee2dfe`。共 92 项 XNU 补丁、31 个组件，保留 76b 默认入口。见 [构建记录](WPSS.md)。
- [x] ~~实机从 WPSS38 升级，验证 UFS、启动和无线扫描。~~ 2026-12-22，512 MiB 读回通过，BOOT、RECOVERY 保留。USB 授权正常。首轮 20 个信道发现 16 个接入点，UFS 新快照无超时、重置和写错误。见 [实机记录](../port/rebuild76/wifi/README.zh.md)。
- [x] ~~验证免密码同名网络认证及关联。~~ 2026-12-22，WPSS39 两次请求均成功关联，第一次随后断开。第二次持续六分钟以上观察到链路有效，设置页仍在转圈，未取得 IPv4 地址。见 [选网与收发记录](../port/rebuild76/wifi/README.zh.md)。
- [x] ~~验证已关联后的有序停机。~~ 2026-12-22，第二次关联维持超过 12 分钟后返回配对 TWRP。串口及 489 个完整保留槽确认两轮卸载完成，无 panic 或写错误。见 [关机复核](../port/rebuild76/wifi/review_shutdown.py)。

### 2026-12-22 WPSS40 系统网络接口发现

- [x] ~~增加 BSD 无线接口的用户态兼容匹配。~~ [XNU 补丁](../patches/t733-xnu/native-t733-wlan-discovery.patch) 已列入 [series](../patches/t733-xnu/series) 和 [additions.list](../patches/t733-xnu/additions.list)。[无线接口](../port/rebuild76/wifi/AthRegistry.cpp) 使用 IOServiceCompatibility，不重复注册网络类。设备标签 `build/wpss40` 对应 `bdde11c`。实际清单第 76 项和 ARM64 调用点已核对。
- [x] ~~区分协议挂接和数据收发错误。~~ [AthIfnet](../port/rebuild76/wifi/AthIfnet.c) 报告接口与协议状态。[AthNet](../port/rebuild76/wifi/AthNet.c) 分别记录驱动发送失败和向系统交付失败。见 [验证记录](../port/rebuild76/wifi/README.zh.md)。
- [x] ~~核对 WPSS40 双入口镜像。~~ 2026-12-22，93 项补丁、31 个组件和 512 MiB FAT 读回均通过。默认 76b 保留。见 [构建记录](WPSS.md)。
- [x] ~~核对 WPSS40 启动区实机读回，定位 GPU 启动中断。~~ 2026-12-22，BOOT、RECOVERY 保留，USB 授权和存储新报告正常。ZAP 阶段 2 的请求连续中断 16 次，尚未完成。无线未上电，未发出远程返回请求。见 [实机记录](../port/rebuild76/wifi/README.zh.md)。
- [x] ~~复核 WPSS40 手动正常关机。~~ 2026-12-22，串口及 322 个保留槽均显示 Data 和 SystemOS 分两轮卸载完成，无崩溃、写错误或超时。配对 TWRP 重启原因读回 0。见 [关机和暂停记录](WPSS.md)。

### 2026-12-22 WPSS41 无线协议与 USB

- [x] ~~修复 GPU 固件续执行与忙重试共用上限的问题。~~ [A642L 驱动](../drivers/Adreno6xx/NativeAdrenoA6xxZap.cpp) 提交为 `abb0b94`。实机 ZAP 初始化续执行 15 次后完成，未触发忙重试。尚未观测到超过 16 次的请求。
- [x] ~~验证条件编译的无线发现回调与双入口镜像。~~ [设备补丁](../patches/t733-xnu/native-t733-wlan-discovery.patch) 保留在现有清单第 76 项。设备标签 `build/wpss41` 对应 `8c97db1`，私有源码为 `0f868e4`。共 93 项补丁、31 个组件，默认 76b 保留。见 [构建记录](WPSS.md)。
- [x] ~~实机更新并确认接口发现和协议挂接。~~ 512 MiB 读回通过，BOOT 与 RECOVERY 保留。Data 与系统服务启动，UFS 队列正常。首轮 20 个信道发现 20 个接入点。[无线接口](../port/rebuild76/wifi/AthIfnet.c) 报告 BSD up、running、inet 和 inet6 均为 1。configd 匹配计数见 [实机记录](../port/rebuild76/wifi/README.zh.md)。
- [x] ~~确认本次临时串口权限与定位开头丢失。~~ [USB 检查](../port/t733-usb-status.py) 确认 UEFI 和 XNU 串口均获当前用户读写权限。两次状态报告的设备发送位置比主机采集位置多 11259 字节，另有 44 字节因日志写入竞争丢弃。
- [x] ~~确认 WPSS41 关机与日志起点。~~ 23:36 返回配对 TWRP，414 个保留槽确认无线停机和两轮卸载完成，无写错误、超时或 panic。第 0 槽确认主机开头缺 11259 字节。见 [实机记录](../port/rebuild76/wifi/README.zh.md)。

### 2026-12-22 WPSS42 USB 日志首段

- [x] ~~让串口在主机配置 tty 后开始发送，隔离不同打开会话的命令片段。~~ [CDC 驱动](../drivers/NativeUsbDebug/native_usb_debug.c) 在 DTR 上升沿预留 150 毫秒，不延迟通知、收命令、ECM 和紧急输出。设备提交 `8d04c64`。
- [x] ~~消除 USB 和保留日志读取时占用写入锁的问题。~~ [日志缓冲区](../drivers/NativeUsbDebug/native_usb_log.c) 分开记录预留与发布位置，用原子字节和覆盖检查保护独立读者。并发写者争用仍计入 dropped。
- [x] ~~核对构建输入、离线镜像和实机读回。~~ 私有源码 `9606da4`，93 项补丁、31 个组件，默认项仍为 76b。北京时间 23:46:41 单次记账，512 MiB 启动区实机读回通过，BOOT 和 RECOVERY 未变。见 [实机记录](WPSS.md)。
- [x] ~~确认实机串口起点和双向计数。~~ [主机只读检查](../port/t733-usb-status.py) 对照 295 个保留槽，主机已收的 344066 字节从第 0 字节开始一致。两次状态查询均无额外回显、丢弃、覆盖、USB 恢复或失败。
- [x] ~~核对无线停机与关机尾部。~~ 41 次扫描、766 条结果，未选网。23:58 返回配对 TWRP。USB 先停止输出，保留日志确认 Data 和 SystemCryptex 依次完成卸载。见 [无线记录](../port/rebuild76/wifi/README.zh.md)。

### 2026-12-23 WPSS43 无线配置、GPU 续执行和串口

- [x] ~~确认 GPU 固件能在旧版上限后完成。~~ [ZAP 驱动](../drivers/Adreno6xx/NativeAdrenoA6xxZap.cpp) 的 42000201 请求经 16 次续执行，在第 17 次调用成功。无设备忙重试，GPU 状态为 7，ZAP 为 6。
- [x] ~~实测媒体查询和角色发布的先后顺序。~~ [接口](../port/rebuild76/wifi/AthIfnet.c) 和 [地址计数](../port/rebuild76/wifi/AthAddress.h) 采用私有快照 `1f904e5`，设备为 `8d04c64`。实机启动区读回通过，首轮 20 个信道 19 个接入点。configd 首批 11 次查询中有 10 次早于无线服务注册。尚无选网。见 本地记录 和 [系统发现记录](../port/rebuild76/wifi/DISCOVERY-21H461.zh.md)。
- [x] ~~复查双向串口。~~ [主机采集](../port/t733-usb-status.py) 从 Darwin 版本行开始。两次报告起点分别为 258386 和 311941，设备发送与日志位置均吻合，接收和主机写入也一致。未见丢弃、覆盖或 USB 错误。
- [x] ~~确认 WPSS43 有序停机和关机尾部。~~ 北京时间 00:15:51 发出一次返回请求。串口与 214 个保留槽均确认两轮卸载完成，主机收到的 324300 字节从偏移 0 起全部一致。配对 TWRP 重启原因清零。

### 2026-12-23 WPSS44 无线接口发布和配置服务

- [x] ~~在 BSD 挂接前完成无线接口的同步匹配。~~ [控制器](../port/rebuild76/wifi/AthController.c)、[接口服务](../port/rebuild76/wifi/AthRegistry.cpp) 和 [收发队列](../port/rebuild76/wifi/AthNet.c) 对应私有快照 `c1d0006`。设备为 `8d04c64`。93 项补丁和 31 个组件。实机读回 512 MiB，默认 76b、BOOT 和 RECOVERY 保留。
- [x] ~~实测配置服务和无线管理服务读取接口角色。~~ 首批媒体查询的提前次数由 WPSS43 的 10/11 降到 0/13。configd 和 wifid 各获得 3、12 次非空角色引用，configd 的 GET 12 成功 2 次。IPv4 和 IPv6 协议均挂接。首轮覆盖 20 个信道、18 个接入点，00:39:03 累计 54 次扫描、1033 条交付。未选网。见 [发现记录](../port/rebuild76/wifi/DISCOVERY-21H461.zh.md) 和 本地记录。
- [x] ~~复查 USB、固件和桌面。~~ XNU 首包延迟 134.79 毫秒，00:27:09 和 00:34:10 的收发偏移均吻合，未见丢弃、覆盖、恢复或失败。GPU 固件在第 18 次调用成功。桌面与网络服务正常启动，未见交换文件创建错误。
- [x] ~~确认 WPSS44 有序关机和较长采集的重叠范围。~~ 00:54:16 末次为 96 次扫描、1820 条交付，未收到选网。00:54:24 发出返回请求。[主机采集](../port/t733-usb-status.py) 与保留槽均确认无线停机、第一轮卸载 Data、挂起 PID 1 后第二轮卸载 SystemOS，无卸载超时或异常。保留槽 349 至 857 可复核主机采集末尾的 114811 字节，逐字节一致。

### 2026-12-23 WPSS45 连接状态和无线反馈

- [x] ~~接通并发状态读取、确认失联后的异步清理和无线发送反馈。~~ [连接管理](../port/rebuild76/wifi/AthStation.c)、[Scion 适配](../port/rebuild76/wifi/ath11k-t733.patch) 和 [诊断](../port/rebuild76/wifi/AthDiagnostics.c) 对应私有源码 `e0b99e9`，设备 `8d04c64`。核对 44 项导入、两处断线通知及三处发送反馈调用。实际采用 93 项补丁和 31 个组件。
- [x] ~~确认实机写入和首轮扫描。~~ 01:03:39 单次记账，512 MiB 启动区读回一致，保留默认 76b、BOOT 与 RECOVERY。GPU 固件完成 13 次续执行，桌面及两个网络服务启动。无线首次扫描覆盖 20 个信道和 20 个接入点。配置服务首批 13 次媒体查询无提前调用。双协议挂接，01:08:55 已交付 433 条结果。见 [接口](../port/rebuild76/wifi/AthIfnet.c) 和 本地记录。
- [x] ~~复核 WPSS45 两次串口状态和命令应答。~~ [本地复核工具](../port/t733-usb-status.py) 对照收包事件。01:06:52 与 01:11:57 两次三方发送位置分别为 257761、309154 字节，反向分别为 25、48 字节，丢弃、覆盖、恢复和失败均为 0。两次 status 的 USB 行分别在约 12.52、1.16 毫秒收齐。
- [x] ~~核对 WPSS45 末次无线计数、返回和保留日志。~~ 02:03:33 查询累计 179 次扫描、3369 条结果，媒体查询提前次数 0/26。02:03:45 有序返回，串口和保留槽均确认无线停机、第一轮卸载 Data、挂起 PID 1 后卸载 SystemOS，未见失败或超时。18 条命令全部找到应答。运行 3505 秒写入 1739 槽，保留 1230 至 1738 槽，主机采集末尾 235007 字节逐字节一致。见 [复核工具](../port/t733-usb-status.py) 与 本地记录。
- [x] ~~修正恢复环境按固定设备号判断挂载的误报。~~ 02:04 的 `259:18` 为已挂载的 `sda25` metadata，`sda34` 为 `259:37`，唯一上层设备 `dm-4` 为 `253:4`。原预检停止，未再发重启请求。恢复工具 和 [安装器](../port/rebuild76/wifi/auto-kit.py) 现核对分区名称、边界、设备节点、sysfs、映射关系及两个挂载表。重新只读核对通过，重启原因归零。
- [ ] WPSS45 未收到选网请求。仍需在后续版本用户选网后验证 [反馈计数](../port/rebuild76/wifi/wifi_status.py)、系统分配地址、实际通信和断线清理。

### 2026-12-23 WPSS46 串口、无线与新输入板

- [x] ~~部署新增手写笔和背光控制的第二入口。~~ [构建](../port/rebuild76/wifi/radio_build.py) 使用私有源 `c061e06`、设备 `4809fa8`、笔 `a4766e6`，93 项补丁、31 个组件。02:16:26 单次记账，512 MiB 启动区读回一致，保留 76b、BOOT 和 RECOVERY。ZAP 续执行 17 次后成功，Data 与桌面正常启动。
- [x] ~~复核两次双向计数与首次扫描。~~ [只读采集复核](../port/t733-usb-status.py) 两次发送位置为 260989、310759，反向为 25、40 字节，设备和主机一致，无丢弃、覆盖、恢复和失败。首轮 20 个信道、18 个接入点。02:24:46 媒体提前调用为 0/26，双协议已挂接，未选网。
- [x] ~~核对 12 次命令应答、停机和两轮卸载。~~ 02:37:35 累计扫描 72 次、1232 条结果，无选网。02:37:42 [单次返回](../port/rebuild76/wifi/return_after_stop.py)，串口确认无线停机、卸载 Data、挂起 PID 1 再卸载 SystemOS。最后的卸载结束标志仅见于保留槽。写入 583 槽、保留 509 槽，主机末尾 132213 字节一致。恢复环境预检通过。

### 2026-12-23 WPSS47 手写笔供电交接

- [x] ~~接入无线工作线程串行读数和地址拉低检查。~~ [无线入口](../port/rebuild76/wifi/AthBoard.inc) 与 [手写笔](../port/rebuild76/pen/T733Pen.cpp) 对应私有源 `19abd0f` 和笔 `500dba7`。仅以 TCS1 高位空槽读取，未申请电压。无线核心库与 WPSS46 相同。
- [x] ~~实测专用资源和无应答时的总线电平。~~ 02:46:28 单次记账，启动区完整读回相符，默认 76b、BOOT 和 RECOVERY 不变。02:49:15 [供电观察](../port/rebuild76/pen/PenSupply.h) 确认唯一 `ldoc13` 位于 `0x41500`，7 次命令全部完成清理。ARC 对照 2、2、3、2，笔电源请求为 3000 mV、关闭、模式 7。三次地址阶段 SDA、SCL 分别拉低 4、10 次，未漏读低电平，结束后双高，仍无应答。
- [x] ~~复核双向串口和有序退出。~~ [采集复核](../port/t733-usb-status.py) 两次核对为 259998、309765 字节，反向 25、32 字节。9 次查询均有应答，设备保留 283 槽，与主机采集的 338928 字节从偏移 0 起完全一致。02:57:31 扫描 42 次、交付 744 条，未选网。02:57:40 有序返回，无线停机和两轮卸载完成。

### 2026-12-23 WPSS48 申请笔供电

- [x] ~~核对实机安装及启动。~~ 03:06:37 记账，启动区 512 MiB 完整读回相符，保留默认 76b、BOOT、RECOVERY。菜单和 XNU 串口权限已恢复，03:49 被动采集已达 524435 字节。
- [x] ~~实现专用 active 请求与反向归还。~~ [电源](../port/rebuild76/pen/PenSupply.h)、[启动和退出](../port/rebuild76/wifi/AthCycle.h) 对应私有源码 `06353e6`、笔 `84b2aa2`。第二项 `t733-pen=2` 只允许已确认的地址、3000 mV、关闭、模式 7 的初值。四个独立写位置用于选择 3300 mV、开、关、还原 3000 mV。占用、完成和清理均须核对。
- [x] ~~记录 WPSS48 的实际中止状态。~~ 唯一 `ldoc13` 地址和初值通过检查。3300 mV 回复为 `0x80000ce4`，其中低 13 位为 3300。旧代码比较整字，在使能前中止；回退独立读回 `0x80000bb8`，低 13 位为 3000。没有发送使能写入，I²C 和 HID 未启动。7 条命令均完成清理，软件报告 `safe=0`，未达到 `return_ready`，也没有发送返回命令。07:42 由平板正常关机。串口原始记录为 本地记录。

- [x] ~~实测双向串口和存储队列。~~ 04:07 经 [采集服务](../tools/t733-usb-console.py) 单次查询，ping 和 status 均有应答。内核发送、主机偏移、日志位置同为 640458 字节，主机写入和设备接收均为 13 字节。丢弃、覆盖、恢复、失败及 UFS 写错误均为 0。

### 2026-12-23 WPSS49 笔供电回复解析

- [x] ~~按 VRM 参数位宽解码并核对内核产物。~~ 私有源 `bef16ff`、[手写笔电源](../port/rebuild76/pen/PenSupply.h) `52972e4`。原始响应保留用于判定新鲜度，电压、使能、模式分别取低 13、1、3 位。双入口本地回读通过。
- [x] ~~实测笔供电、休眠、归还和系统有序退出。~~ 2026-12-23，WPSS49 由 3000 mV 关闭切换至 3300 mV 启用。地址 0x56 首次应答，固件 406d，休眠状态 3、错误 0。退出前关闭并独立读回 3000 mV，全部 11 次事务均清理。未观察到书写。
- [x] ~~核对无线、USB 和卸载记录。~~ 2026-12-23，WPSS49 的 PAS 1、2、5、6 成功，15 次扫描交付 222 条结果，未选网。7 条 USB 指令均有应答，UFS 峰值 15，完成 315614，未见错误。单次有序返回后重启原因清零，保留日志完整覆盖串口的 280094 字节并补齐第二轮卸载结束。
- [x] ~~核对恢复环境中的音频槽位、蓝牙和传感器配置。~~ 2026-12-23，默认 QUAT RX 为 2 声道，TX 为 4 声道，格式 S24_LE。QUAT 活动态的四个引脚引用值有变化，所指的节点、顺序和配置相同。SE7 串口已注册，蓝牙电源与功放驱动均未见绑定。

- [x] ~~按同一设备树上的实际目标核对 QUAT 引脚。~~ 2026-12-23，配对 TWRP 复核 151 项通过，含 8 组引脚。见 [恢复工具](../port/rebuild76/audio/recovery_audio.py) `2df3d85` 和 本地记录。

### 2026-12-23 WPSS50 独立整核和实机

- [x] ~~从 WPSS49 单次升级并完成实机读回。~~ 2026-12-23，设备 `8f31700`、私有源 `2f92733`、安装工具 `beb6bcc`。保留默认 76b、BOOT 与 RECOVERY，实际 93 项补丁和 31 个组件。本段其余证据均在 `work/wpss50/logs/`。
- [x] ~~核对 HID 匹配、触控释放和显示。~~ 2026-12-23，W9021 首次读取成功，8 个 HID 字段均匹配，IRQ39 就绪。未见书写事件。熄屏亮度归零，触控释放已确认。笔在停机前归还电源，11 次事务均已清理。见 `wpss50-{touch,display,pen}-final.json` 和 `wpss50-pen-return.json`。
- [x] ~~确认无线扫描、串口完成字节和四段 UFS。~~ 2026-12-23，首轮 20 个信道、18 个接入点，累计 14 次扫描交付 238 条结果。未选网。CDC 完成位置 262197，无遗漏或重传。UFS 三次报告均健康。系统自主有序返回，两轮卸载完成。见 `wpss50-{network,ufs}-final.json`、`wpss50-retained-usb.json` 和 `wpss50-retained.log`。
- [x] ~~核对 ADC7、ADSP 和蓝牙现状。~~ 2026-12-23，ADC7 为本端 APID 101，GPIO4 写入归属 EE2。ADSP 共享区 192 KiB、TX 16 KiB、无 RX 或 SMP2P 发布。未确认音频或传感器服务。无线启停前后 SE7 时钟表决均关，BT_EN 一直为低，WL_EN 与 SW_CTRL 随无线启停变化。见 `wpss50-board-final.json` 和 `wpss50-shutdown-live.log`。

### 2026-12-23 WPSS51 自动返回

- [x] ~~减小 UFS 诊断偶然锁忙的影响，区分无线未启动和已停机。~~ 2026-12-23，[UFS 队列](../drivers/NativeUfs/RuntimeQueue.h) 同次查询至多尝试 16 次。仅在线程可恢复中断时在锁外短等。[无线板级逻辑](../port/rebuild76/wifi/AthCycle.h) 新增供电请求之前的退出证据。本次没有触发故障返回。
- [x] ~~核对实机启动、返回和两轮卸载。~~ 2026-12-23，串口从内核首行起的全部 280360 字节与保留区一致，7 次命令均有应答。扫描 14 次、交付 225 条结果、未选网。三份 UFS 完整健康，最终 315633 次请求全部完成。笔电源已关闭并复原，触控已释放，重启原因 0。见 本地记录 和 `wpss51-retained.log`。

### 2026-12-23 WPSS52 单次转换

- [x] ~~核对新 SPMI 与 ADC7 接入、实机 USB 和存储。~~ 2026-12-23，SPMI `fb9c299`、SM7325 `5e760b4`、设备 `7744de6`、ADC7 `dbc4bf0`、私有源 `3c1d0c7`。默认入口未变。串口从内核首行起共 281208 字节与保留区一致。UFS 三次均健康。温度偏差见第 4 节。
- [x] ~~核对笔归还和有序重启。~~ 2026-12-23，HID 就绪，未见书写输入。笔供电关闭并恢复 3000 mV，触控已释放，电池 IRQ 已屏蔽。无线扫描 13 次，交付 224 条结果，无选网。两轮卸载结束，66 槽无写错误。见 本地记录 和 `wpss52-retained.log`。

### 2026-12-23 WPSS53 引脚读回和自主重启

- [x] ~~核对热敏引脚的实际模式及蓝牙时钟。~~ 2026-12-23，[ADC7](../port/rebuild76/adc7/Adc7Observe.cpp) 见 GPIO2 和 3 均为普通输入，只有 GPIO2 仍使能下拉，GPIO4 未访问。电芯 20.2 °C，0x14a 表值 50.8 °C 与恢复环境的充电器缓存 21.7 °C 不符。[SE7](../port/rebuild76/bluetooth/T733BtVotes.inc) 在三个阶段根时钟及分支均关。见 本地记录、`wpss53-shutdown-live.log`。
- [x] ~~核对桌面、扫描、存储和有序重启。~~ 2026-12-23，12 次无线扫描、216 条结果，未选网。最终 UFS 315263 次均完成。7 条串口指令都有应答，282687 字节与保留区一致，64 槽无写错误。两轮卸载成功。[返回流程](../port/rebuild76/wifi/return_after_stop.py) 走正常路径，未实测控制器未启动的异常分支。见 本地记录 和 `wpss53-retained.log`。

### 2026-12-23 WPSS54 充电温度引脚与 ADSP 电源表

- [x] ~~核对首次充电器高阻采集与 DSP 档位。~~ 2026-12-23，[GPIO2](../port/rebuild76/adc7/Adc7Observe.cpp) 和 [ARC](../port/rebuild76/sensors/AdspObserve.cpp) 在实机核对，ADC7 10 次 EOC 且已恢复，两路 LPI 资源均为 7 档，下标 6 对应 384。未启动 ADSP。
- [x] ~~核对无线、USB 与自主返回。~~ 2026-12-23，扫描 14 次、交付 234 条，未选网。UFS 317282 次全部完成。7 条串口命令有应答，282446 字节全部匹配，64 槽无写错误。两次卸载均成功。见 本地记录 及 `wpss54-retained.log`。

### 2026-12-23 WPSS55 电芯温度周期更新

- [x] ~~周期更新电芯温度并独立核对注册属性。~~ 2026-12-23，WPSS55 的 [ADC7](../port/rebuild76/adc7/Adc7Sample.cpp) 和 [电池服务](../package/T733Battery.cpp) 复用原有电池线程。4 次刷新均收到 5 个新中断，控制器已恢复，4 次 T733CellTemperatureDeciC 读回均为 20.3 至 20.6 °C。恢复缓存 20.5 °C。
- [x] ~~核对自动重启和有序卸载。~~ 2026-12-23，WPSS55 [主机](../port/rebuild76/wifi/cycle.py) 收到 3 份完整 UFS 报告，最终 317661 次均完成，未触发锁忙处理。串口 283330 字节全部匹配，65 槽无写错误，两轮卸载完成。见 本地记录、`wpss55-retained-usb.json`。

### 2026-12-23 WPSS56 板内蓝牙串口识别

- [x] ~~核对板内蓝牙串口协议、时钟恢复及供电资源。~~ 2026-12-23，[SE7](../port/rebuild76/bluetooth/T733BtVotes.inc) 读到 UART 修订 4、16 字 TX 与 32 字 RX，主从均空闲。时钟恢复通过。[供电资源](../port/rebuild76/bluetooth/T733BtRails.h) 六项均匹配。未启动 HCI。
- [x] ~~核对系统串口和自主返回。~~ 2026-12-23，WPSS56 在扫描 13 次、交付 241 条结果后回到配对 TWRP。7 项指令回复，281801 字节与保留区相同，67 槽无写错误，UFS 315109 次均完成。见 本地记录 及 `wpss56-retained.log`。

### 2026-12-23 WPSS57 继承的充电设置

- [x] ~~按电芯采样序号核对 SM5714 继承的设置。~~ 2026-12-23，WPSS57 [电池线程](../package/T733Battery.cpp) 在电芯属性确认后由[电量计模块](../package/T733FuelGauge.cpp) 读取两遍设置，4 组均为 VBUS、Q4 开、自动限流开、看门狗关、输入 1800 mA、快充 2093 mA、浮充 4380 mV、截止 350 mA。满电时电量计记录 0 至 19 mA。未改变控制策略。
- [x] ~~核对自动返回及串口完整性。~~ 2026-12-23，WPSS57 首次扫描成功，14 次扫描后自动返回。UFS 317096 次均完成，283038 字节与保留区相同，62 槽无写错误，两次卸载成功。见 本地记录 及 `wpss57-retained.log`。

### 2026-12-23 WPSS58 串口参数读取与 WPSS59 离线构建

- [x] ~~核对 WPSS58 无线服务、串口和自主返回。~~ 2026-12-23，14 次扫描、248 条结果，UFS 318307 次全部完成，283151 字节与保留区相同，66 槽无写错误。见 本地记录、`wpss58-retained.log`。
- [x] ~~定位 SE7 读取失败，完成原生电池温度离线构建。~~ 2026-12-23，[旧字段判断](../port/rebuild76/bluetooth/T733BtVotes.inc) 漏移位，时钟和命令队列均已恢复。首个供电读取未通过。WPSS59 [电源属性](../package/T733Battery.cpp) 仅编译，未刷写。

### 2026-12-23 WPSS60 电芯系统属性和蓝牙串口控制器

- [x] ~~确认 SE7 的协议、配置和供电请求。~~ 2026-12-23，WPSS60 [控制器](../port/rebuild76/bluetooth/T733BtVotes.inc) 读取成功，字长 0、队列空、门控已恢复。[电源读回](../port/rebuild76/bluetooth/T733BtRails.h) 的 6 次参考及目标应答均有效，3 路请求和使能均为 0。实际电压、线路收发和 HCI 仍待确认。
- [x] ~~发布原生电源 Temperature 属性。~~ 2026-12-23，WPSS60 [电池线程](../package/T733Battery.cpp) 的 5 组属性与独立采样相符。powerd 整表读 27 次，未确认具体属性被单独读取。
- [x] ~~复核 WPSS60 无线扫描、串口和自动返回。~~ 2026-12-23，14 次扫描、276 条结果。UFS 315544 次均完成，283363 字节从头匹配，70 槽无写错误。见 本地记录、`wpss60-retained.log`。

### 2026-12-23 WPSS61 板内串口时钟和供电引用

- [x] ~~确认 GPLL0 和 SE7 初始状态。~~ 2026-12-23，WPSS61 [初始化](../port/rebuild76/bluetooth/T733BtSerial.inc) 确认 GPLL0 已锁定，配置前返回 -16。未改变本地根时钟与格式。
- [x] ~~核对 6 路稳压器的 19 个引用和恢复环境请求。~~ 2026-12-23，[叠加树核对](../port/rebuild76/bluetooth/bt_supplies.py) 显示 IO、ASD 与 RTC6226 共用。[恢复环境](../port/rebuild76/bluetooth/recovery_rails.py) 的 41 项匹配，6 路请求均未使能。未测物理电压。
- [x] ~~核对 WPSS61 自主返回和串口。~~ 2026-12-23，UFS 319770 次均完成，294282 字节从头匹配，68 槽无写错误。见 本地记录 和 `wpss61-retained.log`。

### 2026-12-23 WPSS62 SE7 串行时钟与供电请求读回

- [x] ~~在隔离的 SE7 设置并恢复串口。~~ 2026-12-23，保留硬件门控，主从时钟均读回 0x41，格式为 8N1。引脚未切换。[源码](../port/rebuild76/bluetooth/T733BtSerial.inc) 和 本地记录。
- [x] ~~核对 Wi-Fi 共用供电请求和蓝牙模式请求。~~ 2026-12-23，6 次 XO、9 次笔电源对照均通过，15 项请求均为零。[源码](../port/rebuild76/bluetooth/T733BtRails.h) 和 本地记录。
- [x] ~~核对 WPSS62 的存储、串口和有序返回。~~ 2026-12-23，UFS 319692 次均完成，301419 字节从头匹配，99 槽无写错误。见 本地记录 及 `wpss62-retained.log`。

### 2026-12-23 WPSS63 蓝牙 UART 内部收发

- [x] ~~验证 SE7 内部数据、流控回环和短尾字节处理。~~ 2026-12-23，收发均为 5 字节，末字 1 字节有效。控制器已空闲并恢复，引脚隔离。[源码](../port/rebuild76/bluetooth/T733BtFifo.inc) 和 本地记录。
- [x] ~~核对 WPSS63 的存储、串口和有序返回。~~ 2026-12-23，UFS 318529 次均完成，287057 字节从头匹配，67 槽无写错误。见 本地记录 及 `wpss63-retained.log`。

### 2026-12-23 WPSS64 低电平复位供电、Wi-Fi 取得 IPv4 和有序返回

- [x] ~~在实机保持 BT_EN 为低并验证蓝牙 I/O 供电请求和撤销。~~ 2026-12-23，[复位和认领](../port/rebuild76/bluetooth/T733BtReset.inc) 与 [供电](../port/rebuild76/bluetooth/T733BtPower.h) 完成 6 次独立读回，均无错误。未向外部控制器发送命令。
- [x] ~~在 iPadOS 中取得 Wi-Fi IPv4 地址并确认双向交付。~~ 2026-12-23，两次本机关联都取得非链路本地 IPv4，第一次 DHCP 四步齐全。累计发送确认 420、接收 299。队列与交付错误为零。连接切换期间另有 2 次接口输出失败，最后一次为 ENETDOWN。外网访问未验证。见 [接口](../port/rebuild76/wifi/AthIfnet.c) 和 本地记录。
- [x] ~~修正有序返回对进程分页和扫描结果的依赖。~~ 2026-12-23，主机修订 在首次只读进程检查退出后核对同一启动和 UFS 第 3、4 份报告，完成单次有序重启。笔电源和无线均在受理前释放。见 本地记录 和 `wpss64-pen-return.json`。
- [x] ~~核对 WPSS64 的存储、串口和有序返回。~~ 2026-12-23，UFS 343604 次均完成，382823 字节从头匹配，200 槽无写错误。见 本地记录 及 `wpss64-retained.log`。

- [x] ~~核对原厂蓝牙实现的串口和补丁名称。~~ 2026-12-23，[只读字段过滤](../port/rebuild76/stock-config/fields.py) `778b707` 在两种位宽的实现中均找到 ttyHS0、btpower 和 msbtfw，vendor 列出 msbtfw11 的 mbn、tlv 两个目录项。运行时选择尚未确定。

### 2026-12-23 WPSS65 WCN6750 外部版本回复与自主返回

- [x] ~~确认 WCN6750 的外部四线串口能返回真实版本。~~ 2026-12-23，[引脚](../port/rebuild76/bluetooth/T733BtReset.inc)、[供电](../port/rebuild76/bluetooth/T733BtPower.h)、[收发](../port/rebuild76/bluetooth/T733BtPort.inc) 与 [版本解析](../port/rebuild76/bluetooth/T733BtVersion.inc)。一次 5 字节请求得到完整 21 字节应答，ROM 0x0101 与 msbtfw11 名称相符。16 次供电读回符合预期，归还成功。主机解析修订 `a2b11fa`。
- [x] ~~核对集成进安装环境的有序返回流程。~~ 2026-12-23，[当次启动与独占复核](../port/t733-return.py) 使用同一 USB 会话和 UFS 序号 3、4，318505 个请求均完成。只有一次认证和受理。
- [ ] 核对标准控制器命令集、缓冲区和系统侧蓝牙接入。
- [x] ~~核对 WPSS65 的存储、串口和有序返回。~~ 2026-12-23，UFS 318504 次均完成，290991 字节从头匹配，73 槽无写错误。见 本地记录 及 `wpss65-retained.log`。

### 2026-12-23 WPSS66 蓝牙标准能力与无线请求分类

- [x] ~~在同次外部串口会话读回标准版本、命令、特性与缓冲区。~~ 2026-12-23，蓝牙 `6e4793c` 的 [8 项查询](../port/rebuild76/bluetooth/T733BtCapabilities.inc) 逐条完成，170 字节无丢弃。经典与低功耗均支持，LE 报告支持数据长度扩展、2M、编码 PHY 和扩展广播。撤销供电并释放控制器。尚未进行空口操作。
- [x] ~~区分配置服务未关联读取、属性写入与选网请求。~~ 2026-12-23，私有源 `b46152a` 的 [Apple80211 入口](../port/rebuild76/wifi/AthApple.c) 和 [快照](../port/rebuild76/wifi/wifi_status.py) 记录两次未关联读取、28 次未实现的 SET 383、零次选网。另观察到 GET 207 和 GET/SET 51。
- [ ] 继续接入本机信道信息和系统蓝牙传输，尚未验证实际配对。
- [x] ~~核对 WPSS66 的存储、串口和有序返回。~~ 2026-12-23，UFS 321298 次均完成，291861 字节从头匹配，72 槽无写错误。见 本地记录 及 `wpss66-retained.log`。

### 2026-12-23 WPSS67 交付信道表与蓝牙控制器初始化

- [x] ~~向系统无线管理服务交付 21H461 的信道信息。~~ 2026-12-23，私有源 `b6e2234` 的 [GET 207](../port/rebuild76/wifi/AthApple.c) 首次成功返回 20 个信道，2.4 GHz 为 11 个，5 GHz 为 9 个，零次失败。来源和未提供的限制见 [说明](../port/rebuild76/wifi/README.zh.md)。
- [x] ~~在蓝牙控制器完成一次标准 HCI Reset 并读取扫描开关。~~ 2026-12-23，蓝牙 `30d542b` 的 [命令表](../port/rebuild76/bluetooth/T733BtCapabilities.inc) 与 [接收处理](../port/rebuild76/bluetooth/T733BtPort.inc) 执行 11 项，跳过未支持的流控模式读取。经典扫描关闭，主机 LE 选项未启用，无丢弃。
- [x] ~~核对厂商蓝牙接口的静态来源标记。~~ 2026-12-23，[字段过滤](../port/rebuild76/stock-config/fields.py) `47162f0` 在 32、64 位实现均确认厂商 UART、带内休眠和出厂文件路径标志，未证实实际工作波特率和地址来源。
- [ ] 继续接入四线控制器持续收发、待机和系统接口。
- [x] ~~核对 WPSS67 的存储、串口和有序返回。~~ 2026-12-23，UFS 319201 次均完成，293775 字节从头匹配，72 槽无写错误。见 本地记录 及 `wpss67-retained.log`。

### 2026-12-23 WPSS68 蓝牙跨轮收发与空闲后恢复通信

- [x] ~~在无线工作线程分轮收发并核对两次空闲后的蓝牙回复。~~ 2026-12-23，[端口](../port/rebuild76/bluetooth/T733BtPort.inc) 与 [资源管理](../port/rebuild76/bluetooth/T733BtVotes.inc) `1e622ee`、私有源 `0cffb86`。204 轮、2260 毫秒，最长间隔 12 毫秒，两个延迟命令和其余 9 个标准命令全部完成。空闲期间维持接收，最后恢复时钟、引脚和电源。
- [ ] 在系统蓝牙服务访问期间核对完整数据通道、控制器休眠与唤醒。两次保留接收的空闲窗口未进入低功耗模式。
- [x] ~~核对 WPSS68 的存储、串口和有序返回。~~ 2026-12-23，UFS 316268 次均完成，292887 字节从头匹配，68 槽无写错误。见 本地记录 及 `wpss68-retained.log`。

- [x] ~~按本机专用字段核对 ADSP 固件选择。~~ 2026-12-23，[选择工具](../port/rebuild76/sensors/recovery_variant.py) `ae4eb46` 核对三份原厂叠加树和配对恢复环境的 14 项配置，选中 `adsp` 且只读挂载中存在对应 MDT。选择结果和实际运行仍需区分。

### 2026-12-23 WPSS69 蓝牙扩展特性与扫描期间的信道交付

- [x] ~~实机交叉核对 H4 扩展特性、主机配对选项及控制器回收。~~ 2026-12-23，蓝牙 `e4e705b` 的 [命令解析](../port/rebuild76/bluetooth/T733BtCapabilities.inc) 和 [传输](../port/rebuild76/bluetooth/T733BtPort.inc) 共完成 16 条标准命令、三个扩展页，主机选项均关闭，控制器支持 Secure Connections。没有接入 bluetoothd。
- [x] ~~在扫描过程中交付同代信道计划并核对通知返回值。~~ 2026-12-23，私有源 `6e7f1ce` 的 [站点](../port/rebuild76/wifi/AthStation.c) 和 [接口](../port/rebuild76/wifi/AthIfnet.c) 在扫描中交付 2 次计划，24 次扫描通知提交返回 0，未选网。
- [x] ~~核对 WPSS69 的存储、串口和有序返回。~~ 2026-12-23，UFS 321542 次均完成，300486 字节从头匹配，91 槽无写错误。见 本地记录 及 `wpss69-retained.log`。

- [x] ~~按本机选择结果获取原厂 ADSP 分片并核对段边界。~~ 2026-12-23，传感器 `8c62774` 的 [原厂输入](../port/rebuild76/sensors/recovery_image.py) 和 [段检查](../port/rebuild76/sensors/adsp_image.py) 只读取已配对的原厂挂载。34 段均在 72 MiB 内，6 段起点在页内，未启动 ADSP。

### 2026-12-23 WPSS70 ADSP 请求读取的前置检查

- [x] ~~核对未满足初态时停止 ADSP 读取并归还无线资源。~~ 2026-12-23，传感器 `30216e9` 的 [读取](../port/rebuild76/sensors/AdspRails.h) 和私有源 `40f0797` 的 [调度](../port/rebuild76/wifi/AthBoard.inc) 确认读前 -17、未送出命令，蓝牙和 Wi-Fi 正常收尾。LPI 的实际 AP 请求仍待确认。
- [x] ~~核对 WPSS70 的存储、串口和有序返回。~~ 2026-12-23，UFS 314201 次均完成，286819 字节从头匹配，76 槽无写错误。见 本地记录 及 `wpss70-retained.log`。

- [x] ~~核对 ADSP 的代理电源、参考时钟、邮箱、共享锁和独立休眠状态通道。~~ 2026-12-23，传感器 `1bc665b`、`94ce342` 的 [配对检查](../port/rebuild76/sensors/recovery_resources.py) 已在 WPSS70 返回后与原厂设备树逐项比较，42 个属性一致，6 个额外选项均未启用。

### 2026-12-23 WPSS71 仅离线构建

- WPSS71 私有源 `ce1bf23`、传感器 `abdb9fa` 的 `adsp_image.py` 将原厂数据放到执行代码前，造成 ARM64 调用预链接 IOAccelerator 时越界。链接失败，未生成安装包，无实机结果。WPSS72 的传感器源 `c7b9a7c` 将固件移到执行代码后，已完成链接和段边界核对。见主根 本地记录。

### 2026-12-23 WPSS72 ADSP 请求基线与原厂分片准备

- [x] ~~实机确认 ADSP 上电前的 AP 请求和元数据准备。~~ 2026-12-23，传感器 `c7b9a7c` 的 `AdspRails.h`、`AdspPrepare.h`、`AdspImage.cpp` 和私有源 `08db7ef`。位置 6 初态为空，8 条读命令均完成，两轮 lcx、lmx 均为 0。32 个文件、6 个页内起点、629344 字节空隙。预留区不含受管页，SMEM 空余 180128 字节。三页连续元数据核对后已释放。尚未写入 ADSP 预留区或启动 DSP。
- [x] ~~核对新增固件后原有蓝牙和 Wi-Fi 路径。~~ 2026-12-23，蓝牙 `d6253df`、私有源 `08db7ef`。16 条蓝牙标准命令完成，Wi-Fi 17 轮共 307 条结果，通知 17 次均成功。
- [x] ~~核对 WPSS72 的存储、串口和有序返回。~~ 2026-12-23，UFS 317351 次均完成，294743 字节从头匹配，82 槽无写错误。见 本地记录 及 `wpss72-retained.log`。

### 2026-12-23 WPSS73 ADSP 出向 SMP2P 实机发布

- [x] ~~发布并核对 AP 侧的 ADSP SMP2P 项。~~ 2026-12-23，传感器 `7524af6` 的 `AdspSmem.cpp` 和私有源 `018ae71` 的 `AthBoard.inc`。确认 AP 使用的 SMEM 429 长度 340 字节，读回一致，硬件锁已归还，IPCC 通知已发送。双向通信仍待启动 ADSP 后核对。
- [x] ~~核对 WPSS73 的存储、串口和有序返回。~~ 2026-12-23，UFS 318799 次均完成，294310 字节从头匹配，70 槽无写错误。见 本地记录 及 `wpss73-retained.log`。

### 2026-12-23 WPSS74 ADSP 平台查询与供电前置条件

- [x] ~~核对 ADSP 所需平台接口及支持查询的传输状态。~~ 2026-12-23，传感器 `e2aed06` 的 `AdspPower.h` 与私有源 `90592ab` 的 `AthBoard.inc`。PIL 1、2、5、6、7 均可查询到，针对 ADSP 的第 7 项查询已正常结束，返回值未命中该版预期。供电流程尚未执行。
- [x] ~~核对 WPSS74 的存储、串口和有序返回。~~ 2026-12-23，UFS 318016 次均完成，285803 字节从头匹配，65 槽无写错误。见 本地记录 及 `wpss74-retained.log`。

### 2026-12-23 WPSS75 ADSP 两路代理电源与已运行 WPSS 的对照

- [x] ~~区分 PIL 第 7 项查询与实际平台授权。~~ 2026-12-23，私有源 `57060fd` 的 `AthBoard.inc`。实机已认证并运行的无线处理器与尚未初始化的 ADSP 都返回 0，不能将这个查询作为唯一启动条件。
- [x] ~~核对 ADSP 代理供电与恢复。~~ 2026-12-23，传感器 `c164299` 的 `AdspPower.h`、`AdspRails.h` 和私有源 `57060fd`。两路 AP 请求均从 0 到 6 再回到 0，XO 三次读回 3，两条 AOP 消息均消费。
- [x] ~~核对 WPSS75 的存储、串口和有序返回。~~ 2026-12-23，UFS 315040 次均完成，291992 字节从头匹配，74 槽无写错误。见 本地记录 及 `wpss75-retained.log`。

### 2026-12-23 WPSS76 ADSP 原厂认证、就绪与停止应答

- [x] ~~实机完成传感器与音频处理器的原厂启停流程。~~ 2026-12-23，传感器 `ff607f4` 的 `AdspPas.h`、`AdspSmem.cpp` 和私有源 `f0ab122` 的 `AthBoard.inc`。34 段已装载，平台认证通过，55 毫秒确认就绪，停止应答耗时 21 毫秒。PAS 已释放，供电恢复。接收队列 16384 字节，首批 8 字节未取出。SSC 和音频的服务均待核对。
- [x] ~~核对 WPSS76 的存储、串口和有序返回。~~ 2026-12-23，UFS 319500 次均完成，294662 字节从头匹配，70 槽无写错误。见 本地记录 及 `wpss76-retained.log`。

### 2026-12-23 WPSS77 ADSP 双向 GLINK 版本协商与 IPCRTR 请求

- [x] ~~在已认证的 ADSP 上协商 GLINK 版本并识别 IPCRTR 通道请求。~~ 2026-12-23，传感器 `d13a62d` 的 `AdspLink.h`、`AdspSmem.cpp` 和私有源 `835bd22`。GLINK 版本 1、协商位 0、双方各消费 16 字节。四个通道请求中确认 IPCRTR，尚未接受。SMP2P 在 22 毫秒内应答，PAS 成功停机。
- [x] ~~核对 WPSS77 的存储、串口和有序返回。~~ 2026-12-23，UFS 320083 次均完成，297720 字节从头匹配，74 槽无写错误。见 本地记录 及 `wpss77-retained.log`。

### 2026-12-23 WPSS78 首次打开 IPCRTR 并收到 SSC 公告

- [x] ~~实测 IPCRTR 双向打开和 QRTR 服务公告。~~ 2026-12-23，WPSS78 的 [通道](../port/rebuild76/sensors/AdspRouter.h) 和 [服务目录](../port/rebuild76/sensors/AdspDirectory.h) 为 `e69962e`。11 个服务中仅一个 SSC，主版本 1。双方已确认关闭，后续 IPCRTR OPEN 触发 -37。SMP2P、平台与供电均已释放。
- [x] ~~区分原通道关闭与新的 IPCRTR 请求，验证 SSC 元数据查询。~~ 2026-12-23，WPSS79 在收到 DEL_CLIENT 交付及双方关闭确认后识别新 OPEN。
- [x] ~~核对 WPSS78 的存储、串口和有序返回。~~ 2026-12-23，UFS 318409 次均完成，290210 字节从头匹配，64 槽无写错误。见 本地记录 及 `wpss78-retained.log`。

### 2026-12-23 WPSS79 SSC 加速度计查询和关闭确认

- [x] ~~取得 SSC 对加速度计类型的 QMI 应答和列表通知。~~ 2026-12-23，WPSS79 的 [SSC 客户端](../port/rebuild76/sensors/SscLookup.h) 为 `b0e6ddf`。首次回复间隔 22 毫秒。返回一个空列表，未证实加速度计可用。
- [x] ~~确认 WPSS79 旧通道关闭和后续新 OPEN。~~ 2026-12-23，[路由处理](../port/rebuild76/sensors/AdspRouter.h) 记录 3 次可复用交付确认，未接受新请求。SMP2P 停止应答 21 毫秒，独立启停正常。
- [x] ~~核对 WPSS79 的存储、串口和有序返回。~~ 2026-12-23，UFS 319380 次均完成，296370 字节从头匹配，74 槽无写错误。见 本地记录 及 `wpss79-retained.log`。

### 2026-12-23 WPSS80 SSC 八类查询与双向流控

- [x] ~~确认同一 SSC 客户端的八项带终止零查询和双向 QRTR 流控。~~ 2026-12-23，WPSS80 [查询处理](../port/rebuild76/sensors/SscLookup.h) 和 [路由](../port/rebuild76/sensors/AdspRouter.h) 为 `e87dd20`。全部收到对应应答和列表，suid、timer、async_com_port 各一项，registry、accel、gyro、mag、ambient_light 为零。未采样。
- [x] ~~确认多次查询后关闭客户端和路由并停止 ADSP。~~ 2026-12-23，[启停实现](../port/rebuild76/sensors/AdspPas.h) 记录 12 次可复用交付确认、注销交付、旧通道关闭、未接受的新 OPEN 和 21 毫秒停止应答。
- [x] ~~核对 WPSS80 的存储、串口和有序返回。~~ 2026-12-23，UFS 318479 次均完成，289974 字节从头匹配，67 槽无写错误。见 本地记录 及 `wpss80-retained.log`。

- [x] ~~核对原厂 SSC 属性请求、类型和可用性字段。~~ 2026-12-23，WPSS80 返回后使用 [配置筛选器](../port/rebuild76/stock-config/sensor_protocol.py) `7ef1cf4`。本机请求的 register_updates 为字段 2。仅核对静态声明，未打开声明引用的路径。

### 2026-12-23 WPSS81 延后八类 SSC 查询和只读属性

- [x] ~~完成就绪 12 秒后的八类查询和三项动态属性读取。~~ 2026-12-23，WPSS81 [SSC 客户端](../port/rebuild76/sensors/SscLookup.h) 为 `dd6d1d7`。suid、timer、async_com_port 共 19 项属性，三者类型匹配、均可用，物理标记缺失。registry 和四类物理传感器仍未返回实例。没有订阅采样。
- [x] ~~验证较长的 ADSP 会话结束和 Wi-Fi 扫描期间的有序返回。~~ 2026-12-23，[会话管理](../port/rebuild76/sensors/AdspPas.h) 在就绪后 14302 毫秒完成路由关闭，停止应答 21 毫秒，PAS 和电源都已释放。
- [x] ~~核对 WPSS81 的存储、串口和有序返回。~~ 2026-12-23，UFS 317850 次均完成，287182 字节从头匹配，55 槽无写错误。见 本地记录 及 `wpss81-retained.log`。

- [x] ~~核实三个 ADSP 静态进程域的服务映射。~~ 2026-12-23，WPSS81 返回后，[域说明过滤器](../port/rebuild76/sensors/recovery_domains.py) `6f6fa5a` 在原厂只读挂载上确认三域服务实例均为 74。在线状态待核对。

### 2026-12-23 WPSS82 首次接通 APR 和 FastRPC 通道

- [x] ~~在实际 LPASS 上建立和关闭 FastRPC 与 APR 音频通道。~~ 2026-12-23，[通道](../port/rebuild76/sensors/AdspChannel.h) `e896a1c`、[版本查询](../port/rebuild76/audio/AprCore.h) `f841c69`。APR 版本请求收到交付确认和一条回复，头部校验返回 -2。FastRPC 没有调用。两条通道均双向关闭。
- [x] ~~解析 APR 核心版本响应，核对 AFE、ASM、ADM 接口版本。~~ 2026-12-23，WPSS83 [扩展头解析](../port/rebuild76/audio/AprCore.h) `67ea041`，详见下方实测。播放与采集仍待接入。
- [x] ~~核对 WPSS82 的存储、串口和有序返回。~~ 2026-12-23，UFS 316840 次均完成，286597 字节从头匹配，51 槽无写错误。见 本地记录 及 `wpss82-retained.log`。

- [x] ~~对照 LPASS 的音频与 FastRPC 内存通道声明。~~ 2026-12-23，[配对读回](../port/rebuild76/sensors/recovery_routes.py) `dd29f14`，36 个属性和 5 项缺省与三份叠加树一致。恢复环境的驱动绑定不能证明 XNU 的硬件上下文归属。

### 2026-12-23 WPSS83 确认 APR 版本表和三个在线进程域

- [x] ~~确认 APR 实际响应头和音频服务表。~~ 2026-12-23，[解析器](../port/rebuild76/audio/AprCore.h) `67ea041`。148 字节回复含 32 字节 v1 头，8 项服务中 AFE、ASM、ADM 版本分别为 10、2、4。
- [x] ~~核对三个 ADSP 进程域的在线状态。~~ 2026-12-23，[只读查询](../port/rebuild76/sensors/AdspDomain.h) `a0a8713`。原厂实例 74 返回根域、传感器域、音频域均在线，随后 SSC 未列出 registry、加速度、陀螺、磁力和光线。
- [x] ~~核对 WPSS83 的存储、串口和有序返回。~~ 2026-12-23，UFS 318327 次均完成，289027 字节从头匹配，57 槽无写错误。见 本地记录 及 `wpss83-retained.log`。

- [x] ~~解析原厂扬声器混音路径引用和主输出策略。~~ 2026-12-23，[原厂配置](../port/rebuild76/stock-config/audio_routes.py) `57c3b96`。42 条路径同时设置两侧扬声器、DSP1 和 DSP_TX1。三份策略中主输出为 48 kHz 双声道 16 位 PCM，QUAT RX 另有双声道 S24_LE 默认配置。

### 2026-12-23 WPSS84 识别 AVCS 的就绪事件

- [x] ~~确认 AVCS 就绪查询的返回类型。~~ 2026-12-23，[接收检查](../port/rebuild76/audio/AprReply.h) 和 [查询](../port/rebuild76/audio/AprPort.h) `7d3709d`。0x1290d 的 APR v1 包按事件类型返回，路由、令牌和长度匹配。类型检查返回 -13，未解释就绪值，未发起端口查询。
- [x] ~~核对 WPSS84 的存储、串口和有序返回。~~ 2026-12-23，UFS 324258 次均完成，306258 字节从头匹配，88 槽无写错误。见 本地记录 及 `wpss84-retained.log`。

### 2026-12-23 WPSS85 确认音频就绪事件与双功放接管状态

- [x] ~~按 0x1290d 事件确认 ADSP 就绪并收到首个播放端口应答。~~ 2026-12-23，[就绪和查询](../port/rebuild76/audio/AprPort.h) `6662266`。就绪为真，AFE 10 的 QUAT TDM RX_0 参数查询返回 ADSP_EBADPARAM，未得到配置。
- [x] ~~核对双功放共用控制脚和 SE1 时钟交接。~~ 2026-12-23，[TLMM](../port/rebuild76/audio/T733AmpPins.inc) 和 [GCC](../port/rebuild76/audio/T733AmpClock.inc) `6662266`、设备 `f8dd88e`。三组均为输入，复位与 IRQ 低，SE1 停止。配对恢复的 [SE1 核对](../port/rebuild76/audio/recovery_se1.py) `ed74876` 共 46 项一致。
- [x] ~~核对 WPSS85 的存储、串口和有序返回。~~ 2026-12-23，UFS 324951 次均完成，300958 字节从头匹配，55 槽无写错误。见 本地记录 及 `wpss85-retained.log`。

### 2026-12-23 WPSS86 确认 SE1 为 I²C FIFO 并核对 AFE 实例应答

- [x] ~~确认双功放所在 SE1 的主从 I²C 固件和传输能力。~~ 2026-12-23，[引脚](../port/rebuild76/audio/T733AmpPins.inc) 和 [SE1](../port/rebuild76/audio/T733AmpClock.inc) `e33af00`。主从均为 0x303，FIFO 可用，收发各 16 个 32 位字，未开 DMA，临时分支已恢复。未访问功放。
- [x] ~~确认音频前端收到实例 0 的播放配置读取。~~ 2026-12-23，[参数包](../port/rebuild76/audio/AprPort.h) `e33af00` 和 [APR 路由](../port/rebuild76/sensors/AdspRouter.h) `e019cc1`。V3 回复的模块、实例与参数匹配，状态 2，未得到配置。两项。
- [x] ~~核对 WPSS86 的存储、串口和有序返回。~~ 2026-12-23，UFS 318659 次均完成，288828 字节从头匹配，57 槽无写错误。见 本地记录 及 `wpss86-retained.log`。

### 2026-12-23 后续驱动离线准备

- [x] ~~用隔离工作区完成多驱动内核编译和预链接。~~ 2026-12-23，[构建入口](../port/rebuild76/wifi/candidate-radio.sh) `f0f4e1e`、设备 `67e2c38`、SoC `367f591`。以 `build/stack-board-01` 编译，实际 I²C 为 `69a8f79`，SPMI 为 `720fc1e`。已核对 93 项实际补丁、31 个预链接组件、17 个驱动入口和 44 项桥接导入。参考 本地记录。与 WPSS49 相同的四个资格字段仍为 false，没有制作启动镜像。
- [x] ~~扩展原厂蓝牙传输依据的只读采集范围。~~ 2026-12-23，工厂配置 [过滤器](../port/rebuild76/stock-config/fields.py) `778b707` 只返回明确的串口、控制节点、芯片与补丁名称标志，未打开蓝牙固件或校准文件。见 本地记录，实机选择尚未确认。
- [x] ~~拆分 UFS 队列长行并复核历史查询。~~ 2026-12-23，`build/ufs-board-01` 的 [驱动](../drivers/NativeUfs/RuntimeQueue.h) `471e8f8`、设备 `8f31700` 和 [解析器](../port/rebuild76/wifi/ufs_report.py) `1037085`。单次加锁取数，四行序号一致，最长含换行 229 字节。ARM64 对象的 297 项导入均已在参考内核找到。13 次历史会话中 37 份完整报告收支相符，另有一次锁忙。新格式尚待整核和实机核对。

- [x] ~~让笔引脚恢复结果参与电源归还判断。~~ [引脚](../port/rebuild76/pen/PenPins.inc) 和 [电源](../port/rebuild76/pen/PenSupply.h) 在独立分支 `f01dfe8`。先恢复并核对中断及两条总线，电源归还完成后再复查并释放四个引脚。未改 WPSS49。
- [x] ~~独立编译 ADSP 观察入口及无线板调用。~~ [无线板](../port/rebuild76/wifi/AthBoard.inc) `d9df260` 在原 SMEM 映射有效时调用一次 [只读观察](../port/rebuild76/sensors/AdspObserve.cpp)。拟用第二项命令行长度 945 字节，启动参数上限 1000 字节。未进入实机镜像，尚无 ADSP 运行结论。
- [x] ~~独立编译 ADC7 和按键库并核对调用顺序。~~ 2026-12-23，`build/adc7-board-01` 的 [按键入口](../package/T733PmicKeys.cpp) 在注册成功后调用 [观察模块](../port/rebuild76/adc7/Adc7Observe.cpp)。[SPMI 路由](../drivers/NativeQcomSpmi/NativeQcomSpmi.cpp) 复用启动时的 APID 表。只观察版本、归属、状态、参数与引脚使能位，不发起采样。拟用第二项参数共 961 字节。见 本地记录，尚未进入实机镜像。
- [x] ~~分开 FT8203 的电源通知和帧中断，核对抬手结果。~~ 2026-12-23，独立分支 `5b558f0` 的 [触屏线程](../package/T733Touch.cpp) 按 GPIO81 低电平和锁存边沿取数，空帧只在已有下一帧时允许顺延一次。[HID 工作循环](../package/T733TouchHid.cpp) 按已接受的触点集合抬手，失败后最多再提交两次，未清空前不提交新触点。去掉坐标和帧片段输出。已与笔入口一起独立编译，见 本地记录，实机待核对。
- [x] ~~核对 W9021 事件长度和 21H461 的悬停笔压换算，独立编译并链接。~~ 2026-12-23，`build/pen-hid-01` 的 [描述符](../port/rebuild76/pen/T733PenHid.cpp) 和 [输入线程](../port/rebuild76/pen/T733Pen.cpp) 为 `9d4e7a3`，私有源 `5ae4941`。笔压字段使用对称逻辑范围，保留传感器原值。驱动匹配通过后才启用 IRQ39，抬笔失败会报告待释放状态。4 个笔对象与其他驱动共 55 个对象可重定位链接通过。未进入 WPSS49。
- [ ] 在带新描述符的系统中确认悬停无误触、笔尖压力、侧键和离开范围后抬笔。21H461 的分发包装函数没有转交双轴倾斜参数，尚不能确认应用获得倾斜。

### 2026-12-23 WPSS87 离线候选

- [x] ~~完成原开发树的单内核构建与 93 项补丁顺序核对。~~ 2026-12-23，[板级选项](../port/rebuild76/wifi/radio_versions.py) 选择 ADSP 16 和 AMP 3。[AFE](../port/rebuild76/audio/AprPort.h) 对 QUAT RX_0 发送易失的 SET_PARAM_V3，成功后才读取配置。没有启用播放、扬声器供电或复位。
- [ ] 验证从远端恢复的源码和双入口构建。WPSS87 暂无实机结论。
