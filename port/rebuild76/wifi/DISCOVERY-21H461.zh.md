# 21H461 无线接口的发现和 IP 配置

2026-12-22。在本机只读分析 iPadOS 17.7.11 的 wifid、configd、IPConfiguration 和 IO80211。未修改系统可执行文件或共享缓存。`audit-discovery.py` 核对两个服务的程序和启动配置，以及插件的程序和 Info.plist。`audit-apple.py` 核对框架。检查只覆盖这一构建。签名元数据只能说明文件里的声明，调用时仍要通过 XNU 的平台进程、签名身份及权限检查。

## 静态观察

- wifid 在 `0x100084ba0` 注册 IOService 通知。匹配字典的键是 `IOPropertyMatch`，条件是 `IO80211InterfaceRole=Infrastructure`。回调 `0x10008771c` 读取 `IOInterfaceName`，调用 `0x1000a89cc`，用 `SIOCGIFMEDIA64` 确认当前媒体类型为 `IFM_IEEE80211`。之后还要在动态存储的接口数组中找到此名，按名称取得服务并复核角色。服务需要有父节点。这些条件分别对应 AthRegistry.cpp 和 AthIfnet.c。
- configd 在 `0x100012f24` 枚举 AF_LINK 地址，在 `0x1000133cc` 的链路事件分支响应接口接入，随后更新动态存储。XNU 的 ifnet_attach 在 bsd/net/dlil.c 中发送 `KEV_DL_IF_ATTACHED`。另一个监听 IONetworkInterface 的注册分支并不能单独证明这个动态列表必须由同名类发布。
- 共享缓存中 `Apple80211BindToInterfaceWithParams` 调用 `Apple80211BindToInterface`。普通接口可以从 IOKit 绑定转到 BSD ioctl 路径。该路径检查接口列表和角色，以 GET 12 读取 16 字节能力位图，并将 ioctl 结果返回给上层。无需将主接口声明为虚拟接口。绑定路径的判断来自 __text 原始 ARM64 代码、LINKEDIT 符号和 DATA_CONST 字符串的组合，未在平板上观测到此分支。
- com.apple.configd 和 IPConfiguration.bundle 的声明都包含 `com.apple.network.IPConfiguration`。插件在 `0x30bd4` 先绑定接口，再用 GET 1 和 GET 9 读取当前网络及接入点。读取失败时无法生成当前网络对象。`0x30de0` 还读 GET 2 认证类型。`0x30f90` 请求的可选 387 作用域标识当前不提供。
- WPSS34 允许持有 `com.apple.wifi.manager-access` 和 `com.apple.private.corewifi` 的平台进程 `com.apple.configd` 执行 GET 12、1、9、2。后三个查询还要求有已确认的当前连接。不给它 SET、扫描列表或其他请求能力。平台进程 `com.apple.wifi.manager` 的管理权限条件保持原样。驱动只报告成功计数 cfgcaps 和 cfgreads，不把网络名、接入点、凭据或地址放入诊断。
- 另行核对同一份 IO80211 的 LINKEDIT 符号和 ARM64 指令。普通 `Apple80211Disassociate` 在 `0x1dfd9c4a8` 设置类型 22，载荷长度为 0。`Apple80211DisassociateExt` 在 `0x1dfda42cc` 使用相同类型，允许 8 字节扩展信息。两条路径均转到 `0x1dfd9de14` 的 `Apple80211Set`，类型 22 的分发目标为 `0x1dfd9f2f8`。wifid 中可见对两个符号的调用。WPSS35 保留原有管理进程限制，在关联尚未完成时也接受取消。该项依据额外的本地符号和 [逐条指令核对](audit-apple.py)，尚未确认实际设置页触发的时点。

- [本地框架核对](audit-apple.py) 另查了 Apple80211AssociateAsync 的 856 字节请求。默认模式写入偏移 4，值为 2。低层认证写入偏移 6，值为 1。WPA2-PSK 分支将 8 写入偏移 8。普通开放网络路径清零密钥区。该结论来自框架代码，未记录设置页请求的原始内容。

- WPSS38 在设置页未发起选网时就有未支持的 SET 383。对照 LINKEDIT 和本地指令，`Apple80211SetProperty` 在 `0x1dfd85018` 使用类型 383，长度 4104，进入 `Apple80211RawSet`。`Apple80211AssociateAsync` 在 `0x1dfd9a9c4` 使用类型 20，长度 856。两类请求要分开统计。单凭 383 不能推断用户已发起关联，也看不出具体是哪项属性，不为此伪造写入成功或记录属性载荷。

## WPSS40 接口发现与协议挂接

2026-12-22。本机系统程序的版本记录为 configd-1300.120.2.701.2 和 bootp-455.100.4。对照 Apple 开放源码的 `apple-oss-distributions/configd` 标签 `configd-1300.120.2` 及 `apple-oss-distributions/bootp` 标签 `bootp-455.100.4`。configd 公开版没有本机版本后缀，以下对静态路径的判断仍需实机计数验证。

- 在本机 configd 中，InterfaceNamer 在 `0x100019ed4` 构造 IONetworkInterface 匹配字典，在 `0x100019f04` 注册 IOServiceFirstMatch。回调从 `0x10001ae84` 开始，`0x10001aed0` 调用 _SCNetworkInterfaceCreateWithIONetworkInterfaceObject。默认网络配置入口在 `0x10005dc38`，与 `0x10005b020` 的预配置服务入口分开。
- 对照 `SystemConfiguration.fproj/SCNetworkInterface.c` 的接口枚举和进程间类型查询。普通网络接口走 IONetworkInterface 的兼容性检查。以太网类型还要检查父节点是否提供 IO80211Controller 接口，才能按无线设备处理。已有的角色和名称属性可满足 wifid 的属性匹配，不能单独触发接口类通知。接口已经由 BSD 命名，用 SelfNamed 表达。没有使用 HiddenConfiguration，该属性可能使 PreferencesMonitor 删除已经保存的同名网络服务。
- 设备补丁 仅在链接了无线适配器时为用户态网络发现调用驱动。匹配通知可在首次扫描前注册。实际服务仍在初次扫描通过后发布。[AthRegistry](AthRegistry.cpp) 的两个类继承 XNU 的 IOServiceCompatibility，分别保存兼容属性。核对调用方身份和权限，查询对象时再核对其实际 T733 类型。不修改内核类型转换，不注册同名网络类，不开放用户客户端或额外 ioctl。用户态兼容性不意味着这些对象具备 IONetworkingFamily 的 C++ 方法。
- `Plugins/KernelEventMonitor/eventmon.c` 收到 KEV_DL_LINK_ON 或 OFF 后调用链路状态更新。`bootplib/interfaces.c` 按媒体类型、接口名称与角色认定无线基础设施接口。`IPConfiguration.bproj/ipconfigd.c` 中列表变化会重建接口缓存，单独的配置变化与链路变化走其他分支。系统若早于角色发布读取接口，需结合协议、配置读取及收发计数判断是否有时序问题。
- XNU `bsd/net/dlil.c` 的 dlil_handle_proto_attach 在挂接协议后设置 IFF_UP 并请求 SIOCSIFFLAGS。[AthIfnet](AthIfnet.c) 继续使用协议挂接与系统地址配置，不强制置位或写入预设 IP。成功处理协议描述符、启用接口、获得非链路本地 IPv4 地址及外网可达应分开验证。

## WPSS41 实机结果和未决的先后顺序

2026-12-22，实机的 configd 请求计数为 queries=1、interfaces=1、controllers=4。BSD 报告 up=1、running=1、inet=1、inet6=1、setflags=2。由此确认兼容匹配和两项协议挂接。最后一次查询有 53 次扫描和 958 条结果，未收到选网请求，链路尚未激活。

- `Plugins/KernelEventMonitor/ev_dlil.c` 的 `S_link_update_status` 请求 SIOCGIFXMEDIA。此内核 `bsd/net/if.c` 在派发给驱动前将该请求转换为 SIOCGIFMEDIA32 或 SIOCGIFMEDIA64。[接口实现](AthIfnet.c) 已处理两个入口。系统还会检查媒体数量、IFM_AVALID 和 IFM_ACTIVE。在 `IPConfiguration.bproj/dhcp.c` 的 `dhcp_check_link_with_status` 中，Wi-Fi 媒体状态无效或不活动时客户端会等待下一次链路通知。
- [控制器](AthController.c) 先运行 lx_start，再扫描，最后才发布两个 IOKit 服务。Scion 的 `lx_station_offer` 在 lx_start 内调用 [lx_os_net_attach](AthNet.c)，进而执行 ifnet_attach。XNU `bsd/net/dlil.c` 此时已经会派发 KEV_DL_IF_ATTACHED。若用户态在此期间枚举接口，`bootplib/interfaces.c` 的 `is_infra_wifi` 尚无法按名称查询到角色。IPConfiguration 的 `update_interface_list` 会在收到列表变化时重建缓存，单独的链路和配置变动走不同分支。尚未确认这次实机使用了哪个时点的结果。
- 关联后可结合 on、media、cfgcaps、cfgreads、registry.failed、failures 和 link 对照。未读取当前网络可能影响旧租约复用。仅凭 cfgreads=0 无法断言系统没尝试 DHCP。观察到 IPv4 也不能单独证明有外网访问。

## 2026-12-23 无线匹配通知和媒体查询

复用下方已有的 REA 记录和同版 wifid 的本地指令清单，未执行或修改系统程序。

- `0x100084b8c` 到 `0x100084ba0` 为无线角色订阅 `IOServiceMatched`，回调是 `0x10008771c`。紧随其后的 `IOServiceFirstMatch` 在 `0x100084be4` 注册，匹配的是 IOPMPowerSource。两处通知不能混用。参见下方 `ev_289ff4d1…`。
- `0x10008778c` 调用媒体检查，`0x100087790` 在返回零时跳至释放名称，略过 `0x1000a7d20`。检查函数 `0x1000a89cc` 要求 ioctl 成功且类型掩码为 0x80。接口尚未挂接时这一次回调不能完成发现。参见 `ev_e4df4cb5…` 和 `ev_e02e11e5…`。没有据此排除动态存储变化引起的其他发现路径。
- 本版 XNU 的 `IOService::doServiceMatch` 在每轮匹配结束时复制 Matched 通知，仅在尚无 FirstMatch 状态时复制 FirstMatch。参考源码 `IONetworkingFamily/IONetworkStack.cpp` 在 BSD 接入后再次注册服务。相同对象再次匹配可为 wifid 提供机会，无法重放 configd 的首次匹配。是否实际触发仍需设备证据。
- WPSS43 将 configd 的媒体查询总量、注册开始前的查询、媒体激活时的查询和已允许 GET 的失败数分开。一次提前的媒体查询不能单独证明 IPConfiguration 保存了错误角色。地址计数以本次关联为界，记录向驱动成功提交和向 BSD 成功交付的 DHCP、ARP 消息类别。不能由此确定空口确认、租约是否生效或外网是否可达。
- WPSS43 实机首次查询为 media=11、early=10，末次为 media=24、early=10。计数只区分进程，不能确定这十次调用分别来自 configd 的哪个插件。未选网。

### WPSS44 的实现和判读

- [AthNet](AthNet.c) 在 Scion 提供无线接口时只记录设备身份验证结果。首次被动扫描成功后，[控制器](AthController.c) 才建立 IOKit 服务。[AthRegistry](AthRegistry.cpp) 同步注册控制器和接口，检查两者的 Registered、Matched 和 Inactive 状态。随后才在发布阶段执行 ifnet_attach，允许受限的读取，SET 仍须等到服务可用。接入后对原接口异步再次注册。没有新增服务实例或重放 BSD 事件。
- `IOUserClient.cpp` 的 IOCopyPropertyCompatible 首先调用 `copyProperty(const char *)`。仅在 T733 接口重载此方法，完整返回父类的引用。读取 `IO80211InterfaceRole` 得到非空对象时按调用方分别统计 cfgrole 和 mgrrole。计数发生在序列化与 copyout 前，不计整张属性表的读取，也不能证明上层已缓存角色。权限、类型检查及 IOService 兼容路径沿用原逻辑。
- 预期在扫描、接口匹配和两种协议仍正常的同时，config.early 降至 0。观察 cfgrole 和 mgrrole 可进一步区分这两条读取路径。关联后须再检查媒体激活、链路事件、协议提交与地址结果。

### 首轮实机对照

同一平板与系统构建，两次均未选网。首轮扫描后的计数见 本地记录 与 本地记录。

| 指标 | WPSS43 | WPSS44 |
| --- | ---: | ---: |
| 首轮扫描信道 / 接入点 | 20 / 19 | 20 / 18 |
| configd 媒体查询 / 提前查询 | 11 / 10 | 13 / 0 |
| configd 成功读取能力 / 当前网络 | 0 / 0 | 2 / 0 |
| configd / wifid 单项角色读取 | 未计数 | 3 / 12 |
| configd 接口匹配 / 控制器匹配 | 1 / 3 | 1 / 5 |
| 接口 up / running / inet / inet6 | 1 / 1 / 1 / 1 | 1 / 1 / 1 / 1 |

WPSS44 上 configd 有两次请求分派失败，最近一次为 GET 1 返回 ENXIO。未关联时 [AthApple](AthApple.c) 无当前网络可返回。configd 的权限拒绝为 0。全局权限拒绝为 1，不能从汇总值确定发起进程。首次查询后已继续扫描，00:29:02 的 26 次 configd 媒体查询中提前查询仍为 0。现有证据支持修复发布顺序，未确认取得地址。

对照同版 IO80211 的本机指令。GET 1 在 `0x1dfd90bc4` 预留 32 字节，成功后在 `0x1dfd912c4` 读取请求结构偏移 24 的实际长度。GET 9 在 `0x1dfd90e70` 设为 6 字节。GET 2 在 `0x1dfd90be4` 设为 16 字节，认证信息分布在偏移 4、8、12。IPConfiguration 的 `0x30d44` 在 GET 1 失败时跳过 GET 9。驱动保留未关联时的失败语义，不返回扫描列表里的网络充当当前网络。

## 2026-12-23 核对链路通知和收发错误

- [无线接口](AthIfnet.c) 通过 `ifnet_event` 发送 `KEV_DL_LINK_ON` 和 `KEV_DL_LINK_OFF`。本版 XNU 的 `bsd/net/dlil.c` 按 `total_size - KEV_MSG_HEADER_SIZE` 取事件数据。驱动填入的两个 32 位字段和 `IFNAMSIZ` 名称与 `bsd/net/if_var.h` 中的 `struct net_event_data` 一致。对应版本 configd 源码的 `Plugins/KernelEventMonitor/eventmon.c` 在长度检查后拼接接口名和单元号，再请求链路状态。`bsd.on` 或 `bsd.off` 增加表示内核调用成功，用户态是否重新查询还要结合 `config.media` 和 `config.active` 判断。
- `dlil_attach_flowswitch_nexus` 对使用 `IFNET_INIT_LEGACY`、没有 `IFEF_TXSTART` 的接口跳过 flowswitch 自动挂接。该日志本身无法说明传统收发接口是否工作。协议挂接看 `bsd.inet` 和 `bsd.inet6`，接口启用看 `up` 和 `running`。
- WPSS39 的 本地记录 末次为 `link.errors=424`。[收发队列](AthNet.c) 当时在 `lx_transmit` 和 `t733_if_input` 返回非零时都增加这个数，无法追溯方向。后续版分开报告 `failures.transmit/txerr`、`input/rxerr` 和 BSD 入口的 `output/outerr`。WPSS45 的 `feedback` 另行统计无线完成回调，可能包含认证流量。计数范围与 BSD 交付不同。
- WPSS44 的九份完整快照均未选网，00:54:16 最后一次查询依然是提前 0 次、媒体查询 26 次。只读归档。

## 证据范围

实机 WPSS37 已观察到 wifid 和 configd 启动、wifid 请求扫描并读取结果。用户确认设置页能列网。以下证据编号对应静态分析，不能单独证明某条调用路径已在平板上执行。即使 cfgreads 非零也不能单独证明 DHCP 成功。

分析依据为本地 21H461 系统与框架。原始文件、反汇编和现场采集均不公开。
