# T733 76b 无线诊断

本文是早期 WPSS 实验的技术记录。历史构建号、相对路径和传输命令只用于解释当时的实现。
当前构建与保护条件见 [WPSS 指南](../../../docs/WPSS.md)，最新实机结果见 [驱动记录](../../../docs/DRIVERS.md)。
不要用历史指令创建部署包、操作设备或覆盖现有版本。

## 已实现的功能

- board.py 读取本机 Android 设备树，检查保留内存、IPCC 路由、SMP2P 条目、SMMU 和中断。
- WpssLayout.cpp 在电脑上检查原厂 ELF 分段。布局检查不能替代平台认证。固件没有随诊断模块打包。
- Smem.cpp 解析 SMEM v12 末尾的分区表，只查找 AP 和 WPSS 的私有分区。读取 617 和 616 状态条目的位置、478 的队列指针以及 479 和 480 的长度。仅解析 617 的入向状态，不读取队列载荷。两次观测不一致时放弃结果，这种检查无法替代完整驱动的跨处理器同步。
- WpssProbe.cpp 在显式指定 t733-wpss-probe=1 且 IOBSD 就绪时运行一次。若 2 MiB 地址区间与 XNU 管理的内存范围重叠则跳过。只申请只读、禁缓存映射，不启动无线处理器，不写共享内存，不调整电源，不发中断。系统本身仍会正常写入持久化 Data。

## 构建

先运行 source env.sh，再依次使用下列命令。candidate.sh 只在新的候选目录或尚未核验的构建中运行。

```bash
python3 -B rebuild76/wifi/check.py
python3 -B rebuild76/wifi/build.py
bash rebuild76/wifi/candidate.sh
python3 -B rebuild76/wifi/dual.py
python3 -B rebuild76/wifi/prepare.py
```

build.py 用已有 76b IOKit 编译记录生成独立诊断库。candidate.sh 在 device/build/wpss01 下创建独立配置，用 UniXNU 生成内核和单内核中间产物。dual.py 用 UniXNU 的 FAT 写入器保留原版文件并新增一个内核，回读全部文件。最终候选只有 device/build/wpss01/dual.img。prepare.py 只生成本机 TWRP 传输脚本和受保护的更新脚本。禁止把单内核中间产物或 dual.img 当成 BOOT 或整块 userdata 镜像。

## 日志判读

串口筛选 T733 WPSS。状态值见 Smem.h。只有 status=0 时后续长度、条目和队列状态有效。

| 状态 | 解释 |
| --- | --- |
| 0 | 分区可读，in 或 out 为 0 表示未找到对应的 SMP2P 条目。desc、tx、rx 代表 GLINK 描述符和队列字节数 |
| 1 | SMEM 全局头尚未初始化或保留位异常 |
| 2 | 版本不匹配 |
| 3 | 分区表或缓存行信息异常 |
| 4 | 没有找到 AP 和 WPSS 的私有分区 |
| 5 | 分区头、主机号、大小或空闲边界异常 |
| 6 | 条目布局、大小、标记或唯一性异常 |
| 7 | SMP2P 方向、版本或条目数异常 |
| 8 | 队列读写指针不符合长度或对齐要求 |
| 9 | 两次观测不一致，不能据此判断硬件状态 |
| 10 | 输入为空或区域大小不匹配 |

peer 的位 0 和位 1 分别代表 slave-kernel 和 wlan 存在。ready 仅描述采样时握手位和故障位的组合。条目可能来自上一次引导。不能仅凭 ready 判断芯片已上电、固件已启动或可以联网。

## WPSS01 实测后的离线工作

本机第二项读到私有分区 131072 字节、条目 478 为 32 字节、479 为 16384 字节。未看到 616、617 或 480。只诊断了 IOBSD 就绪时的状态。这里的“只读”仅针对无线共享内存，正常开机后系统仍使用原持久化 Data。

board.py 解析原厂设备树并检查 SMEM 使用 TCSR 锁 3、WPSS 代理时钟 xo、两路 RPMh 电源请求、QMP AOP 及出向条目顺序。384 是供电等级，不能当成微伏数值。源码对照使用同级 android_kernel_samsung_sm7325 下的 drivers/hwspinlock/qcom_hwspinlock.c、drivers/soc/qcom/{smem,smp2p}.c、drivers/rpmsg/qcom_glink_smem.c。

Outbound.cpp 在本地缓冲区生成 616 的最终布局。OutboundTest.cpp 使用合成的分区偏移和空闲边界，验证 16 字节记录头、340 字节 SMP2P 有效数据、4 字节填充及 master-kernel、wlan 的顺序。这些偏移和边界没有在平板采集。不能把模拟记录直接复制到实机。真实驱动需要本地线程互斥、跨处理器硬件锁、持锁重新解析和确认空闲边界，按协议分阶段发布、做内存屏障并发送 IPCC 通知。发现已有 616、对端活动或布局变化时必须重新评估。本阶段不修改实机共享内存。

部署记录见 BUILD-NOTES.zh.md。xw1 是从原 76b 单内核启动区升级的单次脚本。下一版须以实际 WPSS01 启动区为前置条件。正常使用选第一项 Boot UniXNU，无需再次初始化。

## WPSS02 主机握手和供电资源诊断

该版本仍从原版 76b 生成默认入口，第二项改用 T733 WiFi AP init，AP 在此指应用处理器。只在第二项且参数 t733-wpss-probe=2 时运行一次。WPSS01 镜像和代码继续保留。以下命令从项目根目录执行。

```bash
source env.sh
python3 -B rebuild76/wifi/check.py
python3 -B rebuild76/wifi/build02.py
bash rebuild76/wifi/candidate02.sh
python3 -B rebuild76/wifi/dual.py wpss02
python3 -B rebuild76/wifi/prepare.py wpss02
```

build02.py 生成独立的 libT733WpssLink.a，candidate02.sh 在 device/build/wpss02 单独构建。只使用最终双内核 dual.img。更新脚本 xw2 只接受已验证的 WPSS01 启动区。传输和回读脚本分别为该目录中的 stage.sh 和 readback.sh。已部署后不能重复执行更新。

Link.cpp 先进入本地互斥区，尝试一次 TCSR 3 号锁，持锁重新解析共享内存，检查分区别名、边界、空闲区、原有条目和静止的队列指针。只在 616、617、480 均缺失且既有 GLINK 队列符合预期时分阶段写入 616。先准备未公开的记录，核验后单次前移分配位置，检查解析结果和原队列，再释放锁。若已公开分配，不擅自将指针倒退。通过 IPCC 通知一次，客户端 24、信号 2。没有无线芯片上电、固件加载或射频操作。Resources.cpp 只读 AOP 的命令数据库，记录 CX、MX、XO 资源地址及选择值。StageFirmware.cpp 只在电脑测试中使用，不进入平板内核。

| 诊断字段 | 含义 |
| --- | --- |
| db | 0 成功，1 头信息错误，2 表越界，3 条目错误，4 无适用等级，5 资源缺失 |
| link | 0 新增记录，1 映射无效，2 本地忙，3 锁占用，4 未取得锁，5 分区错误，6 布局异常，7 已有活动或条目，8 采样变化，9 记录校验失败，10 分配提交失败，11 发布后复核失败，12 失去所有权，13 释放异常 |
| low / high | 本次尝试前空闲范围，以分区起点为基准。未进入规划时为 0 |
| plan | 仅在已完成规划时有效。0 可分配，1 布局异常，2 已有条目或活动，3 对齐异常，4 空间不足 |
| verified / notified | 340 表示重新找到有效长度为 340 的出向条目，1 表示已向 IPCC 写入通知。两者均不能证明固件已接收 |
| status / in / out / rx | 通知尝试后约 250 ms 重新只读采样，字段与 WPSS01 一致 |

后续供电工作应与 device/drivers/Adreno6xx/NativeAdrenoA6xxPower.cpp 的 RPMh、QMP 使用相协调。三星内核 drivers/soc/qcom/peripheral-loader.c 先向 AOP 发出 load_state 消息。subsys-pil-tz.c 先申请供电和时钟，再经平台认证接口处理固件元数据、内存范围和认证启动。设备树的 PAS ID 为 6。加载成功后仍需对端 SMP2P、GLINK 和 QRTR/QMI 服务，以及网络驱动。没有在本版尝试运行固件。

## WPSS03 原厂固件认证与短时上电

仅限 T733XXS9DYF1。本机私有构建含原厂无线固件，请勿公开分发。在项目根目录运行以下命令。

```bash
source env.sh
umask 077
python3 -B rebuild76/wifi/check.py
python3 -B rebuild76/wifi/build03.py
bash rebuild76/wifi/candidate03.sh
python3 -B rebuild76/wifi/dual.py wpss03
python3 -B rebuild76/wifi/prepare.py wpss03
```

默认第一项 Boot UniXNU 保持原版 76b。第二项 T733 WiFi PAS test 仅在 t733-wpss-probe=3 时运行一次。xw3 只接受原 WPSS02 双内核启动区，不能用于其他基线。

1. 先验证 MDT 和分段边界，发布主机 SMP2P 条目，等候 A642L 进入 GPU ready 并确认其 PAS 13 初始化完成。上限约 90 秒。
2. 确认原厂保留内存不与 XNU 管理范围相交。确认命令数据库与 WPSS02 实测一致，设备树选用 DRV2。检查两个活动 TCS 均空闲，查找唯一保留 GPU 供电请求的槽，记录主机 MX、CX 和 XO 选择值。在另一空闲槽操作，不降低原有选择值。使用已建立的 AOP 邮箱发送 96 字节 load_state 请求。
3. PAS 6 只走系统的认证流程。依次调用原厂元数据初始化、内存设置，复制 6 个段和各段零填充，再申请认证并启动。元数据占用 8 KiB 连续缓冲，保留至重启。只收集控制状态，未配置无线收发。正常路径观察约 4 秒以内，随后向平台申请关闭，确认成功后恢复原供电请求并通知 AOP。
4. 若 PAS 关停未获确认，保留资源，避免在处理器可能运行时撤电。若供电或邮箱超时，不能认定已恢复。实机异常时优先正常关机，回到默认原版，避免重复选择测试项。

在 USB 日志中筛选 T733 WPSS03，或运行 python3 -B rebuild76/wifi/observe03.py 180。phase 的 0 至 11 依次为预检、AOP 通知、供电、元数据、预留内存、复制、认证启动、观察、关停、供电恢复、通知关闭和流程完成。只有 PAS op=5 的 transport 与 rc 均为 0 才能认定平台接受启动。phase=11 不代表无线固件有应答，另查 sample 的 in、peer、kernel、wlan、rx 和 queued。记录的 off 表示 AOP 邮箱已消费消息，不能证明射频电源实测电压。若测试未进入上电阶段，停止和恢复字段为 0。

参考本机三星内核 drivers/firmware/qcom_scm-smc.c、drivers/soc/qcom/{subsys-pil-tz,peripheral-loader,rpmh-rsc}.c，以及 device/drivers/Adreno6xx/NativeAdrenoA6xxZap.cpp 和 NativeAdrenoA6xxPower.cpp。SCM 传输沿用本机现有 MIT 驱动，当前仅支持 64 位调用约定。

## WPSS04 补齐 GPU 启动请求

**2026-12-21 实机发现供电恢复异常，暂停使用第二项。** 目前启动请选第一项 Boot UniXNU。以下构建步骤用于离线复现。WPSS04 实测 phase=9、restored=0，未见 PAS 6 调用。关机前 Data 已卸载。后续先做只读检查，保留首次失败阶段及恢复阶段的独立记录。见项目根目录 BUILD-NOTES.zh.md。

WPSS03 在本机止于 gpu=0 zap=0，未进入无线供电阶段。76b Linux 打包脚本没有包含上游启动 t733-adreno 的用户态程序。WPSS04 将同一个 Start=true 请求放在第二项的内核工作线程中。NativeAdrenoControl 仍执行管理员权限检查。不会启动远程调试服务，也不会改写持久化 Data 中的插件。第一项继续使用本机原版 76b。

在项目根目录运行以下命令。检查脚本从 Pas.cpp 提取实际的 requestGpu 和 gpuReady 函数，以模拟对象验证调用和释放路径。实机的设备匹配、权限、GPU 和无线认证结果都以串口为准。

```bash
source env.sh
umask 077
python3 -B rebuild76/wifi/check.py
python3 -B rebuild76/wifi/build03.py wpss04
bash rebuild76/wifi/candidate03.sh wpss04
python3 -B rebuild76/wifi/dual.py wpss04
python3 -B rebuild76/wifi/prepare.py wpss04
```

第二项 T733 WiFi GPU + PAS 使用 t733-wpss-probe=4。xw4 只接受已核验的 WPSS03 启动镜像。监视命令为 python3 -B rebuild76/wifi/observe03.py 220 wpss04。

- control prior=0 rc=0 表示本次请求被接受。prior=1 表示已请求过，驱动不再重复请求。GPU 启动上限约 90 秒，等待服务匹配另有 15 秒上限。
- GPU 步骤 7、ZAP 步骤 6、传输和结果均为 0 才允许进入后续检查。用串口 gpu 核对 published、submitted 和 completed，单独记录 Metal 渲染是否实际产生任务。
- 后续无线状态及关停判据沿用 WPSS03。控制服务未匹配、请求被拒绝或 GPU 未就绪时，在无线供电前退出，不要重复启动测试项。

## WPSS05 只读采样

第二项 T733 WiFi RSC read only 使用 t733-wpss-probe=5。原版 76b 默认入口不变。仍通过 NativeAdrenoControl 启动 GPU，GPU 驱动会照常申请其所需的电源、时钟并执行自身认证。诊断模块只读 DRV2 寄存器，未链接 WPSS 供电、固件加载或共享内存发布代码。只读范围限于供电诊断，操作系统运行期间仍会写入 Data。

在项目根目录构建和检查，以下步骤不会访问平板。

```bash
source env.sh
umask 077
python3 -B rebuild76/wifi/check.py
python3 -B rebuild76/wifi/build05.py
bash rebuild76/wifi/candidate03.sh wpss05
python3 -B rebuild76/wifi/dual.py wpss05
python3 -B rebuild76/wifi/prepare.py wpss05
```

xw5 只接受已核验的 WPSS04 作为前置状态。采集用 python3 -B rebuild76/wifi/observe03.py 220 wpss05。给 report05.py 传入本次 raw 文件路径，检查三组样本是否完整。它会拒绝缺项、相互矛盾的重复行和崩溃记录。

- 在 GPU 就绪后、再过约 200 ms 和 1800 ms 各采一次。所有寄存器值按十六进制输出。全局 irq_en 和 irq 的第 0、1 位分别对应两个槽，irq 在每次采样开始和结束时各读一次。
- ctrl、status、enabled、wait 分别对应控制、槽状态、命令使能与等待掩码。addr017 和 votes017 记录第 0、1、7 条命令的地址和数据。cmd 记录每槽前 8 条命令的状态。GPU 供电请求留下的地址特征可用于识别曾用槽，不能凭地址断定仍有请求在飞。
- done=3 gpu=1 表示采集完成。冷启动后无法直接复原上次超时瞬间的寄存器，静态状态也无法证明新的供电请求一定能完成。不能据此清理活动命令槽。

## WPSS06 单次等值命令

第一项 Boot UniXNU 保持 76b 原样。第二项 T733 WiFi RSC equal 调用原有的 GPU Start 接口。GPU 和 ZAP 就绪后，EqualProbe.cpp 映射 DRV2，EqualVote.h 核对 WPSS05 的硬件配置和槽 0 状态。槽 1 必须空闲、未使能，目标三条命令的控制字段和状态必须为零。仅当 GPU 留下的 MX、CX、XO 地址与值精确匹配时，才向槽 1 提交相同的 2、2、3。未提高请求值，未向 WPSS 发送 AOP、SMP2P 或 PAS 命令。

- 参考三星内核 drivers/soc/qcom/rpmh-rsc.c 和 device/drivers/Adreno6xx/NativeAdrenoA6xxPower.cpp。0x10100 是 ISSUED 和 COMPL 位掩码。命令状态从全零变成两位都置位，且槽状态回到本机空闲值 1，才允许清理。irq_seen 只是轮询期间观察到的 IRQ_STATUS 位集合，不能证明中断线的实际电平。
- 每轮等待约 1 ms，前 100 次采样可正常通过，第 101 至 501 次完成记为 late。线程调度会影响实际用时。清理时先撤触发再清 AMC，检查启用和等待掩码归零，恢复命令字段。若槽 1 有挂起位，仅写 2 到清除寄存器。不写 IRQ_ENABLE。硬件命令状态只读，不尝试清除，也不复用已完成的命令。
- submitted 记录触发写操作，complete 记录三条命令都完成，cleaned 记录槽配置已清理，gpu 记录 GPU 和原槽状态复核。此处不验证升高供电之后的降档。超时不强行清忙槽。若已发出且清理未确认，应正常关机并停用第二项，先分析日志。
- 在项目根目录运行下列离线命令。新包只接受已验证的 WPSS05 作为前置状态。已生成 verified 的输出目录受保护。

```bash
source env.sh
umask 077
python3 -B rebuild76/wifi/check.py &&
python3 -B rebuild76/wifi/build06.py &&
T733_JOBS=6 bash rebuild76/wifi/candidate03.sh wpss06 &&
python3 -B rebuild76/wifi/dual.py wpss06 &&
python3 -B rebuild76/wifi/prepare.py wpss06
```

实测时用 python3 -B rebuild76/wifi/observe03.py 220 wpss06 观察新启动，给 report06.py 传入本次 raw 文件路径复核。若命令已完成且 irq_seen=0，后续版本不能仅依赖该槽的中断位。若 irq_seen=2，应继续排查原请求所用的值、时序和其他条件。两种结果都不能直接证明 WPSS04 失败的唯一原因。

实机已验证 WPSS06，日志 session.raw。第二次轮询读取三个 0x10101，irq_seen=0，cleaned=1，最后 done=1。只依赖槽 1 中断位会遗漏这次观测到的完成。后续连续请求仍需单独验证每次状态的新鲜性。详见 BUILD-NOTES.zh.md。

## WPSS07 短时供电请求和恢复

第二项 T733 WiFi Rail cycle 在正常启动 GPU 后，只读检查本机 CMD DB，校验 cx.lvl、mx.lvl 及 xo.lvl 的地址和索引。按板级 DTS，CX 与 MX 的代理请求等级均为 384。索引表示请求档位，不能换算成实测电压。此版不发 AOP 消息、不写共享内存、不加载 WPSS 固件。第一项 Boot UniXNU 维持 76b。

三星源码 drivers/soc/qcom/rpmh-rsc.c 的 __tcs_buffer_write 按命令位置设置使能位，主动请求路径 tcs_write 通常从位置 0 开始。此版采用分组以防上一组命令完成位残留。只有配置、GPU 槽和先前基线一致，且目标字段未用时才继续。所有动作均使用 DRV2 的槽 1。三条命令依次为 MX、CX、XO。

|步骤|命令位置|使能及等待掩码|请求索引|
|---|---|---|---|
|guard 等值预检|6 至 8|0x1c0|2、2、3|
|raise 升档|3 至 5|0x38|8、6、3|
|restore 恢复|0 至 2|0x07|2、2、3|

- 预检未通过不会升档。恢复使用 WPSS06 验证过的 0 至 2。升档后没有人为延时或中间日志，清理后立即检查恢复位置并提交。未改中断使能或 GPU 槽。
- 升档结果即便为 late，若完成且清理成功、后续前置条件满足，仍执行恢复。恢复准备失败时仅在尚未发触发命令且清理通过的情况下重试一次。繁忙、状态过期、无法确认归属或可能已触发的命令不能强清或盲目重发。
- safe 代表软件检查结果。raised_request 仅表示尝试触发。restored 表示独立的恢复请求完成。若已尝试升档但无法确认恢复和清理，应立即正常关机，避免再选第二项。done=1 还要求三步都正常、无超时和重试。即使全部通过也不能单独证明电源实测电压、固件应答或联网。

离线构建在项目根目录运行，前置镜像固定为 WPSS06。

```bash
source env.sh
umask 077
python3 -B rebuild76/wifi/check.py &&
python3 -B rebuild76/wifi/build07.py &&
T733_JOBS=6 bash rebuild76/wifi/candidate03.sh wpss07 &&
python3 -B rebuild76/wifi/dual.py wpss07 &&
python3 -B rebuild76/wifi/prepare.py wpss07
```

observe03.py 240 wpss07 用于监测新启动，report07.py 接受串口 raw 路径并逐项复核。异常情况下先检查 safe、raised_request 和 restored，再检查各步的 result、cmd 和 cleaned。目录中的 verified 仅用于标识离线镜像通过，实机仍需 TWRP 的 WPSS07_OK、主机 WPSS07_VERIFIED 和新串口采样来确认。

实机 WPSS07 记录 session.raw。三步依次完成，均 polls=2、irq_seen=0，状态为三个 0x10101，完成后清理通过。safe=1 raised_request=1 restored=1 retry=0 done=1。仅确认电源控制器完成了请求和恢复，未启动无线固件。

## WPSS08 原厂签名固件短时启动

第一项仍为原版 Boot UniXNU。仅第二项 T733 WiFi PAS cycle 采用 WPSS07 验证过的三组命令，原厂 CMD DB、GPU 就绪、SMEM、供电和固件布局等检查都必须通过。不会修改原厂固件、关闭认证、扫描接入点或连接网络。

使用本机 T733XXS9DYF1 的 wpss.mdt 和八个分片，逐文件匹配 SHA256SUMS。核对依据是同级三星源码 drivers/firmware/qcom_scm-smc.c、drivers/soc/qcom/peripheral-loader.c 和 drivers/soc/qcom/subsys-pil-tz.c。仅向为 WPSS 预留的 25 MiB 区域装载段。PAS 外设号为 6，操作顺序为元数据 1、内存 2、认证并启动 5、停机 6。每步都需要 transport=0 和 rc=0。启动后每约 20 ms 观察一次，最多 200 次。仅读取共享区状态和队列长度，不消费消息。结束后只在停机得到确认或者从未取得 PAS 所有权时才允许撤回供电并通知 AOP 关闭。AOP 消费关闭消息不能证明实际电压。

- safe=0 需要立即检查停机和供电结果。尝试升档后若未确认恢复、或已初始化但未确认停机，应优先正常关机，不要再次选择测试入口。
- stage 保留最后到达的固件阶段。started=1 对应 PAS 接受启动。responded=1 表示观察到新的入向记录或接收队列。ready=1 需要连续两轮有效快照同时满足握手位和双向队列条件。fault 记录异常标记，queued 是观测到的最大接收队列字节数。
- done=1 还要求供电流程完整、未重试、停机确认、AOP 关闭消息被消费和 GPU 就绪。此时无线处理器已请求停机。当前测试不提供网络服务。

在项目根目录离线构建，前置启动区为已校验的 WPSS07。

```bash
source env.sh
umask 077
python3 -B rebuild76/wifi/check.py &&
python3 -B rebuild76/wifi/build03.py wpss08 &&
T733_JOBS=6 bash rebuild76/wifi/candidate03.sh wpss08 &&
python3 -B rebuild76/wifi/dual.py wpss08 &&
python3 -B rebuild76/wifi/prepare.py wpss08
```

实测用 observe03.py 240 wpss08 采集状态，用 report08.py 加本次 raw 文件路径检查完整成功记录。若 UART/USB 断开，缺少日志时不能推断已经停机。

### WPSS08 实测及 WPSS09 续调处理

WPSS08 在 PAS 元数据请求上记录 transport=1 rc=-1。主机已恢复供电请求，未进入固件复制或认证启动。旧代码执行到循环上限时产生本地 -1，不能用它判断签名。平时开机使用第一项 Boot UniXNU，避免重复运行 WPSS08 第二项。

WPSS09 使用 ScmCall.h 保留同一请求的参数和返回的 x6，只在设备忙时等待后重发原请求。每个操作最多续调 4096 次，忙重试上限单独计数。传输未完成时记录 rc=unknown。若 pending=1，不再发送新的 PAS 操作，也不在所有权未明时撤回供电。监测器会报告需要处理的状态。请正常关机并在关机后拔掉 USB。不要自动重试、初始化 Data 或重复选测试项。

从项目根目录离线构建。前置镜像需匹配已核验的 WPSS08，命令不访问平板。

```bash
source env.sh
umask 077
python3 -B rebuild76/wifi/check.py &&
python3 -B rebuild76/wifi/build03.py wpss09 &&
T733_JOBS=6 bash rebuild76/wifi/candidate03.sh wpss09 &&
python3 -B rebuild76/wifi/dual.py wpss09 &&
python3 -B rebuild76/wifi/prepare.py wpss09
```

仅在另获实测授权后使用第二项。采集用 `python3 -B rebuild76/wifi/observe03.py 240 wpss09`。完整成功记录用 `python3 -B rebuild76/wifi/report08.py "$capture" 9` 复核。每个 PAS 操作均需有 SCM 统计、pending=0、transport=0 和 rc=0。即使看到 SpringBoard 也要单独检查握手、停机和恢复状态。完成本测试仍不提供网络服务。

#### WPSS09 实机基线

2026-12-21 已验证 PAS 6 的元数据初始化、内存设置、认证启动和停机均成功。元数据续调 18 次，认证启动续调 15 次。串口报告 samples=3 responded=1 queues=1 ready=1 fault=0 queued=8，停机及恢复请求均已确认。可用以下命令复核。

```bash
python3 -B rebuild76/wifi/report08.py logs/t733-console/session.raw 9
```

本轮只检查接收队列长度。下一步先对照同机三星内核 drivers/rpmsg/qcom_glink_native.c 的 struct glink_msg，验证队首 8 字节是否为版本消息。先保持队列指针不动，不根据长度假定命令类型。当前测试完成后无线处理器已停机，无法联网。

### WPSS10 版本协商与通道识别

第二项 T733 WiFi GLINK v1 沿用 WPSS09 的启动、观察和停机流程。在同一轮测试中验证版本头、发送主机 VERSION 和 VERSION_ACK、等待对端确认，并查看对端是否发出 IPCRTR OPEN。成功条件分两层，先验证协商，再单独报告通道请求。没有发送 OPEN、OPEN_ACK 或数据，也没有扫描或联网。

- 依据同机三星内核 drivers/rpmsg/qcom_glink_native.c、qcom_glink_native.h、qcom_glink_smem.c 和本机 DTB。GLINK 通知使用 IPCC 24/0，原有 SMP2P 使用 24/2。
- 仅在两次就绪且主机发送环初始为空、接收环只有一个 8 字节版本头时启动。两条主机消息合计 16 字节，版本 1，功能位取对端与本机支持的 bit 0 的交集。写后核对再发布。仅移动主机 TX head 和 RX tail，OPEN 只读，不返回确认。
- 报告中的 sent=1 代表已经通知，ack=1 代表看到匹配的版本确认，drained=1 代表对端已取走两条主机消息。ipcrtr=1 仅表示识别出请求，仍未建立通道。检测到无效状态、超时或测试结束后进入原停机及供电恢复流程。
- 编译前运行 check.py。构建、打包和准备脚本与 WPSS09 相同，版本参数改成 wpss10。离线包用前置 WPSS09 镜像核验，写入范围仍为 userdata 内偏移 8948 MiB 的 512 MiB。监测用 `python3 -B rebuild76/wifi/observe03.py 240 wpss10`，复核用 `python3 -B rebuild76/wifi/report08.py "$capture" 10`。

#### WPSS10 实机基线

日志 session.raw 用 report08.py 的版本参数 10 复核通过。VERSION 1，对端能力 0x7，选中 0x1，确认及发送队列清空均已观察到。三个 OPEN 里包含 IPCRTR（此次对端 ID 为 2，下一次应动态识别）。处理器已按计划停机，供电恢复已确认。下一项可在单次测试中按序处理 OPEN、交换 IPCRTR 通道确认、验证接收缓冲区协商并观察 QRTR 初始控制消息。需单独授权扩大消息范围，继续保留停机与恢复检查。

### WPSS11 IPCRTR 与 QRTR HELLO

第二项 T733 WiFi QRTR Hello 在一次启动中依次验证 PAS、GLINK 版本、IPCRTR 双向打开、收发缓冲区协商和 QRTR HELLO。以本机三星内核 drivers/rpmsg/qcom_glink_native.c、net/qrtr/qrtr.c、net/qrtr/Kconfig、include/uapi/linux/qrtr.h 和原厂 DTB 为依据。使用本机默认主机节点 1 和初始自动对端地址，动态识别对端通道编号。仅发送一条固定的 QRTR HELLO，不查询业务服务或扫描网络。

- 仅响应 IPCRTR 的打开请求，越过其余 OPEN 时不向其发送确认。通道名与对端编号要再次匹配。发送和接收的指针分别由各自所有者更新，取模 16384，保留 16 字节余量。发送前后核对描述符和消息。
- DTB 的 qcom,intents 为 2048×5、8192×3、17408×2。本轮仅使用最小档，先公布一项，必要时按请求提供一个额外的缓冲区编号。按顺序读取环中独立完整的消息，拒绝分片和超过 2048 字节的报文。
- sent 表示已经发出主机 HELLO，received 需要符合格式的对端 HELLO，complete 需要匹配的 GLINK 接收完成消息，drained 代表芯片消费了发送队列。对端可独立先发 HELLO，不能据此推断响应的因果关系。还必须验证 PAS 停机、供电恢复和 GPU 状态。
- 检查顺序同 WPSS10，构建参数使用 wpss11。使用 `python3 -B rebuild76/wifi/observe03.py 300 wpss11` 采集，用 `python3 -B rebuild76/wifi/report08.py "$capture" 11` 复核。

### WPSS11 实机结果

2026-12-21 记录 session.raw 通过版本 11 复核。IPCRTR 双向打开，已交换接收缓冲区。主机发送一次 HELLO，收到对端 QRTR v1 HELLO，并观察到 GLINK 完成通知和发送队列排空。对端通道号 2 和节点号 13 仅为本次观测值，后续仍应从消息解析。已停机并恢复供电请求。下一项可在同一次启动内接收 QRTR 服务公告、处理缓冲区复用并确认是否出现 WLAN 固件服务。

### WPSS12 WLAN 固件服务

第二项 T733 WiFi WLFW 沿用 WPSS11 的短时启动和停机流程。读取 AOP 命令数据库中 smpb1、smpb7、smpb8 三项 VRM 资源标识，不提交这些资源的请求。IPCRTR 使用 5 个 2048 字节的接收缓冲区和 GLINK 完成复用通知。等待 QRTR 节点 13 的 0x45 服务、版本 1、实例 3。服务端口取自实际公告。主机端口 0x4000，仅在芯片内部使用。

依照三星内核 drivers/soc/qcom/icnss2/{main,qmi}.c 和 drivers/net/wireless/cnss_utils/wlan_firmware_service_v01.{h,c} 依次发送 0x20 注册、0x34 主机能力、0x24 设备能力、0x4c 设备信息。未声明可用 DMA 地址空间，未设置射频电源，未映射固件返回的设备窗口。板号缺失时沿用三星默认值 255，须以 fields 位 1 区分是否实际收到板号。窗口长度至少 2 MiB。使用 report08.py 版本参数 12 核验发送、独立应答、完成通知、队列、供电和停机状态。失败时先判断 safe、stopped、restored 和 pending。

BoardTransfer.h 和 BoardTransferTest.cpp 仅在电脑测试，将原厂 regdb.bin 和四份候选板级文件分别按 6144 字节分段，逐包模拟 0x25 确认并比对原文。未知天线配置不得当作已确认的默认配置。WPSS12 内核未包含该传输模块。后续需要单独落实供电、板级配置、WLAN DMA、控制及数据队列、扫描与本机选网。

### WPSS12 实机异常与 WPSS13 离线验证

WPSS12 已部署。实测发现 WLFW 版本 1 实例 3，注册发出后遇到第二次 GLINK 命令 7 停止。未收到注册应答，未获得板号。另有 vrm valid=0，未启用射频。PAS 停机及供电请求恢复均确认。详见 BUILD-NOTES.zh.md。

WPSS13 按三星驱动对已公布的可复用缓冲区重复确认，记录申请次数和长度。WlfwTest.cpp 以合成消息复现 42 条和 296 字节的停止位置，并测试修正流程及超限拒绝。资源表诊断 seen 和 invalid 位 0、1、2 分别对应 smpb1、smpb7、smpb8，smpb 位图按编号记录匹配。report08.py 参数 13 单独返回 vrm_identified。即使 QMI 测试通过，也不能据此认定射频供电可用。WPSS13 实测结果见下文。

### 板级文件的离线传输测试

BoardSession.h 在电脑端模拟已完成四条 WLFW 控制请求后的传输。先处理 4 段 regdb.bin，再处理选定的 10 段板级文件。每次申请前检查 GLINK 缓冲区大小，保留 16 字节环形队列余量，同时等待 GLINK 完成和匹配的 QMI 成功响应。按本机三星内核 net/qrtr/qrtr.c 的流量控制下限 5 设置确认位，等待匹配的 RESUME_TX 后才发送下一段。响应支持 WLAN 服务定义的可选 host_bdf_data 字段。包缓存由调用方提供，未引入内核栈上的大数组。这部分没有链接进 WPSS13。不能从模拟测试推断本机已经完成校准或具备射频收发能力。

使用本机文件计算 git hash-object，与 Project-Aloha/windows_oem_samsung_gts7fewifi 的树 9abbaab8bd658d81b300349961d116adb407a35c 中 Platform/Drivers/WLAN/Core 的四份同名板级文件及 regdb.bin 一致。对应 Gts7fewifi_wlan.inf 的 BDFileName 为 bdwlan.elf，作为默认值的参考。三星内核 icnss2/main.c 的 ant_from_macloader 默认值为 0，icnss2/qmi.c 在板号 255 时根据天线选择 1、2、10 使用对应变体。上述参考不能证明这台平板曾经使用哪份文件。

### WPSS13 结果与 WPSS14 供电资源检查

WPSS13 成功处理两次 52 字节的重复请求，四条 QMI 请求全部通过。板号字段缺失，默认值 255。窗口信息为 0x61e00000、2 MiB，仅作为元数据。三个 smpb 名称均找到，地址检查全部未通过。无线处理器已停机，供电已恢复。详见 BUILD-NOTES.zh.md。

RemoteIntents.h 和 BoardSessionTest.cpp 在主机上按三星 qcom_glink_send 的规则选择能容纳当前请求的最小缓冲区，区分释放和复用，处理重名、容量和完成顺序。测试使用四个候选文件，未将这些文件发送到平板。

WPSS14 复用 RscProbe.cpp，增加 VrmAudit.h 和 VrmProbe.inc。只读映射 0x80860000 的 128 KiB 和 DRV2 的 64 KiB。保留原来的 GPU 启动请求，不启动 WPSS 或提交无线供电请求。报告中的掩码按 smpb 编号移位，目标 1、7、8 合计 0x182。dup 是名称重复，group 是组不符，type 是地址类型不符，low 是低两位非零，alias 是两条记录的原始地址相同。掩码只供排查。不可直接对结果发出电源命令。

构建时先 source env.sh，运行 python3 -B rebuild76/wifi/check.py、python3 -B rebuild76/wifi/build05.py wpss14，再运行 candidate03.sh、dual.py、prepare.py，三者均用参数 wpss14。采集用 python3 -B rebuild76/wifi/observe03.py 300 wpss14，复核用 python3 -B rebuild76/wifi/report14.py "$capture"。复核成功表示三份表记录一致，仍要单独检查每个异常掩码。

board.py 检查本机 ICNSS2 的 DMA 池、IPA 子区、MSI 和一致性属性。以三星 drivers/soc/qcom/icnss2/main.c 的 msi_config 和 icnss_resource_parse 为依据，MSI 数据为 SPI 编号加 32。CE 使用 800 至 809，DP 使用 810 至 827，剩余四项未分配。qcom,cmd_db_name 指向 smpb7。HostRangesTest.cpp 只在主机上模拟 qmi.c 的 wlfw_host_cap_send_sync 和 wlan_firmware_service_v01.c 的 0x1f 固定三组 64 位地址及长度。添加后 QRTR 整包将占 112 字节，连同 GLINK 头占 128 字节，超过现有 encode 的 72 字节写入前提。接入前需重新校验外层数组余量、设备窗口和 SMMU 的实际所有权。没有向固件声明这些地址，没有配置 DMA。

### WPSS14 观测与 WPSS15 读取

实际观察到每个目标两条同名同址记录，三次采样一致。smpb1、smpb7 和 smpb8 分别为 0x40000、0x40100 和 0x40200。VrmBindingsTest.cpp 复现之前将重复一律当作冲突的问题。WlanResources.h 从版本 15 起只接受一致的重复项，保留其他冲突检查。report14.py 的 unique_bindings 会去除一致重复项。

WPSS15 在二次采样一致、GPU 状态正常且 DRV2 第二槽空闲后才开始。它需要对空闲命令槽写入读取指令，一次只启用一个未使用的命令位置，检查完成与清理后才能进行下一条。CMD_MSGID 为 0x108，写位清零。每个目标按电压、开关、模式读三个原始值。禁用无线固件和射频写请求。原始响应的归属、物理电压、其他客户端的投票仍需独立检查，不能把响应直接当作恢复用的写入值。遇到超时、清理失败或槽不空闲，保持记录，停止重试。

构建步骤同 WPSS14，参数 wpss15。使用 observe03.py 300 wpss15 监测和 report15.py 核对。要求 9 个地址、状态、读数、完成数和清理数一致。若读数全为 0，仅记录观察结果。蓝牙与 Wi-Fi 共享这三个资源，不能根据这组读数推断可以关闭供电。

### WPSS15 实机结果

三路 VRM 的电压、开关、模式命令全部完成和清理，九项原始值全为零。report15.py 只校验报文和完成状态。没有依据将结果当作恢复值。实测文件见 BUILD-NOTES.zh.md。

### WPSS16 对照读取

按顺序读取已有 TCS0 GPU 请求的 MX、CX、XO 三个地址，再读 WPSS15 的九项 VRM，最后重新读三个 GPU 请求。每条使用 TCS1 的新位置，等待完成并清理。硬件报告 16 个位置，使用 0 到 14，15 留空。读取请求为 0x108。与 WPSS15 一样，不发 VRM 写请求，不加载 WPSS。report16.py 分开核对命令完成、清理和 ARC 对照。reference 掩码的低三位和高三位分别表示前后两次是否匹配 GPU 记录 2、2、3。done=1 仅表示全部读取和清理通过。即使 reference=3f 也不能证明 VRM 返回的是独立 AP 请求。若结果与预期不符，停下实机测试，不从读取值直接生成电源恢复请求。

构建使用 build05.py wpss16、candidate03.sh wpss16、dual.py wpss16、prepare.py wpss16。观察器使用 observe03.py 300 wpss16，复核使用 report16.py 加原始串口记录路径。

### 板级配置与 CPR 的电脑端验证

BoardWire.h 将 BoardSession 和 RemoteIntents 接到 QRTR v1/v3 的会话收发，处理两个方向的 RESUME_TX。测试从四份本机候选文件分别生成 14 段，覆盖 8 种报文格式与到达次序，按本机 net/qrtr/qrtr.c 的 qrtr_send_resume_tx 交换端点。使用调用方的发送缓冲区。尚未接入内核队列或固件通知。

三星内核 drivers/net/wireless/cnss_utils/wlan_firmware_service_v01.c 的 wlfw_cap_resp_msg_v01 中，0x16 为可选 32 位 voltage_mv。drivers/soc/qcom/icnss2/qmi.c 在其存在时调用 power.c 的 icnss_update_cpr_info。该函数在独立的无线 TCS 表中查找匹配的非零电压记录，并考虑蓝牙下限。此处与 AP 的 DRV2 命令槽分开处理。原厂设备树 tcs_cmd 为 0x0b2e5510 长 0x5c0，未做任何访问。Wlfw.h 仅在 WPSS_VERSION >= 17 时保存该字段和存在标志。CprTest.cpp 只在电脑端模拟，数值不进入电源控制。

S8B 的 qcom,init-mode 为 1。三星 drivers/regulator/rpmh-regulator.c 引用 qcom,rpmh-regulator-levels.h，其中 1 表示 RET，pmic5-hfsmps 对应模式 3。不可套用另一个同名宏定义不同的 qcom,rpmh-regulator.h。S1B 和 S7B 没有声明初始模式。三者均没有 qcom,send-defaults，初始配置本身不能证明当前请求。

### WPSS17 固件能力和缓冲区

WPSS17 的短时 PAS 周期沿用 WPSS13。先核验 WPSS14 读取的完整资源表，通过后才进入供电周期。仍发送 0x20、0x34、0x24、0x4c 四项控制请求，不启用 WLAN 射频供电，不访问固件提供的寄存器窗口或独立无线 TCS。0x24 的 0x16 字段表示固件报告的 CPR 数据，0x1b 字段表示链能力。存在标志和原始值分别保存。链能力不是板号或天线文件编号。仅用已发布的缓冲区，RemoteIntents 最多记录 64 项。free 仅统计不少于 128 字节的可用项，available 和 smallest 对应可用于最大 6224 字节 QRTR 包的项数及其中最小容量。上述数值是停机前保留的会话状态，不能跨启动复用。构建用 build03.py wpss17、candidate03.sh wpss17、dual.py wpss17、prepare.py wpss17。观察用 observe03.py 300 wpss17，实测核验用 report08.py 加原始串口路径及 17。

电脑模拟的 BoardWire 额外分流 0x21 固件就绪、0x38 初始化完成、0x2b MSA 就绪、0x2c 引脚结果、0x3e 校准完成。FirmwareEvents.h 只验证报文，不映射或读取事件所指的内存。模拟覆盖通知插入最后一段应答前、最后应答后反向流控及无效 TLV。板级传输未链接到 WPSS17。

### WPSS17 实机结果

固件返回 949 mV。三星 icnss2/power.c 对 smpb7 的独立 TCS 数据采用 max(950, reported) mV。本次只读取固件报告，无写入。30 个至少 128 字节的空闲项中有 1 个 8320 字节的项，需等待复用确认后再发下一段。未报告板号和链数。

### WPSS18 供电表与原厂监管数据库

按三星 icnss2/power.c 的 icnss_update_cpr_info 读 0x0b2e5510 的 0x5c0 字节范围。仅在无线处理器运行、四项控制请求成功、队列空闲时，通过只读映射依次读取 8 组各 5 个命令的地址，仅对命中 smpb7 的项读取数据。要求两次相同并且最高非零值唯一。偏移按相对起点的数据字报告，未写入此表。该值表示已存储的请求，不能据此推断独立主机投票或物理电压。

第二项 T733 WiFi RegDB 将本机 T733XXS9DYF1 的 regdb.bin 传给已通过 PAS 的原厂 WPSS。按 qmi.c 的 ICNSS_BDF_REGDB 类型 4，事务 5 到 8，三段 6144 字节加一段 5846 字节。仅暂存于运行中的固件。每次发送使用独立的静态 6240 字节空间，要求队列空闲且已收到上次发送的 GLINK 完成及 QMI 成功应答，处理双向 QRTR 流控。原始文件共 24278 字节，4 个封装的数据包共 24664 字节，另计流控和队列确认。设备、端口、能力与 WPSS17 不一致时退出。未传天线配置，未修改射频电源，未启用射频收发、扫描或连接。停机和供电恢复沿用 WPSS17 的强制清理。

编译使用 build03.py wpss18、candidate03.sh wpss18、dual.py wpss18 和 prepare.py wpss18。运行 check.py，串口观察器用 observe03.py 300 wpss18，复核用 report08.py 加采集路径及 18。

### WPSS19 和 ath11k 适配进展

WPSS18 在首段后报 regreply，无法由此判定是流控包还是固件拒绝。三星 net/qrtr/qrtr.c 的第 5 个事务可要求对端确认，RESUME_TX 可能来自控制端口。参考 Scion-Project/scion-kernel 的 drivers/wifi/hakios.wifi.c，WPSS19 不主动要求 QRTR 确认，仍响应对端请求，每段必须等 GLINK 和 WLFW 确认。拒包时记录类型、长度和 QMI 头部字段，不记录内容。未改变射频供电。
    
build-ath11k.py 固定 Scion be1eaeee74525541faaa20f8f4ca77609293f0f6 及其 XNU 头、Linux 和 FreeBSD 版本，使用本机 ld64 生成 iOS 17 arm64 独立目标。执行 python3 -B build-ath11k.py 可重新生成 ath11k-host/ath11k.o 和 missing-76b.txt。首轮 18 个 ath11k 编译单元，0 个自动桩，仍需 30 个平台接口、9 个 QMI 接口。未链接到测试内核。docs/devices/redwood.md 的 WCN6750 参考设备不是 T733，禁止复用其固件、板级参数和设备地址。

### WPSS20 与 USB 自动返回

安装和日志索引见工作区 BUILD-NOTES.zh.md。原版 76b 不变。第二项传入 t733-usb-return=1 与 t733-wpss-probe=20。终端只在 14 个分段均已完成、固件初始化事件出现一次、无线关闭及供电恢复完成、Data 和桌面通过检查时自动请求返回。固件应答与事件分开记账，最后应答后最多再等 40 个空闲轮次，总采样上限仍为 200。check.py 的 44 组验证包含 16 种分段和通知时序及 10 份错误报告。WPSS20 测试内核未链接 ath11k。

T733XXS9DYF1 的 /vendor/bin/hw/macloader SHA256 为 （仅本地留存）。ELF 0x2304 至 0x2318 以 .ant.info、/sys/wifi/ant、长度 2 调用 0x2f54，源路径为 /data/vendor/conn/.ant.info。源文件不存在时不会写入。三星 icnss2/main.c 中 ant_from_macloader 初值为 0，1、2、10 对应 qmi.c 中的带后缀文件。缺少旧安卓数据时，不能由文件传输成功推断天线型号。实时设备树确认 rome_cable 指向 GPIO 18 和 19。未调用会改变 GPIO 方向的三星 wificable 接口，也未请求可能切换复用的 GPIO 句柄。

运行 live-board.py 可只读比对本机 TWRP 与 vendor_boot 的无线 14 项和 SMMU 5 项属性。WLAN SID 0x1c00、mask 1，IOVA 池 0xa0000000 至 0xafffffff，后面 64 KiB 为 IPA，二者不能混用。设备树一致不表示运行时页表已准备好。

### ath11k 独立适配与 WPSS21

`bash rebuild76/wifi/check-bridge.sh` 在电脑测试。构建器使用 build-ath11k.py 已固定的 Scion 源码和 XNU 头文件，增加同一版 hakios.qrtr.h 的摘要校验。只抽取通用 QMI 和内存、线程、锁、计时函数。T733 的配置来自 AthProfile.c。只有固件、板级参数、有效单播地址、无线处理器和 DMA 先就绪才允许发布该配置。配置中的天线编号和文件必须由调用者先配对核验。仅支持本机系统服务的选网请求，设置页尚未实机验证。初版离线符号对照为 39/39，更新后见末节。链接后的 XNU 内部依赖见 device/build/ath11k-bridge/private-kernel.txt。编译结果不代表实机驱动能启动。

AthTransport.c 只接受本机固件已报告的 WLFW 服务 0x45、版本 1、实例 3、节点 13、端口 10。由 GLINK 工作线程投递已校验的 QMI 数据报。只允许一个待答事务，应答必须同时匹配来源、事务号和消息号。结束后关闭端口，调用者须先终止事务，不能在回调内释放句柄。当前为离线测试，尚未替换 WPSS20 中的专用 IPCRTR 客户端。消息测试覆盖模拟路由器、服务注册、两次请求、重复应答、错配和停止。

WPSS21 只将通用 QMI 编解码和 BusSurvey 链到带 USB 返回功能的测试内核。使用原版驱动已经访问的应用 SMMU 全局寄存器页及 TLMM 两个引脚页的只读映射。读取 SID 0x1c00/0x1c01 是否已有匹配及共享掩码，核对 USB 0xe0、UFS 0x80 和显示 0x900 是否被占用。三次快照间隔 100 ms。空槽数量不足以判定能否分配上下文。只有 GPIO 功能为普通输入时才解释电平，仍需核对三星的天线选择来源。未启动无线处理器，未操作寄存器写入，没有扫描。构建命令为 source env.sh 后依次执行 python3 -B rebuild76/wifi/build-bridge.py、python3 -B rebuild76/wifi/build05.py wpss21、bash rebuild76/wifi/candidate03.sh wpss21、python3 -B rebuild76/wifi/dual.py wpss21、python3 -B rebuild76/wifi/auto-kit.py wpss21。最后一步只生成安装材料。

### 2026-12-22 02:53 离线适配及实测边界

从工程根运行 `bash rebuild76/wifi/check-bridge.sh`。用本机 76b 编译记录构建适配层，与已校验的 ath11k.o 做一次 arm64 ld64 -r 强制装入检查。39 个额外接口都有定义，合并后还有 93 个 XNU 引用，其中 4 个是内核私有符号。它们只能在最终内核链接阶段使用。检查产物 device/build/ath11k-bridge/check-linked.o 不能直接安装。Linux 上的 ld64 报默认 Frameworks 搜索目录缺失，当前可重定位链接无需系统框架。ARM64 编译和模拟测试都未触碰设备。

- AthDma 和 DmaTables 为 44 MiB 私有池建立 24 个 4 KiB 表页。尚未分配或写入 SMMU 上下文。只有实机确认唯一所有权、缓存属性、地址与路由读回后才可以发布。进入 Armed 后不再释放这些页。
- AthWire 用单独的 QueryChannel 复用 WPSS17 的 GLINK 握手、接收确认和环形队列。未绑定 AthProvision 时只接受两条无参数请求 0x24 和 0x4c，禁止 0x22。只在 RX_DONE_REUSE 已提交并读回后投递应答。模拟了两种 QRTR 包头、流控、先后顺序、错误消息、写入失败和模式请求。绑定后的测试参见后文。不得同时启动两个 WLFW 客户端。
- AthRegisters 要求同一次启动中先完成初始化、配置、DMA 和 0x22 正常模式事务，且 0x61e00000 和 2 MiB 与实测一致。构建时已调整上游提前索取映射的时序。现有查询流程不能打开这个窗口。退出时先停止使用已缓存地址的所有线程，撤销后才能退出任务模式。
- AthIrq 需要平台预留并核实 800 到 827 的 28 个中断及 MSI 地址。76b 的 ArmCpu 只有 16 个共享注册槽，未改动。没有真实分配时必须保持 wifi_irq 关闭，使用原有轮询逻辑。中断模拟覆盖全部向量、并发撤销、屏蔽失败和停止。
- AthNet 和 AthIfnet 是独立 en0 接口，使用本机 USB 网络驱动的 BSD KPI 模式并声明无线子类型。没有使用预设地址，不接管已有接口。生命周期线程应先 t733_net_stop 再 lx_stop，避免收发与停机重叠。模拟覆盖满队列、重连隔离及排空。尚未验证 iPadOS 注册、网络地址来源、DHCP 和 Apple80211 请求。
- AthStation 在独立线程串行扫描，当前只有被动模式。只从驱动已允许的频率中选择部分 2.4 和 5 GHz 非雷达信道，最多保留 128 个条目，按 BSSID 去重，检查信息元素边界，断开、换代和读取失败不返回过期条目。AthDiagnostics 只保留计数，不透传网络信息，不允许从文件自动加入无线网络。此阶段没有加入网络功能，后续的离线适配见末节。
- 59 项 QMI 用例和 check-bridge.sh 内各组件模拟均通过，额外执行 32 轮中断、网络和扫描线程测试，共 96 次。尚未在实机启动完整驱动。不要将符号数用作可用功能的百分比。

### 2026-12-22 03:24 固件事务和内核链接检查

在工作区根目录依次运行以下命令。只在电脑构建，最后一步依赖保留的 WPSS21 构建记录，临时内核随检查结束删除。不得发布构建树或内核文件。

```bash
source env.sh
python3 -B rebuild76/wifi/build-ath11k.py work/wifi-refs
bash rebuild76/wifi/check-bridge.sh
python3 -B rebuild76/wifi/link-check.py
```

- ath11k-t733.patch 固定到 Linux 7.0.14 及 Scion 对应源文件。先记录设备上报的寄存器位置，在固件接受正常模式并且调用方等到相符的应答之后才允许映射。监管文件失败和核心初始化失败都会中止。关闭时先封闭 GLINK 端点并等待回调退出，取消和排空 QMI 工作，在等待者结束后释放句柄。工作队列分配和服务查找失败也释放句柄。新增一个平台接口后共 40 个，全部有定义，18 个驱动单元无自动桩。
- AthProvision 的模拟成功路径为 23 个请求。必须显式绑定，分别注册通知、报告主机能力、核对芯片和窗口、发送 14 段频段规则和板级文件、等待 FW_INIT_DONE、申请校准、等待 FW_READY、设置 INI 与 CFG、进入正常模式并在退出时请求关闭。实际 WPSS20 只观察到初始化事件，尚不能确认校准及就绪顺序。数据与硬件均为模拟，未对实机发出新请求。
- linux-qmi-test.py 使用 Linux 消息表和 Scion 编解码。ce-fixture.py 从 ARM64 目标文件读取 9 项 CE 和 14 项服务映射，按固定源码的环形队列顺序推导 30 项影子寄存器偏移。AthProvisionTest 对 486 字节配置逐字节翻转一位并逐长度截断，还在传输中分别注入三类错误配置。偏移只用于固件消息。不能当作主机地址。
- AthController 和 AthRunner 组合异步驱动、首轮被动扫描和退出。Returned 要求正常关闭应答、队列排空和工作线程退出。它不能证明 PAS 已停机或物理供电已恢复。Failed 后不得释放仍可能被硬件使用的资源。
- link-check.py 以同名临时文件回放 10063.141.1 内核的最终链接，要求原 WPSS21 与重建的未剥离文件逐字节相等，再用无线驱动取代整个探针库，避免重复 QMI。检查所有符号解析、段顺序与保护属性。当前仅新增 __TEXT 下的 __ustring 节。未生成可启动包，没有平台启动入口。

### 2026-12-22 03:41 本机 Wi-Fi 服务接口，尚未上机

- 运行 `python3 -B rebuild76/wifi/audit-apple.py` 从本地 21H461 系统卷提取 IO80211 代码到内存，校验对应缓存子文件和框架的摘要，检查 arm64 的请求长度及关联字段偏移。抽查依据为 _getScanData 和 _performAssociation，符号表曾使用 eafer/libzbitmap 2fcb0809f5879697c6f97df8058e9f7b1df96e0d 只读解析。扫描请求 5520 字节，扫描结果 1228 字节，信息元素从 140 起至多 1024 字节。关联请求 856 字节，仅读取必要的 136 字节前缀。未复用其他系统版本的固定总长度。
- AthStation 串行执行被动扫描、选网、离网。加入限定 WPA2-Personal，必须匹配已读的扫描代次和 BSSID。若系统未给 BSSID 且多个热点同名则拒绝。下层也禁止回退到主动扫描。连接后再次核对名称和 BSSID，失配立即离开。口令或系统提供的密钥仅由本机服务交给驱动，临时副本使用后清除。禁止收集凭据和通过串口选网。驱动只认本机 Wi-Fi 服务的授权请求，尚未验证用户态实际发起请求的进程或系统自动加入行为。
- AthApple 接在 en0 的 BSD ioctl 上。要求平台进程、签名身份 com.apple.wifi.manager 及 com.apple.wifi.manager-access 权限。已在本机 wifid 可执行文件中核对此标识和权限。无权限不读调用方缓冲区。保留设置、扫描、关联等命令的必要子集，未实现电源开关和完整信号状态。AthRegistry 仅在无线接口和被动扫描成功后发布两个单独命名的 IOKit 服务，停机前注销。76b 包含 IONetworkingFamily，不能注册与之重名的类。尚未证实 configd 能发现这个接口、分配网络服务和运行 DHCP。
- check-bridge.sh 含 ASAN、UBSAN 与模拟服务测试。另循环 32 轮 Apple 请求、正常启动退出和注册失败清理，共 96 次通过。当前结合 IOKit 后有 284 项内核引用，最终内核链接无未解析符号，未剥离文件相对 WPSS21 增大 655320 字节。没有组装或写入镜像。
- 仍需确认上次启动原因、应用 SMMU 的路由与所有权、供电及固件校准、设备 MAC 来源和硬件关停。AthRunner 尚未接到实机平台的启动流程。不得把主机模拟的扫描列表或连接回调解释为射频实测。

### 2026-12-22 04:10 常驻无线驱动与 USB 返回的离线联合验证

在工程根运行以下命令。前三组只用本机源码、私有构建树和模拟输入，最后一组读取已有串口归档。没有设备写入操作。

```sh
source env.sh
ulimit -c 0
bash rebuild76/wifi/check-bridge.sh
python3 -B rebuild76/wifi/check.py
python3 -B rebuild76/wifi/link-check.py
python3 -B rebuild76/wifi/route-replay.py
```

- link-check.py 在临时目录里先确认 WPSS21 原内核链接结果逐字节一致，再只为无线联合检查替换 USB 对象并定义 T733_WIFI_RETURN。新对象引用 t733_radio_request。Pas.cpp 的 T733_ATH_QUERIES 分支采用第 17 版 GLINK 协议和第 20 版原厂文件，使用 stock_inputs.py 核验。runBoard、无线库、ath11k、原厂固件与 USB 已一起链接。相对原内核增大 8256528 字节，新增 __ustring 节，没有未解析符号。没有注册启动函数，未生成可刷包。不能直接用旧版打包脚本启用此分支。
- AthReturn 是每次开机只使用一次的生命周期状态。USB 先到则永久关闭延迟启动。无线先运行时，USB 等待最多 180 秒，驱动线程继续处理 GLINK。主机仅在收到等待通知时延长一次等待，不重发认证命令。异常、超时、重启原因变化均停止请求。没有修改 PMK8350 掩码或 UFS 关机后的最终检查。
- AthCycle 把驱动退出与 PAS 停机分开判断。退出要求正常模式的关闭应答、中断退出和新读到的稳定空队列。确认 PAS 6 停止后才允许恢复供电。供电恢复、QMP 关闭、DMA 路由撤销全部通过后方可报告正常。即使线程创建失败，也应让平台关闭已启动的无线处理器，但不能自动重启。未确认退出时保留所有可能在使用的缓冲区。已启用的 DMA 内存保留至重启。
- 16 组生命周期场景、13 组 USB 工作线程场景、10000 次启动与返回竞争、延迟流控通知和长时间复用模拟通过。服务状态按秒限制 GLINK 控制流，独立保留退出预算。旧版 check.py 的 44 组回归通过。
- 现有 32 份完整的 DPU 应用 SMMU 归档都在 USB 接管前记录。77 个路由槽中 9 个有效，未匹配无线 SID。UFS 在槽 3，显示在槽 4，USB 在槽 6。USB 驱动曾报告从上下文 8 迁至 9。AthRoute 仅验证两轮只读结果。接管后的完整路由表、候选槽 9 和上下文 10 仍为模拟条件，未取得分配权。318 处单次读数错误均被拒绝。不能据空槽直接写入硬件。
- 实机前仍缺独立的板级路由所有权、安装与撤销实现，以及本机地址和天线核验。AthBoard 的 Lease 回调尚无实机提供者。不能通过 USB 或启动参数提供回调。当前只支持核验后的默认板级文件及轮询。未验证实际射频、系统服务发现、扫描、选网、关联或 DHCP。
- 原厂 wifi.rc 和 macloader 均引用 /mnt/vendor/efs/wifi/.mac.info。已校验的 TWRP 12-2 镜像没有 debugfs。异常日志核对完毕、平板仍在配对 TWRP 首页时，可单独运行 `python3 -B rebuild76/wifi/radio_identity.py --read-paired`。只在未挂载且文件系统干净时通过主机 libext2fs 查找固定路径，每次最多读取 32 个 4 KiB 块，两次匹配后仅保存六字节到私有构建目录。未挂载或复制整分区，未读取实机 MAC。测试使用合成文件系统。勿公开构建目录及含有设备标识或认证材料的镜像。

### 2026-12-22 04:34 无线驱动、USB 路由核对和有序返回，离线

- AthSmmu.h 和 AthBoard.inc 在独立授予的 Lease 下管理专用路由。要求板级提供者独占槽 9、上下文 10、ASID 11，且当前两轮完整路由表一致、未命中访问触发故障、上下文关闭、根为空。先配置页表，最后发布两个 SID。关闭 PAS 后先撤销匹配，按 ASID 失效，再恢复上下文。CBAR 和 VA64 切换后重新读取当前格式的页表和属性，恢复原格式后重新核对。遇到不确定状态保留内存并阻止自动返回。AthSmmuTest.cpp 通过 77 个冲突、48 处丢写或损坏、24 处租用失效、超时和不同寄存器视图的模拟。
- AthRegisters.c 和 ath11k-t733.patch 对缓存的 BAR 指针也逐次检查。永久关闭位和在途计数共用原子变量。正在访问时不能确认关闭成功，模式关闭和驱动退出也受约束。四个读线程和关闭线程竞争 4096 轮通过。重建 ath11k 使用 18 个编译单元，42 个平台接口都已解析。
- AthController 与 AthRegistry 在两个服务 attach/start 后进入 PUBLISHING，释放控制锁再 registerService，首次 GET 13 和 19 可立即查询。进入 SERVING 后才接受新扫描、关联和离开。AthStation 在同一把锁内检查关机标志，拒绝用户内存复制期间已被取消的操作。扫描结果读到末尾返回 EIO 后允许重读，同批已经公布的选择范围单独记录，换批清零。控制器测试新增 attach、发布、copyin 期间取消。系统服务身份和权限检查未放宽。USB 使用 unet0，无线使用 en0，仍需验证 wifid 的发现和事件处理。
- link-check.py 单独重放 WPSS21、USB 路由观察版和完整无线版。后两项只在私有临时目录链接，不生成部署包。观察版用 usb_audit.py 将 UsbRouteAudit.h 接到私有 USB 驱动副本。仅在测试参数 22、USB 返回已启用、串口 DTR 及配置就绪时读取一次。使用既有映射的前 4 KiB，不新增 MMIO 映射，不读天线或上下文，不启动 QMI、PAS 或无线固件。报告 usb-routes=0 只表示路由符合预期。1 表示平台不符，2 或 3 表示全局状态异常，100 至 176 表示首个不符的槽号加 100。离线测试覆盖 7 种延迟条件、6 种板级不符、77 处路由冲突和 320 处单次读错误。32 份真实归档均为 USB 接管前，接管后仍只有合成数据。RouteLayout.h 在两个实现间共享。未增加设备命令、刷写参数或自动重试。
- cycle.py 在 UFS 查询前后验证同一份捕获，必须有单一且完整的新队列状态行，先前记录不能单独授权返回。串口换会话、启动参数冲突、后续 panic、存储拒绝、超时、重置及写错误均停止。设备协议没有查询事务号，只能核对追加边界。WPSS20 归档通过格式回放。report22.py 仅验证观察版报告，未开放 WPSS22 部署。check-bridge.sh 会执行 route-replay.py 和 test-cycle.py。
- 完整无线联合链接相对 WPSS21 增加 8258456 字节，无未解析符号。入口仍禁用。仍缺实机确认的独占分配权、板级地址及天线选择，未验证真实扫描、连接或 DHCP。不能将路由一致视为使用许可。

### 2026-12-22 04:46 本机 IO80211 状态查询与接口开关，离线

- audit-apple.py 在锁定摘要的 21H461 框架内核对 GET、SET 分发表。GET 13 通过 8 字节结构中的第二个字返回状态，以前测试只检查 req_val，漏掉了这条路径。AthApple.c 现在会写入版本 1 和状态，同时保留无缓冲区时的标量结果。GET 12 的能力位图补齐到 16 字节，GET 15 返回站点模式。GET 16 用 52 字节返回当前信号读数，未取得信号时不合成数值。GET 19 和 SET 19 使用 24 字节、版本 1、单台无线设备。能力位仍只声明已支持的子集。GET 27 和 103 复核长度为 4824 和 1228。
- 只有当前已授权的本机管理进程可以操作开关。AthStation 的同一工作线程调用 ath11k 站点边界的 power，操作的是站点接口。该操作不直接修改供电、时钟、PAS 或 DMA。进入关停前会拒绝新操作，关闭失败会通知控制器停止。开关请求可等在进行中的扫描或关联完成后处理。成功切换会更新批次、清空结果和关联状态，重新开启先读取允许信道，不保留凭据，不自动重连。SET 只接受状态 0、1，其他状态尚未实现。
- AthNet 在断开、切换、清理失败关联和关闭接口前停止接收新发送请求，等待在途的同步 lx_transmit 返回。已交给硬件的描述符由无线驱动停机路径处理。AthStation 的当前接入点读取会在调用 radio.state 前后校验批次及连接序号，确认身份、信道和信息元素有效。断开和撤销接口需要等该读取返回。GET 1、2、4、9、16、103 使用当前接入点数据。信号来自上游记录的最近一次关联或信标，尚未实现噪声测量。
- ASan 和 UBSan 下 AthNetTest、AthStationTest、AthAppleTest 连续 50 轮通过，覆盖发送未结束、扫描和关联期间关闭、开机失败、信道不足、状态读取与关闭竞争、过期结果、非当前接入点。AthControllerTest 在服务发布中模拟系统立即发出 8 字节 GET 13 和 24 字节 GET 19，并检查失败、取消时无意外写回。check-bridge.sh 和 link-check.py 通过，完整无线内核临时链接相对 WPSS21 增加 8259224 字节。没有开放启动入口或生成部署包。
- 上述结果不证明 configd、wifid 已发现设备或 DHCP 可用。未从终端提交实机扫描、连接或关机请求。WPSS21 仍需从配对 TWRP 采集异常日志后排查。

### 2026-12-22 WPSS22 离线观察包与无线服务发现

- WPSS21 异常后没有再次选择任何启动项。现有菜单只有查询和两个启动命令，不支持返回 Recovery。只读采集服务等待配对 TWRP 首页。先核对 SHLOG001 的标签、启动编号和槽序，再判断本次异常发生在哪个阶段。不要用新内核覆盖证据。
- 通过 `T733_JOBS=6 bash rebuild76/wifi/candidate03.sh wpss22` 和 `python3 -B rebuild76/wifi/dual.py wpss22` 在私有构建区生成 512 MiB 双入口镜像。两条命令仅用于新构建目录。31 个组件和 XNU 补丁序列同原版。原版 76b 为默认入口，第二项为 T733 WiFi USB routes。构建树和输出含本机重启认证材料，不上传。未开放 WPSS22 的自动部署。
- USB 线程只在第二项、主机打开串口并完成配置后，通过现有映射采样两遍 77 个槽。报告 usb-routes=0 表示两遍都符合预期，1 表示板级配置不符，2 或 3 表示控制器状态不符，100 至 176 指出有差异的槽。没有额外早期线程、无线固件、射频供电、QMI 或天线 GPIO 访问。即便报告 0，也不能据此占用上下文或写入路由。
- `console.sh start-passive` 禁止连接时自动查询和重放。cycle.py 固定本次新建的采集文件，核对完整启动参数、唯一的路由报告、Data 和 SpringBoard。在同一文件只发送一次 ufs，按发送时的文件偏移排除既有报告，最多等 8 秒。读数截断、重复、错误、异常重启或会话变化时不发返回命令。test-passive.py、test-observe.py 和 test-cycle.py 已加入 check-bridge.sh。测试使用虚拟串口和临时文件。
- `python3 -B rebuild76/wifi/audit-discovery.py` 从本机 21H461 的 044-76040-038.dmg 读取四个固定文件，核对摘要及属性。com.apple.wifid 的 _LimitLoadToDeviceTree 含 wlan 和 marconi-wifi。原版与 WPSS22 的 Apple 设备树均无这两项。wifid 和 IPConfiguration 均含 IOInterfaceName、IO80211InterfaceRole、Infrastructure。configd 引用了 IONetworkInterface。按 kernel.json 的已选区间检查，IONetworkingFamily 已含三种网络类的分配标记，不能注册同名替代类。整份内核中的 IO80211Controller 字符串落在该模块范围外，不足以证明类已加载。
- 完整无线包才可调用 `wlan_adt.paired_tree(raw)`，传入第二项原始 Apple 设备树，在内存返回带 /arm-io/wlan 的版本。地址只能来自配对 TWRP 提取的私有 station.bin。新节点只有名称、兼容标识和六字节地址。test-wlan-adt.py 使用临时合成输入，将新增节点移除后逐字节恢复 76b。没有把测试值写入镜像。AthBoard 在供电前、AthRegistry 在发布前要求该节点已挂入服务树且身份匹配，控制器挂到该节点。尚未把此函数接入实机打包，现有诊断版不包含它。
- AthStation 与 lx_80211 在用户选择、底层解析 DS 信道后和关联完成后复核频率、接入点及允许的信道。禁用、仅被动监听、雷达或与扫描记录不一致的选择不能发起关联。AthApple 在同一次加锁中取得扫描和连接状态。AthNet 收到上游 carrier 只暂存，实际关联校验通过后才开放 BSD 收发并发布链路。期间掉线、取消或关闭时不开放。新增 lx_os_join_channel_allowed 后需先运行 `python3 -B rebuild76/wifi/build-ath11k.py work/wifi-refs`，再执行 check-bridge.sh 和 link-check.py。
- 尚待配对设备的启动证据、地址、天线选择和独占 DMA 分配依据。尚无完整无线驱动的实机入口，wifid、系统配置、扫描、选网、关联和 DHCP 均待实测。

### 2026-12-22 WPSS22 实测与 WPSS23 启动异常

- WPSS22 实机的 USB 接管后布局满足 RouteLayout.h 的 77 项断言，槽 6 由 CB8 转到 CB9，UFS 和 DPU 仍对应 CB3、CB4。仅证明读到的布局，不能据此使用 CB10。配对 TWRP 下本机地址经过两次固定文件比对，保存在构建区的私有 station.bin，不打印、不纳入测试报告、不上传。
- 第一次串口 ufs 查询未拿到预期应答。主机改为被动串口的首次显式 ping 前发送换行，确认当前文件发送偏移后仅有一个完整 pong 且无意外队列报告，再发单次 ufs。保留其他线程日志可能出现在回复之前的处理。超时或无匹配时拒绝自动返回。test-passive.py、test-cycle.py 通过，未在实机复核这项修改。
- WPSS23 的私有构建把 CableInputs.inc 编入板上现有 TLMM 所有者。只有在锁内确认引脚 18/19 为 GPIO 输入、无人注册处理函数且两次配置相同，才取样。UsbWlanCheck.h 只在 USB 已配置、DTR 有效时核查 77 条路由及 CB10 状态、错误位、页表根，共三轮，间隔至少 100 ms。电平不直接决定 BDF。实机在系统 USB 枚举前回到菜单，未取得样本。最后一份 SHLOG001 属于 WPSS22。未重试，未挂载或重置 Data。时间线见根目录 BUILD-NOTES.zh.md。
- 完整驱动的 reserve_context.py 仅在临时离线构建中使用。USB 与 UFS 分配算法排除槽 9 和 CB10。USB 配置读回后还要在 USB 线程完成同样的三次板级检查。WlanReservation.inc 提供一次性领取的映射，发布和领取各自只允许一个调用者成功。test-reservation.py 运行实际变换后的分配代码和 16 线程竞争，使用 ASan、UBSan。link-check.py 临时编译 USB、UFS 和 TLMM，校验归档成员和符号后与无线模块联合链接。相对 WPSS21 增加 8277040 字节，无未解析符号。未注册启动入口。仍需确认 ASID 11 独占、实机引脚和上下文状态、设备树、BDF 选择、无线初始化、扫描及用户本机选网。
- 复核命令为 bash rebuild76/wifi/check-bridge.sh、python3 -B rebuild76/wifi/link-check.py、python3 -B verify-menu-client.py、python3 -B verify-menu-recovery.py。完整镜像只读复核使用 python3 -B rebuild76/wifi/dual.py --verify-existing wpss23。last-boot.py wpss23 仅从配对恢复环境只读获取日志窗口，若标签不符必须停止归因。

### 2026-12-22 WPSS23 复核与 WPSS24

- 已安装 LAST 菜单并在原 WPSS23 上观察到 bank-check=7，未到 GPIO。日志与有序返回见根目录 BUILD-NOTES.zh.md。系统健康检查和无线结果独立，自动流程仍要求两者均通过。
- WPSS24 仅在 USB 接管后读取 CB10、11、12 和两根输入。report24.py 从低位起每两位依次解码三个上下文的 TTBR0、TTBR1。0 表示全零，1 表示只有高 16 位，2 表示低 48 位非零，3 拒绝。va64 低三位依次对应各上下文。不输出寄存器值或设备地址，也不据此自动分配或选择板级文件。
- 完整驱动另行离线链接。USB 线程在解析返回开关之后判断无线开关，释放控制器锁后单次启动工作线程。ArmDTPlatform 的 createDeviceNubs 遍历 arm-io 子节点。仅在完整驱动的测试入口用 wlan_adt.paired_tree 生成本机节点。已验证模拟启动、共享资源排他以及联合链接，尚未在实机启动完整驱动。

WPSS24 实机报告 survey=0 samples=3 classes=2730 va64=0 cable=0。三个候选上下文的六个根类别均为 2。没有分配映射或启动无线。主机关闭菜单串口前等待 HUP 的对照及恢复时间线见根 BUILD-NOTES.zh.md。cycle.py 的 --diagnose-hold-once 只校验已部署的 WPSS24，不写入或重试。诊断已完成。

WPSS25 在同一只读观察器上增加 UsbWlanOwners.h。仅当 77 个槽与既有交接布局相符时核对 CB0 至 CB9 的使能位。仅对符合显示驱动配置的 CB4 核对 ASID 5。布局低 18 位每 6 位依次表示 CB10 至 CB12 的类型、TCR 非零、控制非零、其他属性非零、CBA2R 非零。接着的 6 位表示六个根与首个根的相等关系。shape 每 4 位表示一个根，0 全零，1 全一，其他值减 2 后按位表示低 12 位非零、位 36 至 47 非零和高 16 位非零。任何组合都不自动授予分配权。

WPSS25 实机三轮报告均在显示接管之前。active=0，三个布局字段均为 12，六个根的分类均为 9，不能据此推断桌面阶段可分配的上下文。UFS 快照锁忙和后续确认见根目录 BUILD-NOTES.zh.md。

WPSS26 只在测试内核内通过 reserve_context.py 排除 USB、UFS 分配器的槽 9 和 CB10。UsbWlanLate.h 在原路由全部匹配后每 100 ms 查看 CB4 是否启用，最长 180 秒。只在三个快照都符合显示独占的条件后交出一次性窗口。窗口不用于写入。单独线程调用 dma_dry.py 从 AthDma.cpp 截取的未发布阶段，建立和释放私有表及 44 MiB 内存。未链接 arm、publish、PAS 或无线固件。主机要求本次会话内完整的显示、观察、DMA、SpringBoard 和存储记录，不在锁忙时发重启。

实机 WPSS26 的 active=16 dpu=1，三个字段均为 12，六个根类别均为 9，GPIO 为 0，dma=0。内存准备和释放已经实测。日志、储存和回到 TWRP 的结果见根 BUILD-NOTES.zh.md。默认入口保持不变。不能将未启用的寄存器值当作有效内存地址。后续核验要保留并精确复核原有状态。

### WPSS27 已停用，实机恢复 WPSS26

WPSS27 仅保留离线分析。format=35 samples=3 view=153 restored=0 未能证明 CB10 完整恢复。只读采样、配对回退与复现记录见根 BUILD-NOTES.zh.md。WlanFormatTest.c 重现三种导致同样结果的情况。FormatReview.h 仅对模拟快照区分具体字段，无 MMIO 行为。完整驱动已加入显示接管后的检查、TCR 改变前后分别保存寄存器视图、严格限定 ASIDPNE 单个位首次读回差异、拒绝写回非一级转换类型。未部署这些完整驱动改动，实机上尚不能分配 CB10。当前有效前身为 WPSS26，启动区摘要 （仅本地留存）。

WPSS28 使用 WlanCold.h 在 USB、UFS 分配器都排除 CB10 与槽 9 的私有内核内建立一级转换的停用基线。未分配时读到的旧页表值不会用作物理地址，也不写回不支持的 CBAR 类型。BankCycle.inc 使用真实页表生成器，只在安装和撤销都通过时报告成功。启动无线处理器和对外发布 DMA 的代码没有链接进此版。实机在第四次写入遇到 TCR2 差异，已停用 WPSS28，详见 BUILD-NOTES.zh.md。

WPSS29 保持 0x38011 的写入值，要求 CB4 和 CB10 读回 0x38071，且 TCR 为 0x80802520。对应的模拟用例在 ColdCases.inc，覆盖所有单比特差异，拒绝缺少任一 TBI 位或额外差异。真实固件分支通过 radio_build.py 生成私有驱动归档，和 link-check.py 共享编译逻辑。test-radio-build.py 只在临时目录验证 USB、UFS、TLMM 变换与本机 ADT 构造，不接触实机，不输出身份。

WPSS29 实机报告 bank=0 detail=0。WlanCold.h 只允许固定一次性所有权、三次预检、已知显示配置及空闲无错误状态。AthSmmu.h 在安装和撤销时保留已验证的 TCR2。两个 TTBR 清零，撤销路由，停用转换，专用分配持续到重启。原版 76b 不包含这段逻辑。见 logs/wpss29-cycle.log。尚未证明无线 DMA 数据收发。

完整无线内核的独立构建入口为 bash rebuild76/wifi/candidate-radio.sh wpss31。先运行 check-bridge.sh、link-check.py 和 test-radio-build.py。仅测试项加入 t733-wlan=1 和配对 WLAN 节点，不使用 t733-wpss-probe。默认不提供自动选网和密码输入。report30.py 只展示固定启动阶段和计数，验证固件、映射和扫描，主机仅在成功时停留在系统等待本机选网。

WPSS30 已停用。实机能启动固件、映射和总线，随后驱动在扫描前出现 EPROTO。没有无线停机和供电恢复确认。不要启动该版本的第二项。见 logs/wpss30-reviewed.log。WPSS31 只在确认 OFF、通道成功且队列为空的启动期异常路径进入限时排空。保留 EPROTO，禁止自动返回成功。额外的 step、warnings、errors、unknown、closed、early、wire、pending 只输出固定分类计数，不复制驱动文本。step 按 AthDiagnostics.h 枚举区分 HTC、HTT、WMI、REO 和 MAC 等阶段。wire 取自 AthProvision 的阶段，8 为 Active、9 为 Off。完整扫描成功还必须同时核实通道数、服务状态、同一次启动的存储读回和硬件错误状态。

WPSS31 双内核镜像与安装材料已完成离线核验，未部署。上一版的断电状态仍待确认。不要在运行 WPSS30 时重启、复测或依赖旧回退项自动恢复无线供电。先正常关机并拔线。见 BUILD-NOTES.zh.md。

在 check-bridge.sh 中，AthProvisionTest.cpp 用 23 条模拟事务和 23 次恢复通知复核六种 OFF 时序或异常。日志见 logs/wpss31-off-assert.log。该回放不访问设备。

启动失败后可在此目录运行 python3 -B review_stop.py 31 采集文件名，旧记录用 30。参数只接受 logs/t733-console/ 下单个原始采集文件的文件名。工具只读，适用于启动到 driver=1 后、扫描完成前失败的同一会话。它检查通道排空、PAS 6 应答、供电恢复与映射撤销，输出首个可识别的错误阶段及清理结果。cleanup-reported 仍表示启动失败，不能用于自动重启或判定扫描通过。记录不全或互相矛盾时按未知处理。WPSS30 复核仍为 drain-unconfirmed。测试见 test-review-stop.py，未改动部署脚本或候选镜像。

### 2026-12-22 扫描结果时间修正，下一次构建使用

Scion 的 boundary_heard 在交给主机时提供距上次收到信号的毫秒数。旧版 AthStation 直接缓存该值，用户稍后打开列表或再次读取列表时，GET 11 一直返回相同的时间。新代码为每个保留项保存采集时的单调时钟值，在读取副本时加上已过去的整毫秒。到达 32 位上限后饱和，重新扫描会重置该批数据。不会按时间自动发起扫描或选择网络。

AthStationTest.c 的模拟时钟覆盖了非零初始值、亚毫秒取整、重复读取、溢出和下一批结果。AthAppleTest.inc 检查 GET 11 的 132 字节偏移处在两轮枚举中分别返回 35 和 47 毫秒。仅修改后续构建所用源文件。已核验的 WPSS31 镜像不含该改动，原始三个文件在 device/build/wpss31/scan-age-baseline/。

### 2026-12-22 WPSS32 实机停机与关机

- [x] ~~完成 WPSS32 启动区写入和读回，验证固件进入 NORMAL、总线启动及失败后的完整停机。~~ HTC 握手阶段报告至少 8 次未知访问并以 EPROTO 结束。PAS 6 返回成功，排空、恢复供电和解除映射均已确认。未完成扫描。
- [x] ~~定位有序返回时的 PID 1 异常。~~ 本地记录显示 Data 已卸载，第一轮卸载 disk3s1 时 launchd 缺页，随后内核报告 initproc exited。复查用 `python3 -B rebuild76/wifi/review_shutdown.py session.raw`。发生 panic 后不要向原 USB 会话重发请求。

### 2026-12-22 WPSS33 与 WPSS34 离线核验

WPSS33 未刷写。WPSS34 以已安装的 WPSS32 为前置版本。构建快照见 `device/build/wpss34/source` 的 `build/wpss34`。启动区首项仍为 76b。实机操作和恢复条件见 [交接记录](../../../docs/WPSS.md)。

- [x] ~~复现 WCN6750 在 BAR 映射前保存队列寄存器指针的问题。~~ [ath11k 补丁](ath11k-t733.patch) 在建队时依据已提交给固件的 shadow 表重绑定非 LMAC 队列。用 [HAL 回放](ShadowTest.c) 复核 30 项映射和缺失、重复、错位等情况。另用 Linux 的 ath11k_hal_srng_access_end 和 Scion 的 bus_write32 经过实际的 AthRegisters.c 访问检查，将写入落到模拟内存。旧指针在 12 次拒绝后仍只产生 8 条记录。新指针对 30 个队列写入正确，LMAC 仍只更新共享内存，撤销后无写入。真实 HTC 结果仍待核实。
- [x] ~~核对系统卷标志和补丁选择。~~ XNU 补丁 只标记已经验证的只读 SystemOS 联合挂载。WPSS34 的 91 项补丁清单包含该补丁。预期 Data 在首轮卸载，disk3s1 在暂停 launchd 后卸载。
- [x] ~~核对 21H461 的接口发现和配置请求。~~ 分析记录 列明 configd 的四个受限 GET。[只读查询](wifi_status.py) 分开报告系统接口调用、扫描及连接，排除 USB 以太网的状态。未提供终端选网或输入密码功能。
- [ ] 实测 HTC、扫描、设置页选网、关联、IP 配置、网络连通性及有序返回。设备日志只采集计数和状态，不记录无线网络标识或凭据。

### 2026-12-22 WPSS35 取消连接与停机报告

- [x] ~~修复关联过程中 SET 22 返回忙、随后仍建立连接的问题。~~ [站点层](AthStation.c) 在同一把锁下记录取消，未派发时不调用无线驱动。已派发时由原工作线程等待返回、撤销连接并擦除暂存凭据，不向 BSD 发布连接。底层同步调用可能仍需时间退出。用户可重新选择。普通和扩展断开请求由 [框架核对](audit-apple.py) 确认，configd 的权限不变。模拟排队、关联、确认状态期间的取消及再次连接，80 轮通过。
- [x] ~~修订无线停止记录和返回应答时序。~~ [硬件释放](AthCycle.h) 和 [报告](AthBoard.inc) 完成后才发布可返回状态。[主机工具](../../t733-return.py) 保留与应答同一批到达的关机记录，并过滤认证阶段的其他内容。[关机复核](review_shutdown.py) 区分两轮卸载、不完整的记录和 PID 1 信号。[保留窗口](boot_window.py) 只将同一启动编号的崩溃块用于本次判断。
- [x] ~~离线构建和启动镜像全量读回。~~ `device/build/wpss35/source` 的 `build/wpss35` 记录内核源码。已检查 91 项 XNU 补丁及 31 个组件。WPSS34 未刷入。
- [ ] 在平板上确认 SET 22 的真实调用、取消结果与关机次序。

### 2026-12-22 WPSS36 交换文件与 Data 的挂载顺序

- [x] ~~复核两次启动的只读错误。~~ WPSS30 与 WPSS32 都在第 47 秒、挂载 Data 之前出现一次 `Failed to open swap file 30` 和一次 `vm_swap_create_file failed`。两次挂载后都未记录同类错误。
- [x] ~~让 XNU 等待已验证的可写 Data。~~ 补丁 在挂载结束时原子发布结果，交换文件创建、临时 SSD 探测和冻结预算查询均检查此状态。保留系统原有写保护、创建门限、失败重试及按需唤醒。核实了 `kern_exec.o` 的读取指令和虚拟内存目标文件中的调用。
- [x] ~~完成 WPSS36 的离线构建、92 项补丁顺序和 31 个组件检查、双入口 FAT 读回及单次安装包检查。~~ 。使用 `device/build/wpss36/source` 下的 `build/wpss36-source-1`，它修正了早期标签中沿用的设备提交号。WPSS35 未刷写。
- [ ] 在新启动的同一份采集中运行 `python3 -B rebuild76/wifi/review_swap.py <采集文件名>`。[脚本](review_swap.py) 只报告已观测到的错误。没有错误记录仍须与实际发生了交换读写区分。此检查不控制停机或刷写。

### 2026-12-22 WPSS37 并发断开、重连和关机记录

- [x] ~~修正 configd 读取状态期间 wifid 断开返回 EBUSY。~~ [AthApple.c](AthApple.c) 分别保护 SET 和会使用扫描结果游标的请求。GET 11 复制结果时仍会阻止重复枚举、替换扫描和选择尚未交付的结果，并允许并发查询与断开。[回放](AthAppleTest.inc) 同时覆盖 GET 9、11、12 与 SET 22。
- [x] ~~修正发送期间快速断线重连时 BSD 连续收到两次上线通知，以及断开没有等接收回调退出的问题。~~ [AthNet.c](AthNet.c) 先报告旧连接断开，再核实当前状态。断开时等待正在执行的收发回调，丢弃旧连接排队的帧。[队列回放](AthNetTest.c) 和上述接口回放各通过 150 轮 ASan/UBSan 和 20 轮 ThreadSanitizer。
- [x] ~~区分两轮卸载的结束、失败与超时。~~ [主机复核](review_shutdown.py) 分别统计失败尝试、EBUSY、超时和残缺的错误记录。XNU 超时后仍可能打印结束行。失败计数包含重试，不能据此推算失败卷数。原始日志仅保存在本机。
- [x] ~~构建并离线读回 WPSS37 双入口镜像。~~ 使用 `device/build/wpss37/source` 的 `build/wpss37`（`64feeaf`），对应设备提交 `ad3dc84`。已复核 92 项 XNU 补丁、31 个组件和对应 ARM64 目标文件。WPSS33 至 WPSS36 均未刷写。首项仍为 76b。
- [x] ~~在平板验证 HTC、扫描与设置页列网。~~ 2026-12-22 18:59（北京时间）按单次安装记录从 WPSS32 升级，512 MiB 读回通过，BOOT 和 RECOVERY 保留。驱动进入 NORMAL、bus、HTC，wire=8，pending=0，warnings、errors、unknown 均为零。首轮 20 信道 15 个接入点，用户确认设置能列网。停机前累计 16 次系统扫描、255 条成功返回的扫描结果。
- [x] ~~复核主机和各启动阶段 USB 权限。~~ 菜单代码 在实体按键接管后可以停止 USB。WPSS32 崩溃后复位到菜单时，主机端口曾为 not attached。进入 TWRP 后主机可见设备。WPSS37 的 TWRP、UEFI、XNU 设备及接口授权都为 1，串口就绪后实际可读写。未扩大主机权限。
- [x] ~~复核启动期交换文件报错与两轮关机卸载。~~ 挂载前后均无打开或创建交换文件失败记录，尚不能证明实际换页 I/O。平板有序返回配对 TWRP，SDAM 重启原因读回 0。串口记录到 SystemCryptex 卸载，未收全末尾。保留日志的 273 个完整槽覆盖 552 秒，写错误为 0。先执行 PAS 6、排空和资源回收，再接受重启。第一轮卸载 Data，挂起 PID 1 后第二轮卸载 SystemCryptex。两轮结束，未见失败、EBUSY、超时、PID 1 异常或 panic。原始保留日志仅供本机复核。
- 用户选择免密码热点后提示无法加入。WPSS37 仅接收 WPA2-PSK 请求，成功排队 0 次，未观察到链路或 IPv4。该计数无法区分请求未抵达和同步拒绝。另见 本地记录，gamed 在无线驱动启动前异常退出一次，随后再次执行，原因尚未确定。

### 2026-12-22 WPSS38 普通开放热点

- [x] ~~解析本机普通开放网络选择，保留 WPA2-PSK 路径。~~ [系统请求](AthApple.c) 只在 SET 20 收到开放认证、无上层认证、零密钥长度、无加密类型和密钥内容时请求开放模式。[认证字段检查](audit-apple.py) 在 21H461 上验证默认模式 2、认证字段偏移和 856 字节请求。GET 2 按确认后的实际连接返回上层认证字段，开放为 0，WPA2-PSK 为 8。
- [x] ~~在选网、发起关联、完成关联和读取连接状态时验证热点。~~ [站点逻辑](AthStation.c) 只允许本次扫描已交付的匹配项。未指定 BSSID 且存在多个同名匹配时拒绝，不自动改选。信道受限、隐私标志、RSN、WPA、WAPI、RSNXE、OSEN、OWE 过渡模式和截断元素均不能作为普通开放网络。保留仅被动扫描与本机选择限制。
- [x] ~~按选择的安全类型生成关联帧并完成授权。~~ [Scion 补丁](ath11k-t733.patch) 复核最新缓存，不把旧的元素和新能力位拼接。开放网络不置隐私位、不发 RSN、不调用 WPA 握手或安装密钥，EAPOL 不进入 BSD。WPA2 路径保持原有保护检查和握手要求。离开时先停止接收握手帧，等已有回调结束。信道创建或绑定失败时只释放取得的资源。
- [x] ~~离线回放已打补丁的驱动。~~ [构建回放](station-fixture.py) 从固定归档提取实际驱动函数。[模拟无线设备](StationFrameTest.c) 覆盖两种模式下的帧、授权、拒绝、超时、掉线、信道绑定失败和安全属性变化。WPA2 回放模拟握手结果。[接口](AthAppleTest.inc) 和 [队列](AthNetTest.c) 各通过 150 轮 ASan/UBSan、20 轮 ThreadSanitizer。ARM64 链接解析全部 43 个适配接口。
- [x] ~~区分 SET 20 尝试、同步拒绝和异步结果。~~ [只读查询](wifi_status.py) 的 selection 输出总尝试数、最近一次完成请求的阶段与 errno、成功受理的断开数和最近未支持的 SET 类型。阶段 0 表示尚无结果，1 为权限、生命周期或并发，2 为请求格式，3 为扫描状态，4 为认证字段，5 为查找已交付热点，6 为站点校验，7 为已排队。排队后的错误看 link.error。只有 joined 和 carrier 均为 1 才能确认关联。IPv4 标志排除回环及链路本地地址，不能证明 DHCP 或外网可达。
- [x] ~~完成 WPSS38 双入口镜像和安装包离线核验。~~ 私有源码为 `device/build/wpss38/source` 的 `build/wpss38`（`e1d459a`），设备提交 `ad3dc84`。实际清单共 92 项，系统卷关机和交换文件补丁为第 74、75 项。31 个组件和 76b 默认入口保留。日志为 本地记录。生成安装包时单独固定本次镜像摘要，完整安装脚本快照见 `device/build/wpss38/host-source`。
- [x] ~~单次更新并通过实机启动和首次被动扫描。~~ 北京时间 19:29:52 记账，实机 512 MiB 完整读回，BOOT、RECOVERY 保持不变。TWRP、UEFI 和 XNU 主机授权通过。19:31 进入系统，Data、SpringBoard、wifid 和 configd 已启动，HTC 完成。phase=4、state=2，20 个信道和 18 个接入点。启动阶段未观察到 gamed 异常和交换文件只读错误。
- [x] ~~复核首次 UFS 读取遇到的显式锁忙。~~ 原始 `cycle.py` 在扫描成功后收到 queue-lock-busy 后退出，未接受该快照。之后在同一端口、同一采集会话和同一启动中独立检查 ping 与新请求边界后的单条 UFS 报告，队列健康检查通过，未重复刷写、重启或尝试返回。初始 `wifi_status.py` 可读，尚无设置页请求。
- [x] ~~实机定位免密码热点仍然无法加入的同步错误。~~ 用户在设置中点选后，累计两次 SET 20，零次排队。最后一次为 `stage=5 error=49`。WPSS38 的 查找逻辑 只在同名结果不唯一时返回该错误。站点扫描按 BSSID 去重。该请求尚未开始无线认证。
- [x] ~~结束第二次无线服务并确认正常关机。~~ 进程列表只返回 256 行，SpringBoard 不在这一页。首次检查停在发送挑战前。核实同一次启动和实时服务后一次有序重启回到 TWRP。原串口和 509 个完整保留槽均确认无线停机、Data 卸载、挂起 PID 1、卸载 SystemCryptex 并结束第二轮。未见卸载错误、超时、panic，保留区写错误为零，重启原因清零。保留区已循环覆盖早期启动记录。

### 2026-12-22 WPSS39 同名接入点选择

- [x] ~~处理只指定 SSID 的选网请求。~~ [系统请求](AthApple.c) 保留请求中的 BSSID。[站点逻辑](AthStation.c) 在同一把锁内检查扫描代次、已交付前缀、SSID 原始字节、显式 BSSID、信道许可、完整信标和凭据格式。无 BSSID 时按有效 RSSI 降序、报告年龄升序选一台，仍相等时保留首项。没有测量值的信号排在最后。显式指定时严格匹配该接入点。仅排队一次，失败不跨热点试连。握手和授权规则保持不变。
- [x] ~~区分可用与受限的同名热点。~~ 开放网络沿用原有保护检查。选择 WPA2 时先排除不支持 CCMP、PSK 或要求管理帧保护的信标。只读 `selection` 同一次完成的请求报告 `matched`、`eligible`、`restricted`，依次为已交付的名称及可选地址匹配数、可选数、信道受限数。新 `radio` 报告从本次驱动启动起的信道成功与失败、认证与关联的接受、拒绝、无应答、授权及接入点断开管理帧数。同一次断开可能有多帧。计数不包含身份、密钥、请求载荷或原始帧。只有成功关联与有效链路同时出现才检查 IP。
- [x] ~~修复信道失败分支的诊断空指针读取。~~ 原来在释放信道上下文后读取中心频率。[回放](StationFrameTest.c) 现实际计算诊断参数并把已格式化的模拟消息交给 [计数器](AthDiagnostics.c)。先由 UBSan 在原代码复现，修正 [驱动补丁](ath11k-t733.patch) 后再次回放通过。
- [x] ~~离线回放同名选择和取消。~~ [站点回放](AthStationTest.c) 组合 13 条记录，覆盖更强的未交付、受保护、不同名称、被动信道和不可用请求，检查未知 RSSI、同强度、固定较弱地址及失败不重试。[系统回放](AthAppleTest.inc) 复核重复枚举、选定地址、取消及认证读回。控制接口和收发队列各通过 150 轮 ASan/UBSan 与 20 轮 TSan。
- [x] ~~处理进程快照截断。~~ [主机返回工具](../../t733-return.py) 和 [会话检查](return_after_stop.py) 仅在正常无线服务会话的列表明确截断、完整返回 256 行且未超时时允许交叉验证。要求同一端口和 USB 枚举号、完整启动和扫描记录、SpringBoard 的单次启动记录与可对应 PID 的四个实时系统服务，另取完整 UFS 报告。没有放宽认证或增加重启请求次数。见 [主机回放](test-return.py)。
- [x] ~~验证扫描列表上限和双入口镜像。~~ 取源码快照执行 512 轮满 128 条的模拟扫描，349 次排队的接入点、163 次拒绝、计数和断开均符合预期。私有源码标签 `device/build/wpss39/source` 内的 `build/wpss39` 指向 `2ee2dfe`，设备标签为 `ad3dc84`。ARM64 选网入口、XNU 第 73 至 75 项、全部 92 项补丁以及 31 个组件已复核，默认 76b 和第二项 T733 WiFi passive 逐文件读回通过。
- [x] ~~实机单次更新 WPSS39 与验证扫描。~~ 2026-12-22 北京时间 20:26:54 记账，512 MiB 完整读回通过，BOOT、RECOVERY 未变化。TWRP、UEFI 和 iPadOS 主机授权通过。20:28:39 XNU 同端口重新枚举，Data、SpringBoard、wifid、configd 启动。phase=4，wire=8，pending=0，首轮 20 个信道发现 16 个接入点。UFS 报告正常，未见交换文件创建错误、gamed 异常或 panic。
- [x] ~~验证免密码同名网络的实际认证和关联。~~ 2026-12-22，两次 SET 20 都通过，分别有 9 和 14 个可用候选。第一次链路丢失，收到 16 个断开管理帧。第二次从 20:31:52 到 20:38:24 多次观察到链路有效，认证、关联和授权计数均为 2。用户反馈设置页一直转圈，IPv4、收发成功和 configd 读取均为 0，收发错误数从 26 增至 240。旧版无法区分收发方向和 errno。尚未证实地址配置或外网访问。
- [x] ~~复核关联状态下的停机。~~ 北京时间 20:44:54 最后观察到第二次链路有效，无 IPv4，累计收发错误 424。20:45 单次有序返回配对 TWRP，489 个完整槽和串口均确认无线停止、Data 卸载和 PID 1 挂起后的 SystemOS 卸载。无 panic、写错误或卸载超时，重启原因读回 0。

### 2026-12-22 WPSS40 网络接口发现

- [x] ~~补充系统网络接口枚举。~~ 发现记录 对照系统程序和公开代码。设备仓库 `bdde11c` 新增 `native-t733-wlan-discovery.patch`，同时更新 `patches/t733-xnu/series` 与 `additions.list`。私有无线源码标签 `build/wpss40` 指向 `a50f238`。原有 IONetworkingFamily 保留，T733 的兼容服务只在本机无线工作线程发布。
- [x] ~~分开记录接口状态和失败方向。~~ [查询工具](wifi_status.py) 的 registry 记录发布时 IONetworkStack 是否可见、configd 的匹配查询及设备类型检查、wifid 的兼容路径调用、configd 被拒及分派失败数。bsd 记录 IFF_UP、IFF_RUNNING、IPv4 和 IPv6 协议描述符、设置标志、设置地址、媒体查询及链路通知计数。failures 的 output 是输出回调拒绝数，transmit 和 input 是发送到驱动、接收到 BSD 两个同步调用的失败数。后两项之和对应同一快照的 link.errors，各自保留最近一次 errno。计数不记录报文内容。
- [x] ~~验证主机逻辑、候选源码及 ARM64 调用点。~~ 管理和数据路径各 150 轮 ASan/UBSan、20 轮 TSan。用源码快照提取的注册回调在 C++ 类型模拟下验证了身份和类型区分、停机及并发访问。实机匹配仍需确认。核对实际清单 93 项及第 73 至 76 项的顺序，IOUserClient 目标文件有 5 处对兼容回调的调用。
- [x] ~~完成 ARM64 构建和双入口离线核验。~~ 93 个补丁和 31 个组件顺序一致，默认 76b 逐文件保持一致。第二项采用 WPSS40，固定 Data 种子、信任缓存和 GPU 附件均与原始输入逐字节一致。
- [x] ~~核实 WPSS40 实机写入及启动停止位置。~~ 2026-12-22 北京时间 20:56:02 单次记账，完整读回 512 MiB，BOOT 与 RECOVERY 保留。20:57:47 XNU 枚举，USB 接口授权正常。Data 挂载，SpringBoard 和 configd 启动，未见交换文件创建错误。独立 UFS 队列报告健康。
- [x] ~~区分 GPU 固件未完成与无线启动失败。~~ 2026-12-22，原 GPU 启动路径 在 PAS 13 初始化时连续 16 次收到中断回复，用尽循环次数。[无线工作线程](Pas.cpp) 等待后报告 gpu=6、zap=2，未启动无线 PAS，无扫描结果。[状态机](AthCycle.h) 报告 return_ready=0，禁止远程返回。未向设备发出返回命令。

### 2026-12-22 WPSS41 无线接口与串口

- [x] ~~将 A642L ZAP 的续执行和忙重试分开。~~ GPU 驱动 提交为 `abb0b94`。设备标签 `build/wpss41` 对应 `8c97db1`，只在编入无线驱动的内核中启用发现回调。私有源码为 `device/build/wpss41/source` 的同名标签 `0f868e4`。93 项补丁、31 个组件、5 处 IOKit 回调及默认 76b 逐文件读回通过。
- [x] ~~实机升级并检查 USB、存储与无线。~~ 北京时间 23:20:28 单次记账，读回 512 MiB，BOOT 和 RECOVERY 保留。UEFI 和 XNU 在同一端口获得访问权限。Data 已挂载，SpringBoard、configd、wifid、backboardd、gamed 已执行，未发现相同 PID 异常。未见交换文件创建错误。ZAP 的 42000201 请求在 15 次续执行后完成，忙重试为零。超过旧上限的路径仍待观察。无线 PAS 1、2、5 均成功，HTC 完成，wire=8、phase=4、state=2。首轮 20 个信道发现 20 个接入点。
- [x] ~~确认用户态发现和协议挂接。~~ 系统发现路径 的实机计数为 stack=1、queries=1、interfaces=1、controllers=4。接口 up=1、running=1、inet=1、inet6=1、setflags=2。23:33 前 47 次扫描共 847 条结果，未发生选网。
- [x] ~~区分串口开头缺失和设备写入竞争。~~ 两次 status 间主机、设备均增加 79660 字节。两次偏差都为 11259 字节，RX 多出 20 字节，dropped=44、overwritten=0，USB 失败和恢复均为零。对照四次有完整起点的历史保留槽，主机都缺最早 10235 至 12282 字节。
- [ ] 复核本机选网后关联、交付收发、分配地址和实际联网。
- [x] ~~复核 WPSS41 有序关机。~~ 北京时间 23:35:45 最后一次查询为 53 次扫描、958 条结果、0 次选网。23:36 返回配对 TWRP，重启原因清零。USB 记录到第二轮卸载，未收全结尾。414 个保留槽确认无线停机、Data 卸载、挂起 PID 1 后卸载 SystemCryptex，第二轮结束，无失败、写错误、超时或 panic。对照第 0 槽，主机文件恰好从字节 11259 开始。

### 2026-12-22 WPSS42 串口首段与日志读取

- [x] ~~隔离新打开的串口与旧命令。~~ NativeUsbDebug 在 DTR 边沿清空未完成命令。升起时给 tty 设置和清空输入队列预留 150 毫秒，继续处理 USB 通知、接收、ECM 和紧急输出。RTS 变化不延长等待。主机仍使用被动采集。
- [x] ~~区分预留和已发布的日志字节。~~ 日志环 让 USB 和 BootLog 分别读取，不再和写者竞争锁。写者在覆盖前先公布预留边界，读者检查读取期间有无覆盖。发生冲突时清空这次复制并保留游标。并发写者仍采用非阻塞方式，失败累计到 dropped。设备标签为 `8d04c64`，私有快照为 `9606da4`。
- [x] ~~按版本核对真实编译源。~~ [构建脚本](radio_build.py) 从设备标签提取 CDC 和日志代码，先用 [返回通道变换](../usb-return02/usb_source.py) 按字节还原 WPSS21 基线。WPSS42 使用新标签的实现。
- [x] ~~完整核对镜像和配对实机。~~ 93 项补丁、31 个组件、默认 76b 逐文件读回正常。23:46:41 记账，实机 512 MiB 启动区与本机镜像一致，BOOT 和 RECOVERY 未变。23:48:06 UEFI 枚举，23:48:26 XNU 枚举。两个阶段的 ttyACM0 均取得读写权限。
- [x] ~~实机确认首段。~~ 采集 `session.raw` 的第一个字节就是 Darwin 内核版本行。相对采集器的 connected 事件，首批 receive 在 134.76 毫秒后。DTR 与 RTS 的配置次序同前，未发 replay。VM 交换、Data 挂载、PID 1 和 SpringBoard 的起始偏移依次为 41854、45284、47040、75932。
- [x] ~~核对双向串口和保留日志。~~ 两次查询的 TX、日志游标及主机偏移分别为 259637 和 312015，RX 和主机写入分别为 25 和 64 字节。两次 ping 均获回复，无额外帮助行，丢弃、覆盖、恢复和失败均为零。返回后用 [本地检查工具](../../t733-usb-status.py) 对照保留槽，已经收到的 344066 字节自偏移 0 起全部一致。
- [x] ~~确认扫描、接口及关机结果。~~ 首轮 20 个信道发现 19 个接入点。23:57:58 已扫描 41 次、交付 766 条结果，未选网。configd 查询、接口和控制器匹配计数为 1、1、3，BSD 的 up、running、inet 和 inet6 均为 1。23:58:14 请求返回，配对恢复环境重启原因清零。USB 记录缺少关机结尾，295 个保留槽确认无线停机、Data 第一轮卸载、挂起 PID 1 后卸载 SystemCryptex，第二轮完成，无写错误、超时或 panic。

### 2026-12-23 WPSS43 读取时机和地址协商

- [x] ~~区分配置服务查询和地址协商进度。~~ [BSD 接口](AthIfnet.c) 按 configd 身份统计媒体查询，在发布前记 early，媒体激活时记 active。[管理请求](AthApple.c) 只报告原来允许的 GET 1、2、9、12 中最近一次分派失败的类型及返回值。权限范围未变。
- [x] ~~按关联分别统计 DHCP 和 ARP。~~ [报文分类](AthAddress.h) 只检查成功提交给驱动或交给 BSD 的本机未打标签帧。IPv4 要求无分片，DHCP 检查方向、端口、长度、客户端硬件地址、cookie、主选项 53 和结束标志。ARP 只统计本机发出的请求及指向本机的回复。新关联清零，不保存地址或载荷，不修改收发结果。应用层联网、租约生效及空口确认均须分别判断。
- [x] ~~核对本版构建和启动。~~ 私有源码标签 `build/wpss43` 为 `1f904e5`，设备为 `8d04c64`。93 项补丁和 31 个组件，默认 76b 保留。北京时间 00:07:00 记账，实机启动区完整读回，BOOT 和 RECOVERY 未变。00:08:25 和 00:08:45 分别获 UEFI、XNU 串口读写权限。
- [x] ~~实机覆盖 GPU 固件原循环上限。~~ ZAP 启动 的 42000201 请求完成了初次调用和 16 次续执行，设备忙为零，transport=0、result=0。旧版最多调用 16 次。实机 GPU=7、ZAP=6，DPU 已接管，Data、SpringBoard、configd 和 wifid 启动，未见交换文件创建错误。
- [x] ~~实测发现顺序。~~ 首轮 20 个信道 19 个接入点，IPv4、IPv6 协议均已挂接。第一次查询时 configd 的 11 次媒体读取中有 10 次先于接口注册。00:14:56 共 24 次，提前次数仍为 10。未发生选网，不能据此判定 DHCP 是否成功。见 发现分析 和 本地记录。
- [x] ~~核对串口和有序返回。~~ 两次状态报告起点为 258386 和 311941，收发及日志偏移一致，丢弃、覆盖和 USB 恢复为零。最后一次查询有 35 次扫描和 697 条结果。00:15:51 有序返回，重启原因清零。串口和 214 个保留槽都确认两轮卸载结束。采集器收到的 324300 字节与保留记录从偏移 0 起完全一致。

### 2026-12-23 WPSS44 接口发布顺序

- [x] ~~将接口接入 BSD 延后到首次被动扫描和 IOKit 匹配之后。~~ [无线收发](AthNet.c) 先记下身份核对成功的结果。[控制器](AthController.c) 在扫描成功后由同一工作线程完成 [服务匹配](AthRegistry.cpp) 和 ifnet_attach，然后对同一对象再次注册。GET 在发布阶段可用，SET 仍要等待服务就绪。见 21H461 通知与读取路径。
- [x] ~~区分 configd 和 wifid 读取无线角色。~~ 在原本的接口对象上记录两种调用方得到非空属性引用的次数。cfgrole 和 mgrrole 随 [状态工具](wifi_status.py) 的 config 行返回。只计单项属性查询，不改变返回对象。旧版采集保留原有字段。
- [x] ~~核对私有快照、ARM64 挂接顺序、最终内核与实机读回。~~ `build/wpss44` 私有源码 `c1d0006`，设备 `8d04c64`。构建选中 93 项补丁和 31 个组件，最长无线诊断行 210 字节。00:23:55 记账，默认 76b 保留，512 MiB 读回一致，BOOT 和 RECOVERY 未变。00:25:20 和 00:25:41 依次获得 UEFI、XNU 串口读写权限。
- [x] ~~确认实机注册时机。~~ 首轮覆盖 20 个信道和 18 个接入点。configd 初始媒体查询的提前次数从 WPSS43 的 10/11 降为 0/13。cfgrole=3、mgrrole=12，cfgcaps=2，up、running、inet、inet6 均为 1。北京时间 00:39:03 的记录为 54 次扫描、1033 条交付、0 次选网。配置服务 26 次媒体查询中仍无提前调用，失败总数保持 2。见 本地记录 和 对照依据。
- [x] ~~确认串口和系统服务。~~ 采集器从内核版本行开始。00:27:09 与 00:34:10，发送、日志和接收位置各自吻合，设备发送 261024、325718，设备接收 25、56 字节，未见丢弃、环回覆盖或恢复。GPU 初始化完成第 17 次续执行。Data 挂载成功，桌面及两个网络服务仍在，未见交换文件创建错误。

- [x] ~~核对较长会话的返回和串口尾部。~~ 00:54:16 最后一次查询为 96 次扫描、1820 条结果，未收到选网。配置服务仍是 26 次媒体查询、0 次提前、2 次分派失败。00:54:24 有序关机，串口和保留日志都记录了无线停机与两轮卸载成功。约 1729 秒内写入 858 槽，仍有槽 349 至 857。主机采集 468889 字节，从偏移 354078 至末尾共 114811 字节一致。前段无法再从保留槽核对。

### 2026-12-23 WPSS45 连接状态和无线发送反馈

- [x] ~~允许配置服务与管理服务同时读取连接状态。~~ [连接管理](AthStation.c) 让每个读取方使用独立的返回缓冲区，读前、读后检查扫描代次、连接序号和当前接入点。退出、切换和停机先停止接纳新读者，等待读取完成。原来的单一占用标记会令第二个调用方收到 EBUSY。
- [x] ~~为异步断线安排清理。~~ Linux 7.0.14 的 ath11k 在 `mac.c` 收到信标丢失时排入延迟工作（`3 * HZ`），收到匹配信标可以取消。[Scion 适配](ath11k-t733.patch) 只处理当前已连接的 vif，并在超时时再次核对是否仍缺信标。超时与管理帧断线在同一把锁下认领断线。先撤去载波，再由连接工作线程等待读者和收发回调排空、释放旧信道并通知上层。回调本身不拆接口，驱动不会自行选择其他网络。
- [x] ~~接入无线发送结果。~~ [驱动诊断](AthDiagnostics.c)、[接口](AthIfnet.c) 和 [解析器](wifi_status.py) 加入 `feedback`。`missed` 和 `expired` 分别计当前连接漏信标与确认超时。`acked` 为带 ACK 标志的完成回调，`unconfirmed` 为需要确认但未标记 ACK 的完成回调，`noack` 为无需确认，`freed` 为没有完成状态的 free_txskb。仅计 `HW_80211_ENCAP` 数据，可能包括 EAPOL。以上从驱动启动起累计，不能和单次关联的 DHCP 计数或 BSD 发送成功数逐包对应。旧采集不补零。
- [x] ~~核对无线构建输入。~~ 私有快照 `build/wpss45` 为 `e0b99e9`，设备 `8d04c64`，GPU `abb0b94`。18 份驱动文件没有生成占位函数，适配层解析 44 项导入。ARM64 目标文件的两种发送完成与释放路径调用反馈函数，连接超时和管理帧接收路径均可以通知断线。本版 XNU 选择 93 项补丁，第 76 项为无线发现，11 行诊断的最长记录为 210 字节。

- [x] ~~安装第二项并确认系统运行。~~ 2026-12-23 北京时间 01:03:39 记账，最终内核为 31 个组件，设备启动区 512 MiB 读回一致。默认 76b、BOOT 和 RECOVERY 保留。01:05:04 和 01:05:24 两次取得串口读写权限。GPU 固件完成 13 次续执行。Data、SpringBoard、configd、wifid 和 UFS 报告正常，未见交换文件创建失败。
- [x] ~~确认无线服务与首批计数。~~ 启动报告确认 20 个信道、20 个接入点。首次只读查询已进入下一轮扫描，`busy=1` 时临时清空当轮信道和接入点数。`early=0`、`media=13`、`cfgrole=3`、`mgrrole=12`、`cfgcaps=2`，IPv4 和 IPv6 协议均已挂接。01:08:55 扫描请求 22 次、交付 433 条结果，提前查询仍为 0/26，配置服务分派失败保持 2。尚无选网，`feedback` 均为 0。
- [x] ~~复核长时间扫描和有序返回。~~ 02:03:33 查询累计 179 次扫描、3369 条结果，未选网，配置服务保持提前 0/26 和分派失败总数 2。USB 的 18 次命令均有应答。02:03:45 返回，串口与 509 个保留槽均确认无线停机及两轮卸载，没有超时或写错误。主机采集 781936 字节，末尾 235007 字节与保留区逐字节一致。
- [ ] 需在后续版本实测选网、无线完成反馈、地址分配和正常通信。需要在真实失联发生后再核对信标超时和资源释放。不会主动制造断线。

### 2026-12-23 WPSS46

- [x] ~~固定私有源和两种可选驱动。~~ [候选构建](radio_build.py) 和 [双入口](dual.py) 使用 `device/build/wpss46/source` 的 `build/wpss46`（`c061e06`）。沿用 WPSS45 的无线归档，增加 `t733-pen=1` 与 `t733-blank-boost=1`，分别控制 [W9021](../pen/README.zh.md) 和延迟背光。手写笔退出通知只加入新板的返回头文件。第 73 至 76 项 XNU 补丁与上版一致。
- [x] ~~修正挂载检查。~~ WPSS45 返回后原预检在 `259:18` 被分配给 metadata 时停止。用 [同一段检查](../../twrp-usb.py) 复核启动时实际分配给 userdata 的设备号。安装器继续核对旧镜像、分区及唯一映射，每次写入前核对两个挂载表。上次生成的安装包及写入记录不改写。

- [x] ~~实机核对角色和扫描。~~ 首轮 20 个信道、18 个接入点。02:19:29 至 02:24:46 的四份快照中，`cfgrole=3 mgrrole=12 cfgcaps=2`，媒体调用 13 增至 26，提前调用为零。`registry.failed=2` 保持不变，最近一次仍为未关联时的 GET 1、错误 6。到第四份累计 35 次扫描、585 条结果，无选网请求。

- [x] ~~核对末次状态与返回。~~ 02:37:35 共 72 次扫描交付 1232 条结果，七份快照无关联。02:37:42 单次返回，驱动排空与无线停机后，先卸载 Data 再挂起 PID 1 并卸载系统。保留记录确认系统卸载阶段结束，重新配对后重启原因 0。

### 2026-12-23 WPSS47

- [x] ~~串行接入 W9021 电源状态读取。~~ [Pas.cpp](Pas.cpp) 仅在专用板启用 `T733_PEN_SUPPLY`。[BoardRadio](AthBoard.inc) 复用已有资源表和 DRV2，独占无线生命周期后、无线电源申请前读取。仅使用 TCS1 的第 9 至 15 个位置（从零计），不占用无线原有三组位置。见 [供电说明](../pen/README.zh.md)。

- [x] ~~核对实机供电交接、无线扫描和退出。~~ 02:49:15 读取和清理 7 条命令后，首次扫描获得 20 个信道、17 个接入点。02:57:31 共 42 次扫描交付 744 条结果，未选网。媒体提前调用 0/26，注册失败计数维持 2。02:57:40 有序返回，停机和卸载成功。

### 2026-12-23 WPSS48

- [x] ~~接入笔工作电源和退出清理。~~ 仅将第二项的笔参数改成 2。无线工作线程复用现有映射和 DRV2 所有权。[AthCycle.h](AthCycle.h) 在许可返回前核对手写笔的停机与归还。无线核心和固件保持不变。见 [电源记录](../pen/README.zh.md) 和 本地记录。
- 实机在确认唯一 `ldoc13`、地址 `0x41500` 和初值 `3000/0/7` 后发送了 3300 mV 请求。读回 `0x80000ce4`，低 13 位为 3300 mV。WPSS48 代码误将整字与电压比较，在使能命令前停止。恢复请求和独立读回分别为回复 0、`0x80000bb8`（低 13 位 3000）。初始使能为 0，期间未写使能，笔 I²C/HID 未启动。7 条命令均已清理，但 `rail release ... safe=0`，无线工作线程失败，未获 `return_ready`，没有发返回命令。设备仍在 WPSS48。详情。
- [x] ~~核对写入和串口接收。~~ 03:06:37 单次记账，512 MiB 启动区完整读回相符，BOOT 和 RECOVERY 保留。主机先后获得菜单与 XNU 串口读写权限。03:49 的被动快照从内核版本行开始已收 524435 字节，当时未发主动查询。

- [x] ~~核对 WPSS48 双向通信和存储状态。~~ 04:07 通过采集服务各发一次 `ping` 和 `status`，均获应答。主机偏移、内核日志及发送计数同为 640458 字节，反向均为 13 字节，无丢弃、覆盖、恢复和失败。UFS 队列报告无超时、复位或写错误。未请求选网、关机或返回。见 本地记录 与 本地记录。

### 2026-12-23 WPSS49

- [x] ~~修正电压、使能及模式的回复解析并封装双入口。~~ 私有源 `bef16ff`、笔 `52972e4`。[电源实现](../pen/PenSupply.h) 只按位域比较参数，仍检查完整响应和事务状态。93 项补丁、31 个组件及无线核心保留。
- [x] ~~确认使能后的正常地址应答、无线启动、关机时的引脚释放和电压归还。~~ WPSS49 在 3300 mV 使能 210.449 毫秒后取得 W9021 应答。无线首轮 20 个信道 16 个接入点，累计 15 次扫描、222 条结果，未选网。关机时完成 11 次电源事务，关闭后恢复 3000 mV，在无线返回就绪前归还。见 本地记录 与 本地记录。
- [x] ~~核对自主返回和串口记录。~~ 07:52 单次有序返回，07:53 重启原因读回 0。主机采集的 280094 字节全部与保留区相同。两轮卸载均完成。

### WPSS50 的主机入口

版本化的主机程序随隔离工作区 `work/wpss50` 保存。该版串口状态增加发送完成、队列状态和按四段序号关联的 UFS 报告。Wi-Fi 的 probe 在地址查询前后复核链路代次，traffic 只累计同次连接的收发和错误，切换连接时与地址分类同时清零。没有发起地址查询时，ipv4 为 0 不足以判断系统未分配地址。

### 离线复核网络状态

在工作区根目录运行 `python3 -B t733-usb-status.py --network-history session.raw`。该入口只读本地日志。按连接与收包事件检查偏移，以相邻命令为界，从 `status` 和 `network` 中各取一份字段完整、ECM 行结束的无线计数。拒绝回放、多次启动或不匹配的记录。`time` 为主机发命令的 UTC 时间，`offset` 为发出时主机已收字节数。`pending` 表示开放会话末尾尚无完整回复，不能由此认定设备没有回复或再次发送命令。

- WPSS40 至 42 没有关联代次，`association` 为 null。WPSS43 起，0 表示尚未确认关联。新关联清零 DHCP 与 ARP 分类，断开保留最后一次的分类。收发总量与错误数跨关联累计，分组只列实际观测到的代次。
- `new_configd_failures` 取相邻快照的 `registry.failed` 增量。第一份快照或计数倒退时留空。`failedget` 和 `error` 保留最近的一次失败。只有总数增长才能确认发生了新的分派失败。`cfgrole` 和 `mgrrole` 只说明查到了非空属性对象。
- 选网、关联、接口激活、报文交付、取得地址和外网可达性分别判断。不能把 `link.ipv4=1` 解释成能上网。快照中没有网络名称、地址、口令或帧内容。

### 2026-12-23 WPSS64 首次确认 DHCP 与双向流量

- 本机发起两次选网，一次离开。两次均通过认证、关联和地址查询。主机只请求计数，未发送选网或离开指令，无法从计数确定选网请求由人操作还是由系统发起。
- 第一次关联取得完整 DHCP 四步，各一次。第二次关联的 DHCP 请求和确认各一次，未见 NAK。两次读取都处于本次关联内，核对前后代次未变，接口已启用，IPv4 非链路本地。见 本地记录 和 `wpss64-network-held.log`。
- 第二次关联的收发从 35、21 增至 354、252，跨两次连接累计 420、299，发送确认 420，丢包及收发交付失败为 0。两次连接之间接口输出失败增加 2，最后一次为 ENETDOWN，之后不再增加。记录只保留最近一个 errno。不能把接口输出失败计入交付失败，也未用收发量判断外网可达性。见 `wpss64-network-steady.log` 和 [接口](../../rebuild76/wifi/AthIfnet.c)。

### 2026-12-23 WPSS66 请求分类与 WPSS67 信道查询

- WPSS66 在未选网时完成 14 轮扫描。配置服务两次读取当前网络失败，最后的 GET 1 是尚无关联时的 ENXIO。dispatch.step 的 1 至 6 分别为分配、尚未挂接、未关联、已关联但站点忙、读取当前状态及交付答复。scanning 对应第 4 步，站点忙还可能包含电源切换与离开。该字段不能单独证明正在扫描。
- 82 个未支持调用中 SET 383 有 28 次，其他 GET 和 SET 分别为 38 和 16 次。快照中观察到 GET 207 和 GET/SET 51。具体计数。从未传输请求载荷，未请求修改系统地区。
- 21H461 的 wifid 在 0x10001ea94、0x1000699e0 对 207 调 Apple80211CopyValue，失败诊断明确标记 APPLE80211_IOC_CHANNELS_INFO。IO80211 在 0x1dfd900bc 单独比较 207，转到 0x1dfd96320，读 10016 字节。0x1dfd96350 从偏移 12 读 16 位计数。循环 0x1dfd96394 至 0x1dfd96560 每次读一个信道。键名来自 `work/wifi-refs/discovery-21H461/IO80211.const` 的 0x1eafd3c58 至 0x1eafd3d38，按 32 字节递增。对应的字符串在同目录的 `IO80211.text`。51 的 SET 经 0x100071600 调用 Apple80211Set，0x10007167c 的诊断说明它用于地区设置。
- [WPSS67 的 GET 207](../../rebuild76/wifi/AthApple.c) 只对原本允许的无线管理服务开放。沿用 GET 27 和 254 的 20 MHz 频率、被动限制、频段和信道掩码。位图为偏移 4816 的 32 位数组，信道号和被动标记分别从 814、2014 开始。无 DFS、40/80 MHz 或 6 GHz 声明。底层边界只提供禁止主动发起和雷达两项限制，没有单独提供室内标记，该列留零，不能据此推断允许室外使用。允许列表仍受本机驱动约束。各列与 Scion `be1eaee` 的 `drivers/wifi/hakios.apple80211.c` 第 84 至 94、390 至 412 行交叉核对。
- `channels.ok` 只在复制给调用方成功后增加。count、low、passive 是最近一次交付的信道总数、2.4 GHz 数和仅被动数。error 是最后的失败码。get51 和 set51 含在其他调用计数内，query 和 command 仅记录除 51、383 外最后的未实现调用编号。配置读取、地区和属性权限均未扩展。

### 2026-12-23 WPSS67 信道信息与剩余请求

- WPSS67 实机计数 中 GET 207 成功一次，20 条信道中 11 条在 2.4 GHz，9 条在 5 GHz。GET 51 有 3 次，SET 51 有 13 次，SET 383 有 28 次。其余不支持的编号最后为 GET 115、SET 419。
- 21H461 IO80211 的 GET 115 走到 0x1dfd92260，读 1368 字节。0x1eafd1418 起每 32 字节一项的键包括关联与未关联期间的休眠时长、时间戳和不同类别的扫描次数与时长，区分即时和缓存值。现有驱动未提供这些完整的功耗统计，不能只填扫描次数。
- 同版本 wifid 的 SET 419 在 0x100071384 传入 8 字节，0x100071400 附近诊断与 LTE 限制信道相关。没有据此修改当前信道限制或接受该请求。静态依据见 `work/wifi-refs/discovery-21H461/`。

### 2026-12-23 WPSS69 在扫描期间提供信道计划

- [站点线程](../../rebuild76/wifi/AthStation.c) 在调用 radio.scan 前持锁发布本轮信道计划，扫描期间 GET 27、207 和 254 可取该快照。接入点结果仍在原有同步范围内。没有扩大调用方权限、信道范围或开放地区写入。
- 实机记录 中 notices.plans 为 2，表示扫描期间取用了两次内部计划。GET 207 成功复制一次，共 20 个信道。扫描 24 次，383 条结果。24 次扫描通知的 kev_post_msg 均返回 0，不能说明用户进程已收到事件。control 只统计到达分派后的错误、离开和电源调用，其各项均为 0。未选网。
