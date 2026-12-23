# SM-T733 无线驱动

当前版本由 [radio_versions.py](radio_versions.py) 中的 `CURRENT` 指定。主线只为当前版本准备一个内核。未完成新版构建和实机验收。安装前需要自备外部输入和设备配对资料。

* [构建入口](../../../scripts/build-wpss.sh) 和 [板级装配](radio_build.py) 负责生成配置、编译模块和核对预链接。
* [ath11k](build-ath11k.py) 和 [桥接层](build-bridge.py) 使用外部源码。保留各自的许可，禁止提交固件和生成的目标文件。
* [单内核封装](mainline.py) 从本次构建读取输入，核对补丁顺序、组件、返回密钥与本机 WLAN 设备树。配对后的镜像只能在本机使用。
* [无线发现](DISCOVERY-21H461.zh.md)、[UFS 诊断](UFS-SNAPSHOT.zh.md) 和 [驱动记录](../../../docs/DRIVERS.md) 说明实现和实测范围。历史记录中的命令不适用于当前版本。

请按 [WPSS 指南](../../../docs/WPSS.md) 区分构建、配对和实机授权。
