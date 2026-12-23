# 代码来源与分发

## 项目自有代码：仅限非商业使用

PrintBridge 项目自有代码（即除下文「第三方组件」所列文件，以及文件头标注其他许可的文件之外的代码）采用 [PolyForm Noncommercial License 1.0.0](LICENSE)：

- 允许个人、家庭、学习、研究、实验等**非商业用途**的使用、修改与分发；
- **禁止任何商业用途**，包括但不限于销售或预装销售本软件及其修改版、付费分发、收费安装或维护服务，以及将本软件作为商业产品、商业服务的一部分；
- 再分发时须随附 LICENSE 全文（或 <https://polyformproject.org/licenses/noncommercial/1.0.0> 链接）与本文件，并保留 `Required Notice:` 行。

已发布的 V2.4.2 及更早版本仍按当时声明的 GPL-2.0-or-later 授权；已获取的 GPL 权利不因本次许可变更而失效。

## 第三方组件

以下组件及衍生文件保留各自的版权与原许可，**不适用** PolyForm 条款：

- [hp1020-macos-driver](https://github.com/UtkarshChandel/hp1020-macos-driver/tree/ab77b01db5ed3e9baf46e353fb8928ab1b518a08) 提供 ZjStream、JBIG 参考实现和测试数据。这里移植到 C 和浏览器 JS，适配 ESP32 分行处理。`main/drivers/hp1020/encode.js`、`main/drivers/hp1020/raster.c` 是对其及 JBIG-KIT 的衍生作品，仍按 GPL-2.0-or-later 授权。见 licenses/hp1020-macos-driver.txt。
- [JBIG-KIT](https://www.cl.cam.ac.uk/~mgk25/jbigkit/) 算术编码，Markus Kuhn，`main/drivers/hp1020/jbig_ar.c`、`jbig_ar.h` 保留原始文件头及 GPL-2.0-or-later 许可。参考样本见 tests/pattern.*，tests/LICENSE 为 GPL-2.0 全文。
- [PDF.js 4.10.38](https://github.com/mozilla/pdf.js/tree/v4.10.38) 以 gzip 压缩的独立浏览器脚本提供，保留源文件版权头。Apache-2.0 见 licenses/PDFjs.txt。
- tinf 用于解压驱动数据（zlib 许可）。`main/tinf/` 保留原始版权头，许可见 licenses/tinf.txt。
- [qrcode-generator 1.4.4](https://github.com/kazuhikoarase/qrcode-generator) 二维码生成脚本内嵌于固件网页（配网成功页展示含访问码的二维码），保留源文件版权头。MIT 见 licenses/qrcode-generator.txt。
- [ESP-IDF v5.5.3](https://github.com/espressif/esp-idf/tree/v5.5.3) 与 [Espressif mDNS 1.16.1](https://components.espressif.com/components/espressif/mdns/versions/1.16.1) 通过构建系统引入。Apache-2.0 见 licenses 及各上游组件。
- 参考 [SMe12435 的 HP1020 S3 项目](https://github.com/SMe12435/ESP32S3-HP1020-PrintServer)、[OpenPrinting/foo2zjs](https://github.com/OpenPrinting/foo2zjs) 的打印机初始化流程。
- 项目不包含 HP 插件、打印机启动文件、个人配网信息及升级私钥。用户自行获取并遵守对应软件许可。品牌及商标归各自所有，本项目独立维护，未获得打印机厂商或系统打印平台认证。
