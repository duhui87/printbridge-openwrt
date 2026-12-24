# 更新日志

本文件记录 PrintBridge OpenWrt 移植版的功能更新、缺陷修复、文档与构建流程变更。

发布工作流（`.github/workflows/build.yml` 的 `release` Job）在创建 GitHub Release 时，会从本文件提取与当前 `PKG_VERSION` / `PKG_RELEASE` 匹配的 `## v<版本>-r<发布号>` 小节，并自动放在 Release 说明最前面。因此每次修改代码、配置示例、文档或工作流后，都应同步更新对应小节和 `README.md` / `docs/`；如果缺少匹配小节，工作流会退回只显示通用构建与安装说明。

## v2.4.2-r14

- 精简网页界面：
  - 删除批量打印页码区的“奇数页”“偶数页”预设按钮，仅保留“全部 / 清空”与点击页码网格选择；`pageSet`、`syncPageControls`、`applyPagePreset` 及提示文案同步移除奇偶预设逻辑。手动双面仍会阻止在页码网格中只选奇数页或偶数页。
  - 删除页面底部“☕ 支持作者”按钮、赞赏弹窗、相关 CSS/JS、`/bingo-wechat.jpg` 路由及打包/构建中的赞赏码图片资源；`tests/check_web.cjs` 增加奇偶预设与支持作者残留检查，`tests/test_mock.py` 验证 `/bingo-wechat.jpg` 返回 `404`。
- `v2.4.2-r14` 删除“奇数页 / 偶数页”预设按钮及页面底部“支持作者”按钮、赞赏弹窗和赞赏码资源接口。`openwrt/package/printbridge/Makefile` 移除赞赏码图片安装并保留 `$(INSTALL_DIR) $(1)/usr/share/printbridge/web` 网页资源目录；`README.md` 更新页码选择与移除说明；`install.sh` 示例标签更新为 `v2.4.2-r14-16`；`PKG_RELEASE` 提升为 `14`。

## v2.4.2-r13

- 修正手动双面打印反面上下倒置：按说明翻面后 HP LaserJet 1018 / 1020 / 1022 的反面会旋转 180°，现在“反面自动旋转 180° 校正（只影响反面）”在正面翻面提示区域默认勾选；若实际方向正常可手动取消勾选。
- 更新翻面提示文案，明确默认启用反面旋转校正及可取消，仍建议首次只选 2 页试印确认方向；`tests/check_web.cjs` 增加复选框默认选中与提示文案检查。
- `README.md` 同步说明默认反面旋转校正；`install.sh` 示例标签更新为 `v2.4.2-r13-14`；`openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `13`。

## v2.4.2-r12

- 新增网页“手动双面打印”分步助手，方便单面 HP LaserJet 1018 / 1020 / 1022 手动双面：
  - 按当前所选页面顺序两两配对正反面：先按顺序打印正面（如全选 1–5 页为 1、3、5），翻面后按倒序打印反面（空白、4、2）；所选页数为奇数时自动补送 1 张空白反面，保证反面与正面纸序对齐。
  - 页面面板展示正面与反面的实际页序和张数；仅选奇数页或偶数页时会暂停双面并提示选择成对页面（预设仍可用于单面分批打印），避免错误配对。
  - 正面完成后显示翻面图示与步骤（取出整叠纸顺序不变、印有内容的一面朝下放回进纸盒、顶部先送入），锁定文件/预览/页码/预设操作，仅保留“已翻面，打印反面”和“重置双面”；完成后自动解锁并显示完成页数/张数。
  - 提供“反面文字倒置时旋转 180°”（只影响反面）选项与首次 2 页试印提示；打印引擎支持空白页与反面旋转，取消/失败时明确提示部分纸张可能只有单面。
  - `tests/check_web.cjs` 增加手动双面 DOM、脚本标记、翻面步骤与提示文案检查；本机 mock 浏览器验证 3 页图片：正面 1、3 页，反面空白、2 页，共 4 次提交且控件锁定/解锁正常。
- `README.md` 更新网页打印与手动双面使用说明；`install.sh` 示例标签更新为 `v2.4.2-r12-13`；`openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `12`。

## v2.4.2-r11

- 重构网页“网页打印”的页码选择与批量打印交互，替代原有自由文本“范围”输入框：
  - 移除 `#range` 输入框、`parseRange` 解析逻辑及页码格式错误提示；改为使用 `selectedPages` 集合记录选中的页面，载入 PDF 或多张图片后默认全选。
  - 页数大于 1 时显示“全部 / 奇数页 / 偶数页 / 清空”快捷预设按钮，以及可点击的页码网格：点击页码可单独选中或取消该页，预设按钮与页码按钮实时同步选中状态并高亮当前生效模式。
  - `#goAll` 批量打印按钮按升序发送 `selectedPages` 中所有已选页面，并显示已选页数；未选任何页面时禁用按钮并提示先选择页面，批量打印进行中同步锁定预设与页码按钮防止修改。
  - 文件选择页变更、切换测试页或加载失败时清空并重置页码选择和网格状态；文件说明与加载完成提示同步更新为点击奇数页/偶数页或页码批量打印。
  - `tests/check_web.cjs` 增加旧范围输入/解析代码已移除、页码预设与页码网格 DOM、脚本标记及批量打印按钮的检查。
- `README.md` 更新网页批量打印功能与使用说明；`install.sh` 帮助示例标签更新为 `v2.4.2-r11-12`；`openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `11`。

## v2.4.2-r10

- 修复 `install.sh` 在路由器无法直连 `github.com`（但可访问 `api.github.com` 与 `release-assets.githubusercontent.com`）时下载 Release 附件失败的问题：
  - Release 解析同时提取每个附件的 GitHub API asset URL；`https://github.com/.../releases/download/...` 下载失败时自动回退为通过 GitHub API 附件端点下载，并携带 `Accept: application/octet-stream` 跟随 302 重定向。
  - 回退使用 `curl --http1.1`；仅在直连失败且缺少 `curl` 时尝试通过软件源安装 `ca-bundle curl`，直连可用时不额外安装任何包。
  - 在 ImmortalWrt 23.05.4 / mt7621 实机完成 `install.sh` 端到端验证：自动识别最新 Release、校验 `SHA256SUMS`、`opkg` 升级主程序并保留已有 `/etc/printbridge/printbridge.conf`，服务正常启动。
- `README.md` 一键安装说明补充 `github.com` 直连受限时的回退行为；`openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `10`。

## v2.4.2-r9

- 新增 OpenWrt / ImmortalWrt 一键安装脚本 `install.sh`：
  - 在路由器上运行后自动调用 GitHub Releases API 获取最新 Release（可用 `--tag <标签>` 指定版本），按 `/etc/openwrt_release` 的 `DISTRIB_ARCH` 与包管理器（`opkg`/`apk`）匹配并下载主程序包，避免安装不兼容架构。
  - 下载 `SHA256SUMS` 并对主程序及可选 LuCI 菜单包逐项执行 SHA-256 校验，校验失败即中止安装。
  - 缺少 HTTPS 下载工具时尝试通过软件源安装 `ca-bundle`、`uclient-fetch`、`libustream-mbedtls`（或备选 `curl` / `wget-ssl`）；安装前执行 `opkg update` / `apk update` 以解析 `kmod-usb-core` 等依赖。
  - 默认在检测到 LuCI 时安装 `luci-app-printbridge` 并重启 `rpcd`，支持 `--no-luci` / `--with-luci` 开关；安装完成后自动启用并重启 `printbridge` 服务，输出网页 / IPP 访问地址，并在仍使用默认 PIN 时给出修改提示。
  - 新增 `tests/check_install.sh` 并接入 `tests/run.sh`，检查脚本语法、帮助选项、无效参数拒绝及关键实现标记；`README.md` 增加“一键安装（推荐）”章节与脚本目录项。
  - `.github/workflows/build.yml` 的 Release 通用说明增加一键安装命令；`openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `9`。

## v2.4.2-r8

- 删除固件 OTA 升级通道：
  - 移除网页端“固件升级”区块，包括“在线检查更新”、“手动上传 .ota”、“更新源设置（高级）”以及 OTA 升级进度弹窗、样式与脚本，网页不再提供任何在线或本地固件升级入口。
  - 删除后端 `/ota_online` 与 `/update` 接口（请求返回 404），并从 `/state` 的 `diagnostics` 中移除 `ota` 字段；`web/build_web.py` 不再保留或隐藏 OTA 区块。
  - 固件升级仅通过 OpenWrt 系统 `sysupgrade` 或 LuCI 进行；`README.md` 同步说明，`tests/test_mock.py` 与 `tests/check_web.cjs` 增加 OTA 接口 404、状态字段及页面元素已移除的检查。
- `openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `8`。

## v2.4.2-r7

- 修复微信内置浏览器中网页“选择文件”只能拍照/选相册、无法选择微信或手机中的 PDF/图片的问题：
  - 移除 `#file` 的 `accept` 属性限制（微信 / 企业微信 Android WebView 带 `accept` 时会把文件选择器退化为仅拍照/相册，或提示没有应用可执行此操作），改为选择文件后由脚本按扩展名与 MIME 双重校验，仅接受 JPG / JPEG / PNG / PDF，兼容微信文件选择器返回空 MIME 或 `application/octet-stream` 的情况。
  - 对来自微信/手机且未带图片 MIME 的 JPG / PNG，按扩展名补全为 `image/jpeg` 或 `image/png` 后再生成预览；PDF 按 `application/pdf` 或 `.pdf` 扩展名识别并单独处理，避免微信内选择 PDF 无反应或无法预览。
  - 针对 Android 微信 WebView 不支持 `multiple` 多选、选择多文件可能不触发 `change` 的问题，检测到 Android 微信 UA 时自动移除 `multiple`，并提示微信内一次选择一个文件；其他浏览器保留多图批量打印。
  - 页面文件选择说明更新为“支持 JPG / PNG / PDF，可直接选择微信或手机中的文件”，并增加不支持格式的明确提示；`tests/check_web.cjs` 增加无 `accept` 限制、微信兼容脚本、文件类型校验和旧引导已移除的检查。
  - 撤销此前 `v2.4.2-r6` 误加的“微信内置浏览器打开引导/复制链接/二维码提示”页面改动（对应发布与标签已撤回），改为在文件选择环节兼容微信。
- `README.md` 更新使用说明与版本引用；`openwrt/package/printbridge/Makefile` 将 `PKG_RELEASE` 提升为 `7`。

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
