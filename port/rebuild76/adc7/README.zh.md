# PMK8350 ADC7 与 SM-T733 的三个温度通道

本模块用于 iPadOS 17.7.11 21H461 的第二入口。支持温度换算、一次性只读观察和单次采集。
采集使用 ADC7 专用中断，保持原有供电、电流、充电、校准和温度策略。
现有 SM5714 电量计温度、SoC 的 TSENS 和这里的三个温度通道分开处理。

## 板级事实

[adc_board.py](adc_board.py) 逐项核对原厂 T733XXS9DYF1 的三份叠加树，结果见
`logs/t733-adc7-board.json`。电池设备声明三组通道引用，名称列表尾部的两个 n/a 没有对应通道。
控制器在 SPMI SID 0 的 0x3100，ADC 应用选择 SID 1。EOC 中断为 PPID 0x031
的第 0 位上升沿。当前按键驱动的双边沿注册不能直接取代单边沿 EOC。

| 电池节点通道 | 选择值 | PM7325 pinctrl | 25 °C 对应 µV | 90 至 −20 °C 对应 µV |
| --- | --- | --- | --- | --- |
| adc-temp | 0x14b | GPIO3 | 535908 | 75073 至 978602 |
| adc-chg-temp | 0x14a | GPIO2 | 530868 | 73586 至 976459 |
| adc-blkt-temp | 0x14c | GPIO4 | 535289 | 74012 至 978005 |

三处 pinctrl 都选择 normal 和高阻。PM7325 的 ADC 头文件把 0x4a 至 0x4c 称为
GPIO1 至 GPIO3 的 100 kΩ 上拉，板级 pinctrl 实际引用 GPIO2 至 GPIO4。
分别按原厂通道号和引脚引用处理。不能从通用头文件的编号推断板级接线。
blkt 沿用板级名称，暂不确定热敏电阻的具体位置。另一个 ap_therm 没有引用上述三个电池表。

## 换算和恢复环境

- 原厂电池节点的 thermal_source 和 temp_check_type 均为 2。ADC7 采用比率校准、
  1 比 1 预缩放、200 微秒稳定时间、默认抽取和 1 次硬件采样。比例换算编号 5
  对应 SCALE_HW_CALIB_DEFAULT。按每次有效代码乘 1875000 再整除 0x70e4，得到微伏。
- [Adc7Curve.cpp](Adc7Curve.cpp) 每次接收同一通道的 5 个新读数，去掉一个最大与一个最小，
  对其余三个取整数平均值。三个 23 点表在构建时由本机固件生成，每 50 个十分之一摄氏度一个点。
  在相邻两点间对温度差向零截断。零、无效代码、超出表内范围的平均值都不作为有效温度。
  本模块不沿用原厂读错时的旧值，也不将表外电压钳位成端点温度。
- [recovery_temperature.py](recovery_temperature.py) 只在配对恢复环境运行。三份原厂树的 12 个节点、
  65 个属性已在主机核对。确认 sec-battery 的父节点和驱动后，读缓存的 batt_temp_adc、
  chg_temp_adc、blkt_temp_adc 和标准 power_supply 温度。没有使用会触发转换的厂商 batt_temp、
  chg_temp、blkt_temp。两边读数相等也不证明得到了一次新转换。
- 依据为相邻内核 `8d025943bccd` 的 `drivers/iio/adc/qcom-spmi-adc5.c` 第 401、531、
  1086 和 1231 行，`qcom-vadc-common.c` 第 892 和 1010 行，
  `drivers/battery/common/sec_adc.c` 第 75、174 和 219 行，
  `sec_battery.c` 第 2510、2549、2625、5037、5238 行，
  `sec_battery_sysfs.c` 第 399、462 和 570 行。详见 [NOTICE](NOTICE)。

## ARM64 接入

[Adc7Observe.cpp](Adc7Observe.cpp) 只在 PMIC 按键中断全部注册成功、专用头文件存在且
`t733-adc-info=1` 时执行一次。SPMI 的 [路由查询](../../work/spmi-next/NativeQcomSpmi.cpp)
只查看启动期间建立的 APID 表。先核对命令与 IRQ 所有者，再观察版本、状态、选路、
数字参数及 PM7325 三个引脚的 MASTER_EN。状态忙、故障、归属冲突、读取异常或两轮不一致时停止。
不读取结果、校准或熔丝，不把稳定状态解释成实际温度。只读观察不会决定无线或重启是否可用。

```bash
source env.sh
export UNIXNU_RECORD_HASHES=0
umask 077
python3 -B rebuild76/adc7/adc_board.py
python3 -B rebuild76/adc7/build_adc7.py device/build/wpss49/gts7fewifi/*/*/tree \
    device/build/adc7-$(git -C rebuild76/adc7 rev-parse --short HEAD) --spmi work/spmi-next
```

独立构建只输出 libT733Adc7.a，原有 PMIC 按键库提供唯一的 SPMI 实现。
最初的算术使用了两个参考内核的局部溢出处理符号。改为有界 64 位中间值后，
`e5c2735` 的两个对象和 SPMI `720fc1e` 需要的 14 个外部符号均有全局定义。
见 `logs/t733-adc7-e5c2735-{build,objects}.log`。

WPSS51 及此前仅包含观察入口。WPSS52 的独立采集路径见末节。
目前不向系统发布电芯温度，也不根据观测值调整任何充电参数。

## 2026-12-23 WPSS50 的 APID 归属

见 `work/wpss50/logs/wpss50-board-live.json`。ADC7 的命令和中断均指向 APID 101，
EE、写入和中断所有者均为 0，尚无已注册的中断。GPIO2、GPIO3 通过路由检查，
GPIO4 的命令指向 APID 71，写入所有者为 2。WPSS50 在实际读控制器前退出。

后续先单独对控制器读两轮，再按引脚分别查询路由。仅对本端所有且未注册的引脚
读取两次 MASTER_EN。每条记录区分未读、读失败、两次不一致和稳定启用位。
未读的 enabled 为 -1，不能当成禁用。没有申请 EOC、发起转换、读取结果或修改引脚。

## 2026-12-23 WPSS51 读回与 WPSS52 单次采集

WPSS51 复核在 `work/wpss51/logs/wpss51-board-final.json`。ADC7 APID 101 两轮状态为 1，
版本 0.0、SID 1、参数 18 82 44 01（十六进制）。GPIO2 和 GPIO3 属于本端、
APID 分别为 131 和 132，MASTER_EN 读回 1 和 0。GPIO4 归属 EE2，未读写。
这些初始值只用于识别板级状态。通道 0x44 是引导环境留下的选择，不能代表电芯。

WPSS52 的第二入口使用 `t733-adc-info=2`，值 1 仍只观察。按键注册完成后由启动线程
调用 [Adc7Sample.cpp](Adc7Sample.cpp) 一次。没有后台循环，不接入对外电池服务。
仅当 WPSS51 控制器特征和本端 APID 相符、无已启用或待处理的中断时申请 EOC 位 0 上升沿。
先确认配置和空闲，再向 0x3147 发起一次请求。回调只更新静态计数，线程检查新中断、
锁存位、仲裁器、转换状态和选择器。501 毫秒超时不重试。同一组 5 次均确认后才换通道。
先 0x14b 后 0x14a，不选择 blkt，不改引脚、校准、供电或充电策略。

关中断、清理并核对初始参数及中断配置后才能报告两路换算值。配置变化、控制器忙或
读取出错时不强行覆盖未知状态。对只申请一次的回调保留静态存储，完成后关闭仲裁器访问。
batch 的 step 从 0 起依次为初检、注册、配置、使能、触发、等待、检查、取数、清中断、
结束。touched 为 0 表示未执行恢复写入。quality 为 0 才有有效温度，单位为十分之一摄氏度。
这里的采样在等待实机核对。原厂中断寄存器与清理顺序见同版 drivers/spmi/spmi-pmic-arb.c
第 458、599、644 行，ADC 转换顺序见 drivers/iio/adc/qcom-spmi-adc5.c 第 401、531 行。

## 2026-12-23 WPSS52 两路实机结果

在 `work/wpss52/logs/wpss52-board-final.json` 中，初始中断类型、极性、使能、锁存和
仲裁器均为 0。10 次请求得到 10 次 EOC。两路各 5 个有效代码，恢复检查通过。
换算结果与前后两次配对 TWRP 的缓存对照如下。三个时点相隔数分钟，不能据此计算测量精度。

| 来源（北京时间） | 0x14b 电芯 | 0x14a 的原厂充电器表 | blkt |
| --- | --- | --- | --- |
| 08:40 恢复缓存 | 600324 µV，20.0 °C | 585899 µV，20.7 °C | 264554 µV，50.6 °C |
| 08:45 WPSS52 | 598118 µV，20.2 °C | 260704 µV，50.7 °C | 未采 |
| 08:48 恢复缓存 | 595436 µV，20.4 °C | 573896 µV，21.7 °C | 251146 µV，52.4 °C |

缓存见主根 `logs/wpss{51,52}-live-recovery_temperature.json`。电芯换算在两次缓存之间。
0x14a 换算与充电器缓存明显不符。与 blkt 接近的现象不能证明两个通道接反。
quality 0 仅代表有效代码在表内，未确认物理传感器归属或精度。
原厂 pinctrl-spmi-gpio.c 第 501 行对高阻状态清除 MASTER_EN，WPSS52 的 GPIO2
却仍在使能。WPSS53 在 EE0 只观察两路本端引脚的类型、模式、上拉、输入、驱动和中断。
未读取 GPIO4 或任何数字电平，未更改任何 PMIC 引脚。仍不发布温度或改变充电策略。

## 2026-12-23 WPSS53 读回与 WPSS54 的 GPIO2 窗口

WPSS53 的 GPIO2 和 3 均为 LV 普通输入。两者 pull 为 4，下拉使能取决于
MASTER_EN，两个引脚分别为开、关。电芯 597490 µV，20.2 °C。0x14a 为
260077 µV，按充电器表为 50.8 °C。返回后原厂缓存分别为 20.4 和 21.7 °C。
见主根对应的 board-final 和 recovery_temperature 记录。

三份叠加树的 PM7325 GPIO2 只见于 chg_thm_default，且无输出或其他复用配置。
按相邻内核 pinctrl-spmi-gpio.c 第 64、501、623、865、910 行，模式 3 只在
完成 0x14b 并选定 0x14a 后，暂时清除 0x8946 的 MASTER_EN。要求 EE0 两路
APID 131、未注册、无使能或锁存中断、仲裁器无访问或待处理位。两次核对
类型、方向、功能、上下拉和驱动控制，改变前后均只接受已知配置。
退出时无论转换是否成功都独立检查 GPIO2 与 ADC7，原位恢复后再复核。
若引脚配置发生冲突，停止写入并作废本组温度。GPIO3 不改，GPIO4 只查路由。
第二入口以外不启用。模式 1 只读，模式 2 沿用继承的引脚状态。

## 电池服务的可选周期采集

模式 4 在首次采集成功、控制器和引脚恢复、GPIO3 已为高阻且电芯换算有效后，
向原有电池线程移交一次控制权。只有这个线程可再次发起采样。单调时钟间隔至少
30 秒，选 0x14b 进行 5 次转换，不再使用 0x14a 或对引脚写入。复用已注册的
上升沿回调，核对累计中断数量、初始状态和本轮增量。每组结束恢复选路、中断类型
与使能，并核对仲裁器。首次异常即停止本次启动的周期采样，关机期间不发新请求。

电池线程在 SM5714 的中断处理结束后调用，写入独立的 IORegistry 属性
T733CellTemperatureDeciC，按有符号 32 位、十分之一摄氏度解释。发布后读回核对。
电池缺失、读数出错、引脚冲突、异常中断、写入失败或关机时撤销该属性。
不覆盖 T733GaugeTemperatureDeciC，不修改供电、充电或温控设置。

## WPSS57 继承的 SM5714 设置

三份原厂叠加树与配对 TWRP 中的 20 个电池配置字段逐项相同，见主根
`logs/wpss56-pre-charge-dt.json`。常温浮充 4380 mV，高温 4150 mV。
最大输入和快充电流分别为 3000 和 3200 mA。主机核对这些参考值和温区边界，
不将其编译成设备控制指令。具体电流还取决于供电协商、温度与电池状态等条件。

每次电芯属性读回成功且 GPIO54 无待处理事件后，电池线程读取地址 0x49 的
0x13 至 0x15、0x18、0x1a 至 0x1b、0x22，并与本轮 STATUS1/2 对照。连续两遍
一致才报告工作模式、Q4、AICL、看门狗使能、输入限流、快充电流、浮充与截止电流。
状态变化时丢弃本次结果，总线错误时停止本次启动内的设置读取。保留原有电量计服务。
不读取清中断寄存器，不改充电参数。设置值和电量计读到的瞬时电流分别统计。

依据为相邻原厂内核 8d025943bccd 的 sm5714-private.h 第 79 行起和
sm5714_charger.c 的 chg_set_aicl、chg_set_wdt_enable、chg_set_topoff_current、
chg_get_input_current_limit、chg_get_charging_current、chg_set_enq4fet 和
chg_get_regulation_voltage。模式按 sm5714_charger_oper.c 保留原码。

## 21H461 的原生电池温度

2026-12-23，只读核对本机原版 044-76040-038.dmg 中的 powerd 启动配置、
System/Library/CoreServices/powerd.bundle/powerd 和 usr/libexec/thermalmonitord。
ARM64 指令清单和 REA 函数边界记录保存在主根 `work/power-refs/`，未修改系统程序。

* thermalmonitord 的 0x100009474 获取 IOPMPowerSource 服务，0x1000343d4 调用它。
  0x100034404 引用 0x1000819e8 的 Temperature 字符串对象，并在 0x100034410
  调用 IORegistryEntryCreateCFProperty。0x100034424 以类型 9 读取 int。
* powerd 的 0x100011454 至 0x100012310 函数中，0x100011e14 引用 0x100080ae8
  的同名对象，在 0x100011e58 以类型 9 取到栈上偏移 0x18。0x100011f04 重新取值，
  依次与 2500、3500、4000 比较并选择 KioskModeResidency 的四档计数。
  这与 25、35、40 °C 按百分之一摄氏度编码相符。这是依据系统程序推断的量纲。
  这条路径没有说明本机已进入展台模式或启用了相应的温控功能。
* XNU 的 IOPM.h 指定 kIOPMPSBatteryTemperatureKey 为 Temperature。
  IOPMPowerSource.cpp 的 setPSProperty 和 updateStatus 在设置变化时更新注册表并通知客户。

WPSS59 只使用 0x14b 五次转换成功且已读回的电芯值。保留 T733CellTemperatureDeciC，
将其乘 10 作为有符号 32 位 Temperature 数值，同时核对电源字典与注册表读回。
不把电量计内部温度或充电器温度当成电芯温度。采样失效、更新出错、设备缺失或退出时
撤销该属性。reads 为系统 powerd、thermalmonitord 成功获取这一项的累计次数。
tables 为属性有效时两个服务成功序列化整表的累计次数。只计固定的系统服务，不改变权限，
不输出调用者身份。整表计数不能证明客户已使用其中某个字段。
