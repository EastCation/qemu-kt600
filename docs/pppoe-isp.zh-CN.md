<!--
SPDX-License-Identifier: GPL-2.0-or-later
-->
# PPPoE 模拟 ISP（实验功能）

此后端让虚拟机内的 PPPoE 宽带连接拨入 QEMU，再通过宿主机的网络访问互联网。
需要编译时启用 libslirp，无需 TAP 网卡或真实运营商线路。

## 应用补丁

在 QEMU v11.2.0-rc3（`f210851c08`）源码中，先按主 README 应用
`qemu-kt600.patch` 和可选的 `qemu-voodoo3.patch`，再执行：

```text
git apply /path/to/patches/qemu-pppoe-isp.patch
```

也可以在应用 `qemu-fx5600-experimental.patch` 组合补丁后应用本补丁。
然后重新配置、编译 QEMU，确保启用 libslirp。现有发行包不含此功能。
此补丁还会在 QEMU 源码中加入本功能说明和协议测试脚本。

## 任意账号密码

在现有启动参数中，把 `-net user` 换成：

```text
-net nic,model=rtl8139 -net pppoe
```

如果已经通过 `-net nic` 配置网卡，只替换网络后端，不要重复添加网卡。
也可以使用：

```text
-netdev pppoe,id=isp -device rtl8139,netdev=isp
```

虚拟机内创建 PPPoE 宽带连接，账号密码随意填写；IP 和 DNS 选择自动获取。
认证方式选择 PAP（Windows 中通常称为“未加密的密码”）。不支持仅允许
CHAP、MS-CHAP 或 MS-CHAPv2 的客户端配置。

## 指定账号密码

```text
-net pppoe,username=test,password=123456
```

设置后只接受完全匹配的账号和密码，区分大小写。两项必须一起配置；都不配置时
接受任意账号密码。也可以使用 UTF-8 INI 配置文件，例如 `isp.ini`：

```ini
[pppoe]
username=test
password=123456
ac-name=QEMU ISP
service-name=
```

```text
-net pppoe,config=isp.ini
```

命令行上的同名参数覆盖文件值。`ac-name` 是接入集中器名称；`service-name`
为空时接受客户端的空服务名，非空时也接受客户端指定该服务名。
配置文件在后端创建时读取，修改后需要重新启动。凭据按明文保存。

## 范围

- 每个后端支持一个 PPPoE 会话，可断开后重新拨号。
- 支持 PPPoE 发现、LCP、PAP、IPCP 和 IPv4；MTU 为 1492。
- 虚拟机地址固定为 `10.0.2.15`，对端为 `10.0.2.2`，DNS 为 `10.0.2.3`。
- 网络访问能力和限制与 libslirp 用户网络一致；不支持 IPv6、PPP 压缩或多链路。
- 此后端暂不支持迁移或保存虚拟机快照。
- 此功能是该 fork 的实验实现；AI 生成内容不能作为 QEMU 上游贡献提交。

## 验证

无需启动虚拟机系统即可运行协议与转发测试：

```text
python tests/functional/pppoe-isp.py build/qemu-system-x86_64.exe -v
```

测试覆盖拨号、认证成功与失败、配置覆盖、重拨、协商重传和 TCP/UDP 转发。
转发测试使用本机监听服务，不依赖外网；运行时需能加载 QEMU 所需的 DLL。
