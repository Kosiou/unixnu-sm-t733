# SM-T733 双功放与 LPASS 音频

2026-12-23 使用原厂 T733XXS9DYF1 的三份叠加树、相邻 Samsung SM7325 内核
`8d025943bccd` 和 21H461 的串口采集。尚未驱动功放、读写寄存器或采集音频。
[板级核对](audio_board.py) 输出在 `logs/t733-audio-board.json`。

## 控制总线

| 项目 | 三份叠加树一致的结果 |
| --- | --- |
| QUPv3 SE1 | 0x984000，长度 0x4000，I²C 18，400 kHz，qcom,shared，TLMM 4 和 5 |
| 左侧 CS35L45 | 18-0030，bd-suffix 为 _0，mfd-suffix 为空 |
| 右侧 CS35L45 | 18-0031，bd-suffix 为 _1，mfd-suffix 为 _r |
| 共用引脚 | reset 为 GPIO6，中断为 GPIO55。左侧引用两脚的默认 pinctrl |
| 电源引用 | 两片的 VA 与 VP 都指向 dummy_vreg。该节点无法证明实际供电已开启 |

`/soc/cirrus_amps` 按左、右顺序引用两个节点。Android 的
`arch/arm64/configs/vendor/gts7fewifi_eur_open_defconfig` 第 566 至 567 行选择
Cirrus 放大器和 CS35L45 I²C 模块。控制器驱动来自
`drivers/i2c/busses/i2c-msm-geni.c` 的 i2c_geni。功放驱动名见
`sound/soc/codecs/cs35l45-i2c.c` 的 cs35l45。未使用 I²C 总线扫描、复位或探测写入。

## 数据通路与待确认的参数

`qcom,codec-conf` 为 0x52，对应 `techpack/audio/asoc/lahaina.c` 的 CS35L45_STEREO。
该文件第 1068 行按设备名映射左右前缀。第 9859 行选择双声道配置。
`techpack/audio/asoc/msm_dailink.h` 第 467 至 504 行的 CS35L45 分支在 QUAT TDM
的 RX_0 和 TX_0 都引用两个功放。RX 是播放方向，TX 是回传方向。两者都不能用来推断板载麦克风数量。

| 方向 | 端口 | 分组 | DT 时钟属性 |
| --- | --- | --- | --- |
| RX_0 | 36912 | 37168 | 6144000 Hz |
| TX_0 | 36913 | 37169 | 6144000 Hz |

- `qcom,quat-mi2s-gpios` 实际指向 LPI 控制器中的 QUAT TDM，引脚 0、1、2、3 分别为 SCK、WS、SD0、SD1。
- `lahaina.c` 第 595 行的初始偏移为 RX 0、4，启用 Cirrus 时 TX 0、4、8、12。
  第 716 行的时隙数组初值为 8 个 32 位槽。第 2708、2916 和 9883 行说明
  `qcom,tdm-max-slots=4` 用于限制映射项，实际槽数有单独的 mixer 入口。
  第 5835、5916 和 5970 行按运行时参数设置 CPU DAI 的槽、映射与时钟。
  时钟由采样率乘槽宽再乘槽数得到。6144000 Hz 与 48 kHz、4 × 32 相容，运行值仍待核实。
- `sound/soc/codecs/cs35l45.c` 第 1172、1196、3127 行及同名头第 667 行区分
  槽宽和样本有效位，默认槽宽为 32 位，set_tdm_slot 只保存槽宽。
- APR 子系统名为 apr_adsp。原厂 `techpack/audio/ipc/apr_tal_rpmsg.c` 第 222、270 行
  处理 apr_audio_svc。原厂 ADSP GLINK 的显式子节点中只确认 IPCRTR，仍需观察
  [ADSP](../sensors/README.zh.md) 是否实际发布音频服务。
- 两个 WCD 主 codec 节点均 disabled，声卡有 `qcom,wcd-disabled=1`。
  DMIC 的三个时钟与数据组使用 LPI 6/7、8/9、12/13。
  对应节点的 TLMM 列表分别为 150/151、153、156/157。设备树中的 6 条逻辑路由不代表物理麦克风数量。

## 交叉核对

[历史统计](../maintenance/process_history.py) 的 `logs/wpss39-48-avmotion.json` 显示
10 次启动中 mediaserverd、audiomxd 各执行成功一次。WPSS40 串口第 5231 行记录 SpringBoard
发起关机，第 5633 和 5806 行分别记录这两个服务以信号 9 退出。其他 9 份记录截至采集位置
未见二者退出。进程启动不证明已提交 PCM。

[恢复环境核对](recovery_audio.py) 复用 [配对检查](../sensors/recovery_dt.py)。
离线已对照三份叠加树的 13 个节点、95 个字段。进入配对的 TWRP 后可核对真实 DT，
再沿 sysfs 逐层核对 984000.i2c、i2c-18、18-0030 与 18-0031 的父子关系、
节点和驱动。缺少驱动绑定仅说明恢复环境当时未绑定。不会打开设备文件。

后续先确认原厂 mixer 所选路径、槽宽、映射、采样率和时钟，再确定 ADSP/APR 的服务状态。
功放初始化、独立保护参数、静音、音量与退出顺序均需有本机依据。不得根据 DT 占位电源、
通用默认值或仅一侧功放的配置启用输出。

## 2026-12-23 配对恢复环境

旧版 95 项比较中，QUAT 的 pinctrl-0 有一项原始编号差异。恢复环境的四个引用
为 1497 至 1500，分别指向相同的 SCK、WS、SD0、SD1 活动态节点。睡眠态也
逐项对应。八组的 48 个 mux 和 config 属性一致。新的比较在同一恢复会话中
解析两个状态的引用和组节点 phandle，拒绝重复、空值、顺序不符以及配置变化。
I²C18 已注册，两个功放都有节点，未见绑定到预期的驱动。
见 logs/wpss48-audio-quat-{links,mux}.json 及 logs/wpss48-live-recovery_audio.json。

logs/wpss48-live-recovery_config.json 的默认 mixer 配置中，QUAT_TDM_RX_0 为
2 声道，QUAT_TDM_TX_0 为 4 声道，均使用 S24_LE。左侧 ASPRX1/2 分别为 0、1，
ASPTX1/2 为 0、2。右侧 ASPRX1/2 为 1、0，ASPTX1/2 为 1、3。采样率、槽宽、
运行时的路由和功放保护状态仍待证实。未启动播放或录音。

## 2026-12-23 APR 核心服务版本

[AprCore.h](AprCore.h) 只实现一次 AVCS_CMD_GET_FWK_VERSION。按服务 3 从 APPS 向 ADSP
发送 20 字节，使用原厂的顺序命令、零端口、零令牌。严格核对返回方向和长度，分别记录
接收通知、基本回复与完整版本表。只报告服务总数、CORE、AFE、ASM、ADM 是否出现，
以及后三者的接口版本。不要把基本回复或传输交付当作完整的能力表。
该操作不初始化音频路径，不涉及共享缓冲区、功放、电源、采集或播放。

WPSS82 在就绪后 1958 毫秒发出查询，1980 毫秒收到回复。传输已交付，但原有固定
头部检查返回 -2，未确认服务版本。见 work/wpss82/logs/wpss82-board-final.json。

WPSS83 按原厂 drivers/soc/qcom/apr.c 的接收路径处理 0、1 两种头部版本。
从固定前缀取操作码，跳过完整的可选头后才解释负载。要求总长和服务条目数精确匹配。
aprheader 只记录长度、版本、类型、上六位非零标志、长度匹配和方向匹配掩码。
低到高七位分别表示源服务、源域、源端口、目标服务、目标域、目标端口、令牌相符。
reply 取 1、2、3 分别表示已接受、基本回复、版本表，其他操作码只报 0。
等待发送的上限为 3500 毫秒，发出后至多等 1300 毫秒，未发送也只等到 5000 毫秒。

## 2026-12-23 WPSS83 实机和 WPSS84 播放端口查询

WPSS83 就绪后 1945 毫秒提交版本请求，1968 毫秒已收到 148 字节的 APR v1 回复。
头长 32 字节，类型 1，7 项路由条件和包长均相符。8 项服务包括 CORE、AFE、ASM、
ADM，后三项 API 版本分别为 10、2、4。见 work/wpss83/logs/wpss83-board-final.json。

WPSS84 的 [回复检查](AprReply.h) 对每个请求独立核对操作码、长度、令牌和路由。
[端口查询](AprPort.h) 仅在确认本机 AFE 版本 10、根域和音频域已上线且前一条
交付确认允许复用时，发出一次 AVCS_CMD_ADSP_EVENT_GET_STATE。就绪为真且再次
获准复用后，间隔至少 200 毫秒向 QUAT TDM RX_0 发送一次带内 GET_PARAM_V2。
端口 0x9030 对应原厂枚举下标 103。按未启用 instance ID 的原厂通路，
只查模块 0x1020c 的 TDM 参数 0x1029d，共 36 字节。共享地址与句柄均为零。
没有设置参数、启动端口、打开会话或访问功放。未配置时返回的错误不能替代时钟、
位宽或声道读数。仅在实际返回完整参数时计算采样率乘每帧槽数乘槽宽的位时钟。

## 原厂扬声器路径

2026-12-23，见 logs/wpss83-audio-routes.json 和 [原厂筛选表](../stock-config/audio_routes.py)。
三份主输出策略均有 48 kHz、16 位、立体声。803 条 mixer 路径中，42 条按路径引用
同时设置双侧 SPK、DSP1 Enable 和 DSP_TX1 到 DACPCM。两个 DSP 默认都以各自
ASP_RX1 为输入，左、右的 ASP_RX1 默认分别是 0、1 槽。默认 RX 是 S24_LE 两声道。
不能用策略层 PCM 宽度代替硬件位宽，没有得到实际槽宽与采样率组合。

## 2026-12-23 WPSS84 就绪事件和 WPSS85 的解析

WPSS84 在 6107 毫秒提交请求，6130 毫秒收到 36 字节、32 字节头的 APR v1 包。
长度、路由、令牌和 0x1290d 都匹配，但状态包的类型是事件 0。原有检查要求类型 1，
在读负载前返回 -13。没有判断出就绪状态，也未发送端口查询。
见 work/wpss84/logs/wpss84-board-live.json。WPSS85 只对该状态操作码要求事件类型，
继续要求四字节负载。进度、基本应答、版本和配置应答仍须为类型 1。

## WPSS85 的只读控制线与时钟

仅第二启动项传入 t733-amp-info=1。0、1、2 分别为无线启动前、已完成扫描和
ADSP 退出且电源恢复后。[引脚](T733AmpPins.inc) 从现有 TLMM 锁内取两次配置，
不读取 4、5 的数据，只在 6、55 均按各自条件可读时分别记录 GPIO 输入和输出锁存。
位图按 4、5、6、55 排列，mux、pull、drive 每脚分别 4、2、3 位。IRQ、驱动占用或
配置变化会使对应控制线的 valid 位清零。不接管引脚或应答中断。

[时钟](T733AmpClock.inc) 从触控持有的 GCC 映射中只读 WRAP0 主、从 AHB 与 SE1，
对应 votes 的低三位。按原厂 GCC 编号 70、102、103 核对三份叠加树。changed 位图
按表中九个寄存器的顺序排列，位 9 表示采样中监测到停机。未开启分支、改动投票、
访问 I²C 或改变功放复位。映射不存在时不能把零当作有效状态。

## 2026-12-23 WPSS85 实机与 WPSS86 只读查询

WPSS85 在 6101 至 6123 毫秒取得非零就绪回复。6333 至 6356 毫秒收到
GET_PARAM_V2 回复，96 字节含 32 字节头，状态为 2。原厂 apr_audio-v2.h
定义为 ADSP_EBADPARAM。命令、路由、长度和令牌匹配，错误响应不能说明端口
已配置，未读取后面的参数。见 work/wpss85/logs/wpss85-board-final.json。

WPSS86 在相同先决条件下单独发送 GET_PARAM_V3，操作码 0x100fb，响应为
0x10108。参考 q6afe.c 的 q6afe_get_params_v3，模块实例为 0，保留位和映射字段
全零。APR 长度为 52，GLINK 末尾四个填充字节不属于请求。没有回退重发。
支持性待实测，AFE API 10 本身不能证明原厂用户态是否开启实例模式。
aferead 的 envelope 低五位依次表示模块、实例及保留位、参数、数据长度、
总长度相符。状态非零时仅保留头部比较位，不解释参数。

WPSS85 三组引脚与时钟均稳定。GPIO4、5 未复用，6、55 下拉且读低，四者均为
输入，未见中断使能或已有处理者。WRAP0 主从 AHB 均有表决，SE1 无表决，分支
和根时钟停止。配对恢复环境中 [SE1 路由](recovery_se1.py) 核对了 46 项属性，
包括控制器的三项时钟、两个引脚状态和 GPI 的 TX/RX。GPI 选择串行引擎 1，
协议 3，两路各 64 项，优先级 0。见 logs/wpss85-live-recovery_se1.json。
这些声明不能证明接口已进入某种模式。

WPSS86 仅在第二项的 t733-amp-info=2、无线首次就绪、时钟与四脚的接管条件
仍匹配时申请 SE1 的本地分支。只读映射寄存器，核对两次协议、忙位、FIFO、
内部时钟和中断路由。没有读数据线、FIFO 数据、命令或 DMA 描述符。
不操作 GPIO，不写 SE1。读数失败也释放本次申请的位，核对原有状态后才报告读数。
released 是 AP 请求撤销，restored 还要求整个原始表决与门、时钟源均恢复。

## 2026-12-23 WPSS86 实机与 WPSS87 端口参数

WPSS86 的 AFE GET_PARAM_V3 返回 88 字节，头长 32，版本和类型均为 1。
状态仍为 ADSP_EBADPARAM，envelope 为 0x17，仅长度字段不符，未取任何配置值。
SE1 两次读取主从固件均为 0x303，命令空闲，FIFO 可用且 DMA 关闭。收发几何均为
0x2010，时钟 0x11/0，事件与中断路由分别为 0、15。已撤销分支请求并恢复原状。
见 work/wpss86/logs/wpss86-board-final.json。原厂 i2c-msm-geni.c 的 FIFO 分支会
清除共享模式标志，因而需要以实机接口为准。板上电源和外部接管方仍待核实。

WPSS87 的 t733-amp-info=3 增加两组 IOAudio2Device 和 IOAudio2DeviceUserClient
类、对象大小及实例数观察，只对设备执行非阻塞匹配。lookup 低三位表示字典已分配、
返回迭代器和遍历完整。未返回迭代器时不推断一定零匹配。SE1 仅在协议、忙位、
接口模式仍符合 WPSS86 时读时钟源、SCL 计数、主从中断状态和使能、FIFO 字数、
水位及字节粒度。仍不操作 I²C 数据、命令、引脚、复位和功放寄存器。

原厂 techpack/audio/asoc/msm-dai-q6-v2.c 第 11480 行的 set_sysclk 在运行时
更新时钟。lahaina.c 第 5969 行以采样率、槽宽及总槽数相乘。按默认 48 kHz、
8 个 32 位槽推算为 12288000 Hz。槽偏移 0、4 字节对应掩码 3。采用原厂 mixer
的 S24_LE 双声道。只将其作为待核对参数，未观察线上的真实时钟。

WPSS87 在就绪后向 QUAT RX_0 发送一次 92 字节 SET_PARAM_V3。载荷为
16 字节参数头和 36 字节 TDM 配置。仅当 0x110e8 携带完全匹配的命令号和零状态、
传输确认允许复用时，至少再等 200 毫秒才回读一次。readback 的低九位按顺序对应
[format](AprPort.h) 的九个字。没有时钟、分组、端口启动、映射、会话或 PCM 请求。
参数只在本次签名 ADSP 生命周期有效。回读失败与设置失败分别报告。
