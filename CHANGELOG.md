# 更新日志

本文件记录 PrintBridge OpenWrt 移植版的功能更新、缺陷修复、文档与构建流程变更。

发布工作流（`.github/workflows/build.yml` 的 `release` Job）在创建 GitHub Release 时，会从本文件提取与当前 `PKG_VERSION` / `PKG_RELEASE` 匹配的 `## v<版本>-r<发布号>` 小节，并自动放在 Release 说明最前面。因此每次修改代码、配置示例、文档或工作流后，都应同步更新对应小节和 `README.md` / `docs/`；如果缺少匹配小节，工作流会退回只显示通用构建与安装说明。

## v2.4.2-r6

- **微信内置浏览器打开引导**：网页检测到微信 UA（`MicroMessenger`）时，在页面顶部显示可关闭的提示条，说明微信内置浏览器可能无法正常打印，并按平台提示从右上角 `···` 菜单手动选择“用其它应用打开”（Android）或“在 Safari 中打开”（iOS）等外部浏览器。网页无法强制微信跳转外部浏览器，本地 IP 也无法使用微信 JS-SDK。
- **复制链接回退**：提示条提供包含当前地址与 `#k=` 访问码的完整链接只读输入框（在原有 hash 清理逻辑之前捕获 `location.href`），以及“复制链接”按钮；优先使用安全上下文 Clipboard API，HTTP 局域网下自动回退到选中输入框 + `document.execCommand('copy')`，失败时提示手动全选复制。链接含访问码时显示“请勿转发”提醒。
- **二维码区域提示**：在二维码说明中补充微信内打开时从右上角菜单选择“用其它应用打开”或“在浏览器打开”的引导。
- 更新 `tests/check_web.cjs` 校验微信提示 DOM、关键文案、复制回退逻辑以及 `location.href` 捕获顺序；`README.md` 增加使用说明并更新版本引用；`openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `6`。

## v2.4.2-r5

- 新增 `CHANGELOG.md` 作为项目更新记录，约定每次功能、修复、文档和发布流程变更都写入对应版本小节。
- 新增 `docs/openwrt-repeater-relayd.md`，记录 ImmortalWrt 23.05 / mt7621 上“2.4G STA 上行 + 仅 5G AP 广播 + `relayd` 透明中继 + PrintBridge mDNS”的配置架构、脱敏配置示例、验证方法与故障排查。文档中的 Wi-Fi 密码使用占位符，不包含实际密钥。
- `.github/workflows/build.yml` 的 `release` Job 新增更新日志提取步骤：按 `## v<PKG_VERSION>-r<PKG_RELEASE>` 从 `CHANGELOG.md` 读取当前版本说明，放在自动生成的构建、软件包和安装说明之前；未找到匹配小节时保留原有通用说明。
- `README.md` 增加更新日志和 repeater 部署文档入口，并更新版本与 Release Tag 引用至 `2.4.2-r5`。
- `openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `5`。
- 本版本功能代码与 `v2.4.2-r4` 相同，仅包含文档、发布说明自动化和版本号更新。

## v2.4.2-r4

- 内置 mDNS 增加 `relayd` 多接口模式，用于 2.4G STA 上行、5G AP 广播的无线中继路由器：
  - 每 3 秒扫描 `/proc/<pid>/cmdline` 识别 `relayd` 进程及其 `-I` 中继接口（例如 `br-lan`、`phy0-sta0`），并动态维护可用的中继接口列表。
  - 在每个可用接口分别加入 `224.0.0.251:5353` 组播组，检测到接口/地址变化时重新同步并立即发送 3 次公告，之后每 60 秒公告。
  - mDNS 的 A 记录使用默认路由接口（上游中继接口）地址，例如 `192.168.0.2`，使本机 5G AP 客户端和上游路由器客户端都能通过同一地址访问 IPP 服务（端口 `631`）。
  - 新增原始 `AF_PACKET` 以太网组播发送：按目标接口的 MAC 构造 `01:00:5e:00:00:fb` 组播帧，源 IP 使用对外公告地址，TTL 为 255，源/目的端口均为 5353，并计算正确的 IPv4 与 UDP 校验和（计算 UDP 校验和前先清零校验和字段）。此前在 `relayd` 策略路由下，普通 UDP 组播即使指定出口也可能只在本机回环而不能从桥接/无线接口发出。
  - 原始套接字不可用或非 root 运行时，自动退回普通 UDP 组播发送；没有检测到 `relayd` 时维持单接口模式（`br-lan`）。
  - 单播应答继续使用普通 UDP 套接字并带公告地址作为源地址，兼容传统单播 mDNS 查询（源端口不是 5353 时单播返回响应并回显事务 ID 和问题）；普通组播响应按接收接口回发。
- 在 ImmortalWrt 23.05.4 / mt7621 路由器上完成 `relayd` 中继场景实测：日志显示同时在 `br-lan (192.168.1.1)` 与 `phy0-sta0 (192.168.0.2)` 加入组播组并发布 `PrintBridge USB Printer._ipp._tcp.local` 端口 `631`，模式为 `relayd 多接口模式`。Windows 客户端分别连接本机 5G AP 和上游 ASUS 后，均收到源 `192.168.0.2:5353` 的组播与传统单播应答，A 记录为 `192.168.0.2`，SRV 端口为 `631`。
- `openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `4`，`README.md` 同步说明多接口 mDNS、原始套接字与权限限制。

## v2.4.2-r3

- 修复路由器场景下 mDNS 组播应答被默认路由从 WAN 发出的问题：将 mDNS 套接字组播出口固定到主局域网接口（通过 `IP_MULTICAST_IF` 与 `SO_BINDTODEVICE`），按接口加入组播组，并关闭 `IP_MULTICAST_ALL` 避免收到无关接口的组播流量。
- 完善 mDNS 应答行为：按查询类型精确返回 PTR / SRV / TXT / A，支持 `_services._dns-sd._udp.local` 服务枚举；唯一记录设置 cache-flush 位；服务发现查询附带 SRV/TXT/A 附加记录；支持 legacy 单播查询与 QU 位单播应答；启动后连续发送 3 次公告。
- 修复 UUID 生成时读取 `/sys/class/net/<接口>/address` 的问题：sysfs 伪文件报告 `st_size=4096`，改用直接 `read()`，使基于 LAN MAC 的 UUID 稳定正确。
- `openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `3`，`README.md` 更新安装验证记录与 mDNS 说明。

## v2.4.2-r2

- 新增 GitHub Actions `release` Job：仅当 `push` 或手动 `workflow_dispatch` 到 `main` 且 `host`、`openwrt` 两个 Job 成功后运行，下载 OpenWrt 构建产物、校验 `SHA256SUMS`、重新打包 `.tar.gz`，并通过 `gh release create` 自动发布 GitHub Release 及附件。
- Release Tag 采用 `v<PKG_VERSION>-r<PKG_RELEASE>-<run_number>` 格式，附件包含 `printbridge_*.ipk`、`luci-app-printbridge_*_all.ipk`、`SHA256SUMS` 和 `printbridge-openwrt-24.10.8-mipsel_24kc.tar.gz`；`pull_request` 只编译不发布。
- `README.md` 增加三 Job 工作流、Release 附件格式与仓库 Actions 写权限说明。
