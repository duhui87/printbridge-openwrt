# OpenWrt relayd 无线中继部署（2.4G STA + 仅 5G AP）

本文记录在 ImmortalWrt 23.05.4（MT7621）上把路由器配置为“2.4G 客户端上行连接上游 ASUS，只在本机广播 5G AP”，并通过 `relayd` 让上游客户端和本机 5G 客户端都能发现、访问 PrintBridge 的配置与验证方法。

> 文档中的 Wi-Fi 密码、管理密码等敏感信息一律使用占位符；请勿把真实密钥提交到公开仓库。下面示例的本地 5G AP 为开放网络（便于保留管理入口），生产环境请按需添加加密并自行评估安全风险。

## 拓扑与地址规划

- 上游路由器（ASUS）：`192.168.0.1`，2.4G SSID `ASUS`，客户端网段 `192.168.0.0/24`。
- 本机路由器（ImmortalWrt / MT7621）：
  - `radio0`（2.4G）：作为 STA 连接上游 `ASUS`，接口 `phy0-sta0`，不广播 2.4G AP。
  - `radio1`（5G）：广播本地 AP `ImmortalWrt`，接口 `phy1-ap0`，桥接到 `br-lan`；不配置 2.4G AP。
  - `lan`：`br-lan`（端口 `lan1`、`lan2`），静态地址 `192.168.1.1/24`。
  - `wwan`：静态地址 `192.168.0.2/24`，网关和 DNS 为 `192.168.0.1`。
  - `stabridge`：`proto relay`，`network 'lan wwan'`，`ipaddr '192.168.0.2'`。由 netifd 启动 `relayd`，本机实际进程参数为：
    ```text
    /usr/sbin/relayd -I br-lan -I phy0-sta0 -L 192.168.0.2 -B -D
    ```
    该方式不需要额外的 `/etc/config/relayd` 配置文件。
- PrintBridge 监听：
  - Web/API：`192.168.0.2:8080`（本机管理也可用 `192.168.1.1:8080`）
  - IPP：`192.168.0.2:631/ipp/print`
  - mDNS：UDP `5353`，`relayd 多接口模式` 下在 `br-lan` 和 `phy0-sta0` 同时加入组播组，A 记录对外公告 `192.168.0.2`，SRV 端口 `631`。

## 配置步骤

> 修改网络配置可能导致 SSH 断开。请先备份 `/etc/config/`，并准备串口/本地回滚手段；也可在操作前布置可自动恢复原配置的定时脚本。

### 1. `/etc/config/network`

删除或停用原 `wan` / `wan6` 配置，保留 `lan` 并将 `wwan` 与 `stabridge` 配置为中继：

```uci
config interface 'loopback'
	option device 'lo'
	option proto 'static'
	option ipaddr '127.0.0.1'
	option netmask '255.0.0.0'

config globals 'globals'
	option ula_prefix 'fda0:4095:e12e::/48'
	option packet_steering '1'

config device
	option name 'br-lan'
	option type 'bridge'
	list ports 'lan1'
	list ports 'lan2'

config interface 'lan'
	option device 'br-lan'
	option proto 'static'
	option ipaddr '192.168.1.1'
	option netmask '255.255.255.0'
	option ip6assign '60'

config interface 'wwan'
	option proto 'static'
	option ipaddr '192.168.0.2'
	option netmask '255.255.255.0'
	option gateway '192.168.0.1'
	option dns '192.168.0.1'

config interface 'stabridge'
	option proto 'relay'
	option network 'lan wwan'
	option ipaddr '192.168.0.2'
```

### 2. `/etc/config/wireless`

`radio0` 只运行 STA 上行，不创建 AP；`radio1` 只创建本地 5G AP。`key` 必须替换为真实上游 Wi-Fi 密码，切勿提交到仓库。

```uci
config wifi-device 'radio0'
	option type 'mac80211'
	option path '1e140000.pcie/pci0000:00/0000:00:00.0/0000:01:00.0'
	option channel '1'
	option band '2g'
	option htmode 'HT20'
	option country 'CN'
	option disabled '0'

config wifi-device 'radio1'
	option type 'mac80211'
	option path '1e140000.pcie/pci0000:00/0000:00:01.0/0000:02:00.0'
	option channel '36'
	option band '5g'
	option htmode 'VHT80'
	option country 'CN'
	option disabled '0'

config wifi-iface 'default_radio1'
	option device 'radio1'
	option network 'lan'
	option mode 'ap'
	option ssid 'ImmortalWrt'
	option encryption 'none'

config wifi-iface 'wwan_sta'
	option device 'radio0'
	option network 'wwan'
	option mode 'sta'
	option ssid 'ASUS'
	option encryption 'psk2'
	option key '<UPSTREAM_WIFI_PSK>'
```

如需给本地 5G AP 启用加密，可把 `default_radio1` 改为 `encryption 'psk2'` 并添加 `key '<LOCAL_AP_PSK>'`；修改后需同步更新客户端连接信息，避免失去管理入口。

### 3. `/etc/config/firewall` 与 `/etc/config/dhcp`

- 防火墙 `lan` 区域网络包含 `lan wwan stabridge`，至少允许 `input`（管理、Web、IPP、mDNS）和 `forward`；不要将 `8080`/`631` 暴露到 WAN。
- `lan` 的 DHCPv4 / DHCPv6 / RA / NDP 全部关闭并 `ignore '1'`，由上游 ASUS 负责给中继两侧客户端分配地址；`relayd` 负责二层/广播中继。
- 参考配置：

```uci
# /etc/config/firewall（节选）
config zone
	option name 'lan'
	list network 'lan'
	list network 'wwan'
	list network 'stabridge'
	option input 'ACCEPT'
	option output 'ACCEPT'
	option forward 'ACCEPT'
```

```uci
# /etc/config/dhcp（节选）
config dhcp 'lan'
	option interface 'lan'
	option ignore '1'
	option dhcpv4 'disabled'
	option dhcpv6 'disabled'
	option ra 'disabled'
	option ndp 'disabled'
```

如果保留 `wan`/`wan6` 配置块，确保没有活动物理接口或子接口绑定，避免与 `wwan` 冲突。

### 4. SSH 管理

`/etc/config/dropbear` 保留 `PasswordAuth 'on'`、`RootPasswordAuth 'on'`、端口 `22`，并且不设置 `Interface` 限制，使上游侧（`192.168.0.2`）和本机侧都能管理路由器。请使用强管理密码，不要把密码写入文档或仓库。

### 5. 应用配置

```sh
/etc/init.d/network restart
wifi reload
/etc/init.d/firewall restart
/etc/init.d/dropbear restart
```

确认 PrintBridge 配置文件 `/etc/printbridge/printbridge.conf` 中至少包含：

```ini
http_port=8080
ipp_port=631
mdns=1
pin=<YOUR_PRINT_KEY>
hostname=printbridge
instance=PrintBridge USB Printer
```

改完 PIN 后重启 `/etc/init.d/printbridge restart`。

## 验证

### 路由器侧

```sh
ps w | grep '[r]elayd'
# 期望看到: /usr/sbin/relayd -I br-lan -I phy0-sta0 -L 192.168.0.2 -B -D

ip -4 addr show br-lan
ip -4 addr show phy0-sta0
# br-lan: 192.168.1.1/24
# phy0-sta0: 192.168.0.2/24

iw dev
# 2.4G 仅 STA 连接上游 ASUS；5G 有本地 AP，且不广播 2.4G AP

netstat -lntup | grep -E ':(631|8080)([[:space:]]|$)'
# 631/tcp 与 8080/tcp 均在监听

logread | grep -E 'mDNS|printbridge'
```

正常日志应包含类似内容：

```text
mDNS 在接口 br-lan（192.168.1.1）加入组播组
mDNS 在接口 phy0-sta0（192.168.0.2）加入组播组
mDNS 已发布 PrintBridge USB Printer._ipp._tcp.local 端口 631（192.168.0.2，接口 phy0-sta0，relayd 多接口模式）
```

注意：`mDNS` 的原始 `AF_PACKET` 组播发送需要 root 权限；procd 默认以 root 启动服务。非 root 运行时会退回普通 UDP 组播，在 `relayd` 场景下可能无法跨接口送达。`mdns=0` 或已有 avahi/umdns 占用 `5353/udp` 时，请关闭内置 mDNS 或改用其他 mDNS 服务。

### 客户端侧

- 上游 ASUS 客户端（`192.168.0.0/24`）：
  ```sh
  avahi-browse -rt _ipp._tcp    # 或使用支持 mDNS 的系统/工具
  curl -I http://192.168.0.2:8080/
  ```
  期望发现 `PrintBridge USB Printer._ipp._tcp.local`，A 记录为 `192.168.0.2`，SRV 端口 `631`，浏览器打开 `http://192.168.0.2:8080/` 返回 `200`。
- 本机 5G AP 客户端：连接 `ImmortalWrt` 后同样应发现 A 记录 `192.168.0.2`、SRV 端口 `631`，并可访问 `http://192.168.0.2:8080/` 与 `ipp://192.168.0.2:631/ipp/print`。
- 传统单播 mDNS 查询（源端口不是 5353）应收到来自 `192.168.0.2:5353` 的单播应答，并回显查询 ID 和问题。
- Windows 若同时安装了 WSL/Hyper-V，未绑定接口的组播查询可能被系统路由到 WSL 虚拟网卡而收不到应答；请将测试套接字绑定到当前 WLAN 接口的 IPv4 地址，或直接用同一局域网内的其他工具验证。

### 故障排查

- 日志只有 `br-lan` 没有 `phy0-sta0`：确认 2.4G STA 已连接上游、`phy0-sta0` 存在且有 IPv4 地址；`relayd -I` 参数应包含该接口。
- 日志显示 `原始套接字创建失败`：确认进程以 root 运行，且内核允许 `AF_PACKET`（procd 默认 root 正常不会出现）。
- 没看到 `relayd 多接口模式`：确认 `/etc/config/network` 中存在 `proto 'relay'` 的 `stabridge`，且 `ps w | grep relayd` 能看到运行参数。
- 客户端能访问 Web 但不能发现：确认防火墙允许 `5353/udp` 输入，路由器上不存在其他进程占用 `5353/udp`，并检查客户端 mDNS 缓存/接口选择。
- 需要回滚时恢复备份的 `/etc/config/network`、`/etc/config/wireless`、`/etc/config/firewall`、`/etc/config/dhcp` 后重启网络与无线。

## 与 PrintBridge mDNS 的关系

代码位置：`src/mdns.c`。运行时自动识别 `relayd`：

1. 没有 `relayd`：保持单接口模式，使用主局域网接口（如 `br-lan`）加入组播组并发送应答。
2. 存在 `relayd`：扫描其 `-I` 参数得到中继接口列表，逐个加入组播组；A 记录取默认路由接口地址（如 `192.168.0.2`），响应通过各接口的原始以太网帧发送，源 IP 使用该公告地址，保证中继两侧看到一致的 IPP 地址。
3. 传统单播查询和 QU 位查询通过普通 UDP 单播应答；普通组播查询按收到查询的接口回发组播响应。

对应变更记录见 [CHANGELOG.md](../CHANGELOG.md) 的 `v2.4.2-r4` 与 `v2.4.2-r5` 小节。
