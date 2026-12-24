# PrintBridge OpenWrt / Linux 移植版

将 ESP32-S3 上的 PrintBridge（HP LaserJet 1018 / 1020 / 1022 的 USB 转网络打印桥）移植到带 USB Host 的 OpenWrt 路由器（例如 MT7621）。复用原项目的 PWG Raster / URF → ZjStream 编码核心、HP 驱动校验表和浏览器打印界面，用 POSIX 线程/套接字与 Linux usbfs 替换 ESP-IDF、FreeRTOS、Wi-Fi 配网，并移除原固件 OTA 升级通道。

原始 `ESP32-PrintBridge-main/` 目录保持未修改。本目录 `openwrt-port/` 为独立可构建的移植版。

版本更新记录与 GitHub Release 说明来源见 [CHANGELOG.md](CHANGELOG.md)；`relayd` 无线中继（2.4G STA 上行 + 仅 5G AP）部署与验证见 [docs/openwrt-repeater-relayd.md](docs/openwrt-repeater-relayd.md)。

## 功能

- **USB 打印（HP LaserJet 1018 / 1020 / 1022）**：直接通过 `/dev/bus/usb` usbfs ioctl 访问打印机，不依赖 libusb。自动检测 VID/PID，读取 IEEE 1284 设备标识，处理 USB 拔出/重连。
- **HP 1018 / 1020 启动固件上传**：检测到打印机未运行（无 FWVER）时，将已校验的官方固件通过 Bulk OUT 发送给打印机，然后轮询重新枚举与 FWVER（约 42 秒，最长等待 60 秒）。HP 1022 无需上传。
- **官方驱动获取与严格校验**：不捆绑任何 HP 固件。后端从 `core/drivers/registry.h` 中记录的 OpenPrinting 官方镜像下载 `.plugin` 压缩包，用 `tinf` 解压并提取目标固件，按型号核对**精确长度 + SHA-256** 后才原子写入固件目录。支持取消、替换和失败重试（每 4 秒重试，最多 3 次）。
- **浏览器手动导入驱动**：无需配网热点即可在网页选择本地官方 `.plugin` 插件包，由浏览器端解包后上传固件，路由器再次校验长度与 SHA-256 后保存。
- **IPP 无驱动打印**：TCP `631`（默认）`/ipp/print`，支持 Get-Printer-Attributes、Validate-Job、Print-Job、Create-Job、Send-Document、Cancel-Job、Get-Job-Attributes 等，将 URF / PWG Raster 转为 ZjStream 送 USB 队列。
- **网页打印与管理**：TCP `8080`（默认）提供现有浏览器页面，支持浏览器直接准备页面并提交到 USB 队列、查看状态/诊断/计时/下载进度；页面复用原项目的 PDF.js、编码器和二维码资源。文件选择器兼容微信内置浏览器：不限制 `accept`，可直接选择微信/手机中的 JPG / PNG / PDF，选择后按扩展名与 MIME 校验。多页 PDF 或多张图片支持“全部 / 清空”快捷选择及点击页码选择要批量打印的页面（替代原自由文本范围输入与奇偶页预设），并提供“手动双面打印”分步助手：自动拆分正反面、奇数页时补空白反面、展示翻面图示与步骤，反面默认旋转 180° 校正（可取消）。页面底部“支持作者”按钮、赞赏弹窗及 `/bingo-wechat.jpg` 资源接口已移除。
- **mDNS 发布**：内置最小 UDP 5353 mDNS 应答器，发布 `_ipp._tcp.local`、`_universal._sub._ipp._tcp.local`、`_print._sub._ipp._tcp.local` 及 SRV/TXT/A 记录，不依赖 avahi/umdns。自动识别 `relayd` 中继（解析 `-I` 接口）并在每个可用接口加入组播组、按接口发送应答，A 记录使用默认路由接口（上游）地址；支持本机 5G AP 客户端与上游 ASUS 客户端同时发现。需要 root（OpenWrt procd 默认）以使用原始套接字发送组播，非 root 时退回普通组播发送。可通过配置关闭。完整配置与验证步骤见 [docs/openwrt-repeater-relayd.md](docs/openwrt-repeater-relayd.md)。
- **局域网鉴权**：网页与 JSON API 请求携带 `X-Print-Key`（默认 `12345678`，可在配置中修改）。所有 POST API 无正确 key 返回 403。
- **OpenWrt 集成**：procd 服务脚本、默认配置、软件包 Makefile、许可证安装，以及 sysupgrade 时保留已下载固件的 `keep.d` 条目。另提供 `luci-app-printbridge`，在 LuCI 的“服务”菜单中增加“PrintBridge 打印”入口并跳转到 8080 网页。
- **OpenWrt 一键安装脚本**：`install.sh` 在路由器上自动查询最新 GitHub Release、按 `DISTRIB_ARCH` 选择安装包、核对 `SHA256SUMS`、通过 `opkg`/`apk` 安装主程序与可选的 LuCI 菜单包，并启用、启动服务。

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `src/main.c` | 守护进程入口、命令行参数、配置加载、服务启动与信号处理 |
| `src/config.c/h` | 默认配置与 `key=value` 配置文件解析 |
| `src/pb_common.c/h`、`src/sha256.c/h` | 日志、字符串缓冲、JSON 转义、原子写文件、主 IP 查询、内置 SHA-256 |
| `src/usb.c/h` | Linux usbfs 枚举、接口申请、控制传输、Bulk OUT |
| `src/printer.c/h` | 单页 USB 队列、打印机状态机、启动固件上传、mock 输出 |
| `src/storage.c/h` | 固件存储、精确长度与 SHA-256 校验、原子落盘 |
| `src/driver.c/h` | 后台官方驱动下载、解压、重试、取消与状态报告 |
| `src/ipp_server.c/h` | IPP 协议解析/应答、URF/PWG -> 核心编码 -> USB 队列 |
| `src/http_server.c/h` | 网页静态资源、鉴权、`/state` 及所有表单/JSON API |
| `src/mdns.c/h` | 内置 mDNS 应答与周期公告 |
| `core/` | 从上游复用的编码核心：`raster.c`、`jbig_ar.*`、`identity.h`、`drivers/registry.h`、`drivers/known.h`、`tinf/` |
| `web-src/` | 上游浏览器资源与内联脚本（二维码、编码器、PDF.js、插件解包、界面） |
| `web/build_web.py` | 生成 `web/index.html` 及静态资源；为 OpenWrt 隐藏 Wi-Fi 配网区块并改造状态页 |
| `web/` | 生成后的可部署网页资源 |
| `tests/` | 主机测试：SHA-256 向量、PWG 编码黄金文件、mock HTTP/IPP 端到端测试、一键安装脚本静态检查 |
| `install.sh` | OpenWrt / ImmortalWrt 一键安装与升级脚本（自动选择架构、校验 SHA-256、安装主程序及可选 LuCI 菜单） |
| `CHANGELOG.md` | 更新日志；GitHub Release 自动提取当前版本小节作为发布说明 |
| `docs/openwrt-repeater-relayd.md` | `relayd` 2.4G STA 上行 + 仅 5G AP 中继配置、mDNS 验证与排查 |
| `openwrt/package/printbridge/` | OpenWrt 软件包 `Makefile`、`files/printbridge.init`、`files/printbridge.conf` |
| `openwrt/package/luci-app-printbridge/` | 可选的 LuCI 菜单入口：在“服务”下增加“PrintBridge 打印”并跳转到 8080 网页 |
| `.github/workflows/build.yml` | 当 `openwrt-port/` 本身作为仓库根目录时使用的 GitHub Actions 工作流 |
| `LICENSE`、`NOTICE.md`、`licenses/` | 原项目许可、来源声明与全部第三方许可证 |

## 主机编译与测试

要求：Linux、C 编译器（`gcc`/`clang`）、GNU make、Python 3。交叉编译到 OpenWrt 时由 SDK 提供工具链。

```sh
cd openwrt-port
make                 # 生成 ./printbridge，并运行 web/build_web.py 重建 web/
sh tests/run.sh      # SHA-256 向量 + 黄金编码文件 + mock HTTP/IPP 端到端测试
```

`make` 使用 `-O2 -Wall -Wextra -Werror -pthread`。`web/index.html` 已随目录提供；仅修改 `web-src/` 后才需要重建。测试中的 mock 模式不会访问真实 USB 或打印机。

主机模拟运行示例：

```sh
./printbridge --mock --no-mdns --http-port 18080 --ipp-port 18631 \
  --pin 12345678 --web-root "$PWD/web" --fw-dir /tmp/pb-fw
```

使用 mock 时，提交的页面会写入 `mock_dir`（默认 `/tmp`）下的 `printbridge-mock-page-N.zjs`，便于验证。

## OpenWrt 安装

### 1. 一键安装（推荐）

在已联网的 OpenWrt / ImmortalWrt 路由器上以 root 执行，脚本会自动查询最新 GitHub Release、按 `/etc/openwrt_release` 的 `DISTRIB_ARCH` 选择主程序包、下载并核对 `SHA256SUMS`、通过 `opkg`（或新版 `apk`）安装主程序，并在检测到 LuCI 时安装 LuCI 菜单入口，最后启用并启动服务：

```sh
wget -O /tmp/printbridge-install.sh https://raw.githubusercontent.com/duhui87/printbridge-openwrt/main/install.sh
sh /tmp/printbridge-install.sh
```

若路由器暂时没有可用的 HTTPS 下载工具，也可先在电脑上取得 `install.sh` 再通过 `scp` 上传执行：

```sh
scp install.sh root@192.168.0.2:/tmp/
ssh root@192.168.0.2 'sh /tmp/printbridge-install.sh'
```

常用选项：

```sh
sh install.sh --tag v2.4.2-r14-16  # 安装指定 Release（默认最新）
sh install.sh --no-luci            # 不安装 LuCI 菜单入口
sh install.sh --with-luci          # 必须安装 LuCI 菜单入口（缺少包时失败）
```

说明：

- 仅支持 OpenWrt / ImmortalWrt，需 root 运行；脚本只下载 Release 中与当前架构及包管理器匹配的 `.ipk` / `.apk`（当前 CI 默认发布 `mipsel_24kc` `.ipk`），找不到匹配包时会明确报错而不安装不兼容文件。
- 缺少下载工具时会尝试通过软件源安装 `ca-bundle`、`uclient-fetch`、`libustream-mbedtls`（或 `curl` / `wget-ssl`）；安装前会执行 `opkg update` / `apk update` 以解析 `kmod-usb-core` 等依赖。
- 需能访问 GitHub Releases 与路由器软件源；若路由器无法直连 `github.com` 但可访问 `api.github.com` 与 `release-assets.githubusercontent.com`，脚本会自动回退为通过 GitHub API 附件端点（`Accept: application/octet-stream`）并使用 `curl --http1.1` 下载（缺少 `curl` 时会尝试通过软件源安装 `ca-bundle curl`）。下载内容必须与 `SHA256SUMS` 一致才会安装。已有 `/etc/printbridge/printbridge.conf` 按 opkg conffile 规则保留（新包默认配置会存为 `.conf-opkg`）；如仍为默认 PIN 脚本会提示修改。
- 安装完成后自动启用 `printbridge` 服务并打印网页 / IPP 访问地址；不要把 `8080`/`631` 暴露到 WAN。

### 2. 路由器依赖

在目标 OpenWrt 上至少需要 USB Host 内核支持：

```sh
opkg update
opkg install kmod-usb-core
# 根据路由器 USB 控制器安装对应项（MT7621 常见需要 kmod-usb3，部分板子还需 kmod-usb2）
opkg install kmod-usb3 kmod-usb2
```

若需要**一键自动下载官方驱动**（HTTPS），还需可用的下载工具和 TLS/CA 支持，任选其一：

```sh
opkg install ca-bundle uclient-fetch libustream-mbedtls
# 或
opkg install ca-bundle curl
# 或
opkg install ca-bundle wget-ssl
```

程序会按顺序检查 `/usr/bin/curl`、`/usr/bin/wget`、`/bin/uclient-fetch`（或 `/usr/bin/uclient-fetch`），通过 `fork/execv` 直接调用，不经过 shell。缺少可用工具或 HTTPS 支持时，网页手动导入官方 `.plugin` 仍可使用。

建议**不要安装 `kmod-usb-printer`（usblp）**。如果它已经占用打印机，PrintBridge 会尝试 `USBDEVFS_DISCONNECT_CLAIM` 接管接口；若仍报申请接口失败，请移除/不加载 usblp，并确认 USB 口工作在 Host 模式。

### 3. 用 OpenWrt 源码树或 SDK 编译软件包

将软件包目录链接到 OpenWrt 源码树或 SDK 的 `package/` 目录下（`Makefile` 会自动解析软链接定位本移植目录）：

```sh
ln -sfn /path/to/ESP32-PrintBridge/openwrt-port/openwrt/package/printbridge \
  /path/to/openwrt/package/printbridge

cd /path/to/openwrt
make menuconfig
# Utilities -> printbridge
make package/printbridge/compile V=s
```

如果复制了软件包目录而不是软链接，需显式指定移植目录：

```sh
PB_SRC_DIR=/path/to/ESP32-PrintBridge/openwrt-port \
  make package/printbridge/compile V=s
```

编译产物位于 `bin/packages/.../printbridge_*.ipk` 和 `luci-app-printbridge_*_all.ipk`（或 apk，视 OpenWrt 版本而定）。编译 LuCI 菜单包时同时编译 `luci-app-printbridge`：

```sh
make package/printbridge/compile package/luci-app-printbridge/compile V=s
```

将 `.ipk` 上传到路由器后安装主程序；如需 LuCI 菜单入口再安装 `luci-app-printbridge`：

```sh
opkg install /tmp/printbridge_*.ipk
opkg install /tmp/luci-app-printbridge_*_all.ipk
/etc/init.d/rpcd restart
/etc/init.d/printbridge enable
/etc/init.d/printbridge start
```

安装 `luci-app-printbridge` 后，在 LuCI 管理页面左侧 **服务 → PrintBridge 打印** 可直接跳转到 `http://<路由器IP>:8080/`。

软件包安装位置：

- 可执行文件：`/usr/sbin/printbridge`
- 启动脚本：`/etc/init.d/printbridge`
- 配置文件：`/etc/printbridge/printbridge.conf`
- 运行时固件：`/etc/printbridge/fw/firmware.bin`
- 网页与资源：`/usr/share/printbridge/web/`
- 许可文件：`/usr/share/printbridge/LICENSE`、`NOTICE.md`、`licenses/`
- sysupgrade 保留条目：`/lib/upgrade/keep.d/printbridge`（保留 `/etc/printbridge/fw`）

> 已使用本机下载的 OpenWrt **24.10.8** `ramips/mt7621` SDK 实际完成交叉编译验证，生成 `printbridge_2.4.2-r4_mipsel_24kc.ipk`（约 632 KB），可执行文件为 `ELF32 little endian MIPS R3000`；并已在 ImmortalWrt 23.05 / mt7621 路由器上安装验证服务与 mDNS 应答（含 2.4G STA 中继 + 5G AP 的 relayd 场景：上游 ASUS 客户端与本机 5G 客户端均可通过组播/传统单播查询发现），真实 HP 打印机出纸仍待硬件实测。`v2.4.2-r5` 功能代码与 r4 相同，仅新增更新日志、中继部署文档、Release 说明自动化和版本号；`v2.4.2-r6` 曾误加微信内置浏览器打开引导并已撤回；`v2.4.2-r7` 改为兼容微信内置浏览器的文件选择（移除 `accept` 限制、支持选择微信/手机中的文件、按扩展名/MIME 校验并适配 Android 微信单文件选择）；`v2.4.2-r8` 删除网页端固件 OTA 升级区块、`diagnostics.ota` 与 `/ota_online`、`/update` 接口（请求返回 404），固件升级仅通过 OpenWrt sysupgrade / LuCI 进行；`v2.4.2-r9` 新增 OpenWrt 一键安装脚本 `install.sh`（自动匹配最新 Release 架构包并校验 SHA-256 后安装/升级主程序与可选 LuCI 菜单）；`v2.4.2-r10` 为 `install.sh` 增加 `github.com` 直连受限时经 GitHub API 附件端点 + `curl --http1.1` 的自动回退并在 ImmortalWrt 23.05.4 / mt7621 实机完成一键安装验证；`v2.4.2-r11` 移除网页自由文本范围输入，改为“全部 / 奇数页 / 偶数页 / 清空”预设与可点击页码批量选择；`v2.4.2-r12` 新增“手动双面打印”分步助手（自动拆分正反面并倒序打印反面、奇数页自动补空白反面保证纸序对齐、翻面图示与步骤、可选反面 180° 旋转选项）；`v2.4.2-r13` 根据 HP LaserJet 1020 实机翻面结果，将反面旋转 180° 校正改为默认开启（可取消）；`v2.4.2-r14` 删除“奇数页 / 偶数页”预设按钮及页面底部“支持作者”按钮、赞赏弹窗和赞赏码资源接口，以上版本均由 GitHub Actions 自动构建并发布。

### 4. GitHub Actions 自动编译（可选）

仓库提供基于官方 OpenWrt SDK 的自动化工作流，无需第三方 Action 或预编译工具链：

- 若**父目录（同时包含 `ESP32-PrintBridge-main/` 与 `openwrt-port/`）是 Git 仓库根目录**：使用 `.github/workflows/openwrt-port.yml`（位于 `ESP32-PrintBridge/.github/workflows/`）。
- 若**仅将 `openwrt-port/` 作为 Git 仓库根目录**：使用 `openwrt-port/.github/workflows/build.yml`。

GitHub 只会运行仓库根目录下的 `.github/workflows/`，请根据实际推送的仓库根目录保留对应文件（另一个可删除，或作为未启用副本保留）。

触发方式：`push`、`pull_request`，以及手动 `workflow_dispatch`。手动触发时可填写 `openwrt_version`（默认 `24.10.8`，仅允许数字和点），工作流会从 `https://downloads.openwrt.org/releases/<版本>/targets/ramips/mt7621/` 自动发现 x86_64 SDK，并用官方 `sha256sums` 校验后解压。

工作流包含三个 Job：

1. **host**：主机编译并运行 `tests/run.sh` 与 `node tests/check_web.cjs`，上传 `printbridge-host-x86_64` 产物。
2. **openwrt**：安装 SDK 所需主机依赖（`gawk`、`unzip`、`file`、`rsync`、`libncurses-dev`、`zstd` 等），交叉编译 `printbridge` 与 `luci-app-printbridge` 两个软件包，校验主程序为 MIPS ELF，生成 `SHA256SUMS`，上传名称形如 `printbridge-openwrt-24.10.8-mipsel_24kc` 的 Artifact，内含两个 `.ipk`（新版本可能为 `.apk`）。
3. **release**：仅当事件为 `push` 或手动 `workflow_dispatch` 且分支为 `main` 时，在 `host` 与 `openwrt` 成功后运行（`permissions: contents: write`）。下载 OpenWrt 构建产物并校验 `SHA256SUMS`，重新打包 `.tar.gz`，然后通过 `gh release create` 创建 GitHub Release 并上传附件：
   - Tag 格式：`v<PKG_VERSION>-r<PKG_RELEASE>-<run_number>`，当前为 `v2.4.2-r14-<运行编号>`
   - Release 说明：自动从 `CHANGELOG.md` 提取 `## v<PKG_VERSION>-r<PKG_RELEASE>` 小节并放在通用构建/安装说明之前；若缺少匹配小节则退回仅显示通用说明。每次功能、修复、文档或流程更新都应同步写入对应小节。
   - 附件：`printbridge_*.ipk`、`luci-app-printbridge_*_all.ipk`、`SHA256SUMS`、`printbridge-openwrt-24.10.8-mipsel_24kc.tar.gz`
   - `pull_request` 只编译不发布

> 如果仓库 **Settings → Actions → General → Workflow permissions** 被设为只读，需改为“Read and write permissions”，或确认工作流 Job 级的 `contents: write` 权限被允许，否则 `release` Job 会因无法创建 Release 而失败。

### 5. 配置

编辑 `/etc/printbridge/printbridge.conf` 后重启服务（`/etc/init.d/printbridge restart`）：

```ini
http_port=8080
ipp_port=631
mdns=1
mock=0
mock_dir=/tmp
pin=12345678
web_root=/usr/share/printbridge/web
fw_dir=/etc/printbridge/fw
hostname=printbridge
instance=PrintBridge USB Printer
```

- `pin`：网页/API 的 `X-Print-Key`，**部署前务必修改**。
- `mdns=0`：关闭内置 mDNS（例如路由器已运行 avahi/umdns 占用 UDP 5353 时）。
- `mock=1`：测试用，模拟 HP LaserJet 1020 就绪，不操作 USB，提交页面写入 `mock_dir`。生产环境保持 `mock=0`。
- `hostname` / `instance`：mDNS 主机名与 IPP 服务实例名。

命令行参数可覆盖配置：`--config PATH`、`--web-root DIR`、`--fw-dir DIR`、`--http-port PORT`、`--ipp-port PORT`、`--pin CODE`、`--hostname NAME`、`--instance NAME`、`--mock`、`--no-mdns`、`--version`、`--help`。

### 6. 使用

1. 通过网线/USB 将 HP LaserJet 1018/1020/1022 接到路由器 USB Host 口，并接通打印机电源。
2. 浏览器打开 `http://<路由器局域网IP>:8080/`，输入 PIN 登录。
3. 首次使用在页面选择打印机型号：
   - HP LaserJet 1018 / 1020（含 1020 Plus）：点击自动获取官方驱动，或选择本地官方 `.plugin` 文件手动导入；校验通过并保存后自动上传到打印机。
   - HP LaserJet 1022 / 1022n / 1022nw：无需驱动文件，可直接打印。
4. 网页打印：在页面选择 PDF/图片，准备页面并点击打印；也可将页面生成的链接/二维码在局域网其他设备打开。文件选择支持 JPG / PNG / PDF，并兼容微信内置浏览器：点击选择文件会打开完整文件选择器，可直接选取微信或手机中的文件（Android 微信 WebView 不支持多选，会自动切换为单文件；H5 无法直接读取微信聊天私有目录，若系统选择器未显示目标文件，请先在微信中保存/导出到手机“文件”或“下载”目录再选择）。多页 PDF 或多张图片载入后默认全选，可通过“全部 / 清空”快速选择，也可直接点击页码网格选择或取消某页，再点击“批量打印”按升序发送；单个页面可用页码输入框预览并点击“打印当前页”。
   - **手动双面打印**：选择要双面打印的成对页面（如“全部”或连续页码）后，使用页面内的“手动双面打印”卡片。系统按所选顺序两两配对正反面：例如全选 1–5 页时正面先打印 1、3、5 页，翻面后反面倒序打印“空白、4、2”页；所选页数为奇数时会自动补 1 张空白反面以保证正反面纸序对齐。先点“① 打印正面”，完成后按图示取出整叠纸（顺序不变）、印有内容的一面朝下放回进纸盒（顶部先入），再点“② 已翻面，打印反面”。按此方式翻面后 HP LaserJet 1020 的反面通常上下倒置，页面已默认勾选“反面自动旋转 180° 校正”（只影响反面）；首次建议只选 2 页试印验证方向，如实际方向正常可取消勾选。仅在页码网格中选中全为奇数页或全为偶数页时不会进行双面配对并会提示改选成对页面。
5. IPP 打印：在客户端添加 `ipp://<路由器局域网IP>:631/ipp/print`，或通过 mDNS 自动发现（主机名默认 `printbridge.local`）。支持 `image/urf`、`image/pwg-raster`、`application/octet-stream`。

## 防火墙与安全

- 默认在 `0.0.0.0` 监听 `8080/tcp`（网页/API）、`631/tcp`（IPP）和 `5353/udp`（mDNS，可关闭）。OpenWrt 默认仅允许 LAN 访问路由器，**不要将 8080/631 暴露到 WAN**；如从其他网段访问，请在防火墙中只放行可信内网。
- 网页/API 用 `X-Print-Key` 鉴权；IPP 按 IPP 默认无认证（与上游“可信局域网”定位一致），请仅在可信局域网使用。
- 修改默认 PIN，不要使用路由器管理密码或弱口令。
- 自动下载依赖路由器网络时间/证书链和 OpenPrinting 镜像可用性；下载内容始终经过本地长度与 SHA-256 校验，失败不会被启用。
- 固件保存在 `/etc/printbridge/fw/firmware.bin`（权限 0600，目录 0700）。当前仅维护一个固件槽位；切换不同型号固件会覆盖原文件，再次切回需重新获取/导入。

## 固件来源与许可

- 项目自有代码采用 PolyForm Noncommercial License 1.0.0（**仅限非商业用途**），详见 `LICENSE` 与 `NOTICE.md`。
- 编码核心中衍生自 hp1020-macos-driver / JBIG-KIT 的文件（`core/raster.c`、`core/jbig_ar.*` 等）保留 GPL-2.0-or-later；tinf、qrcode-generator、PDF.js 等第三方组件保留各自原许可，见 `NOTICE.md` 和 `licenses/`。
- **不包含任何 HP 固件**。自动下载地址及校验值来自 `core/drivers/registry.h` 中的官方 OpenPrinting 镜像：
  - HP LaserJet 1018：`hp_laserjet_1018.plugin`，固件 `hp_laserjet_1018.fw.gz`，129287 字节
  - HP LaserJet 1020：`hp_laserjet_1020.plugin`，固件 `hp_laserjet_1020.fw.gz`，128999 字节
- HP 固件/插件受 HP 自身许可条款约束（参见 `NOTICE.md` 中链接）；使用者应自行确认合规使用。

## 与 ESP32 版本的差异和当前限制

- 去掉 Wi-Fi 配网、热点门户和 ESP32 OTA 页面逻辑；网络配置由 OpenWrt 管理。固件 OTA 升级通道已完全删除：网页端“固件升级”、在线检查更新、`.ota` 上传、更新源设置、OTA 进度弹窗以及后端 `/ota_online`、`/update` 接口和 `diagnostics.ota` 状态字段均已移除；固件升级请使用系统 `sysupgrade` 或 LuCI。
- IPP 默认使用标准端口 `631`（非 ESP32 测试端口 `18632`）；HTTP 默认 `8080`。
- 内部 mDNS 仅实现 IPv4 局域网所需的最小子集，不处理 IPv6。普通模式下从主局域网接口发送组播；检测到 `relayd` 时按每个中继接口（例如 `br-lan` 与 `phy0-sta0`）分别加入组播组并通过原始以太网帧发送组播应答，A 记录统一使用上游接口地址（如中继静态地址 `192.168.0.2`），传统单播查询则按来路接口直接单播回复。这样 2.4G STA 中继 + 5G AP 架构下，本机 5G 客户端和上游路由器客户端都能发现并访问 IPP 服务（配置与验证见 [docs/openwrt-repeater-relayd.md](docs/openwrt-repeater-relayd.md)）。非 root 运行时因无法创建原始套接字会退回普通组播发送，跨接口中继可能只能由上游侧发现。需要完整 mDNS 功能时请关闭内置项并使用 OpenWrt mDNS 服务，或直接手动添加 IPP URI。
- 自动驱动下载任务状态保存在内存，路由器重启后需重新点击获取（已保存的固件文件永久保留）。
- 当前环境没有实体 OpenWrt/MT7621 路由器、USB 打印机和真实 HP 固件：
  - 已在本机验证编译、警告零容忍、SHA-256、黄金编码字节、mock HTTP/IPP 端到端流程和网页资源检查；
  - 已使用 OpenWrt 24.10.8 SDK 验证 MT7621 交叉编译与 `.ipk` 打包，并提供 GitHub Actions 自动编译；
  - 真实 usbfs 枚举、HP 启动固件上传、约 42 秒 FWVER 重新枚举及真实打印机打印尚未在硬件上实测。
- USB 实现假设内核提供 usbfs（`CONFIG_USB_DEVICEFS`/devtmpfs `/dev/bus/usb`）且进程以 root 运行（procd 默认 root）。非 root 运行需自行配置设备节点权限，不推荐。
- 路由器可用内存/临时空间需能容纳 IPP 页面转换缓冲（原编码核心约需数 MB 内存）和下载临时文件；低内存设备建议先关闭无关服务再测试大页面。
