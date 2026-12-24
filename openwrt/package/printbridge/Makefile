PKG_THIS_MAKEFILE:=$(lastword $(MAKEFILE_LIST))

include $(TOPDIR)/rules.mk

PKG_NAME:=printbridge
PKG_VERSION:=2.4.2
PKG_RELEASE:=13
PKG_LICENSE:=PolyForm-Noncommercial-1.0.0 GPL-2.0-or-later
PKG_MAINTAINER:=DWCD-Bingo

# openwrt-port/ is three levels above this Makefile. Resolve symlinks so the
# package can be symlinked into an OpenWrt buildroot package/ directory.
# If the package directory was copied instead, pass PB_SRC_DIR explicitly:
#   make ... PB_SRC_DIR=/path/to/openwrt-port
PKG_MAKE_DIR:=$(patsubst %/,%,$(dir $(realpath $(PKG_THIS_MAKEFILE))))
PB_SRC_DIR ?= $(abspath $(PKG_MAKE_DIR)/../../..)

include $(INCLUDE_DIR)/package.mk

define Package/printbridge
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=PrintBridge USB printer bridge (HP LaserJet 1018/1020/1022)
  URL:=https://github.com/DWCD-Bingo/ESP32-PrintBridge
  DEPENDS:=+kmod-usb-core
endef

define Package/printbridge/description
  PrintBridge daemon for OpenWrt routers with a USB host port (for example
  MT7621). Converts IPP URF/PWG raster jobs and browser pages to HP ZjStream
  for HP LaserJet 1018/1020/1022 printers. No HP firmware is bundled; the
  runtime firmware is fetched or uploaded separately and verified by length
  and SHA-256.
endef

define Build/Prepare
	rm -rf $(PKG_BUILD_DIR)
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) $(PB_SRC_DIR)/src $(PKG_BUILD_DIR)/
	$(CP) $(PB_SRC_DIR)/core $(PKG_BUILD_DIR)/
	$(CP) $(PB_SRC_DIR)/web $(PKG_BUILD_DIR)/
endef

define Build/Configure
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CPPFLAGS) $(TARGET_CFLAGS) -D_GNU_SOURCE \
		-I$(PKG_BUILD_DIR)/core -I$(PKG_BUILD_DIR)/core/drivers \
		-I$(PKG_BUILD_DIR)/core/tinf -I$(PKG_BUILD_DIR)/src \
		-o $(PKG_BUILD_DIR)/printbridge \
		$(PKG_BUILD_DIR)/src/*.c \
		$(PKG_BUILD_DIR)/core/raster.c \
		$(PKG_BUILD_DIR)/core/jbig_ar.c \
		$(PKG_BUILD_DIR)/core/tinf/*.c \
		$(TARGET_LDFLAGS) -pthread
endef

define Package/printbridge/conffiles
/etc/printbridge/printbridge.conf
endef

define Package/printbridge/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/printbridge $(1)/usr/sbin/printbridge
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) $(PKG_MAKE_DIR)/files/printbridge.init $(1)/etc/init.d/printbridge
	$(INSTALL_DIR) $(1)/etc/printbridge
	$(INSTALL_CONF) $(PKG_MAKE_DIR)/files/printbridge.conf $(1)/etc/printbridge/printbridge.conf
	$(INSTALL_DIR) $(1)/etc/printbridge/fw
	$(INSTALL_DIR) $(1)/usr/share/printbridge/web/assets
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/web/index.html $(1)/usr/share/printbridge/web/index.html
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/web/pdf.gz $(1)/usr/share/printbridge/web/pdf.gz
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/web/worker.gz $(1)/usr/share/printbridge/web/worker.gz
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/web/assets/bingo-wechat.jpg $(1)/usr/share/printbridge/web/assets/bingo-wechat.jpg
	$(INSTALL_DATA) $(PB_SRC_DIR)/LICENSE $(1)/usr/share/printbridge/LICENSE
	$(INSTALL_DATA) $(PB_SRC_DIR)/NOTICE.md $(1)/usr/share/printbridge/NOTICE.md
	$(INSTALL_DIR) $(1)/usr/share/printbridge/licenses
	$(INSTALL_DATA) $(PB_SRC_DIR)/licenses/* $(1)/usr/share/printbridge/licenses/
	$(INSTALL_DIR) $(1)/lib/upgrade/keep.d
	echo "/etc/printbridge/fw" > $(1)/lib/upgrade/keep.d/printbridge
endef

$(eval $(call BuildPackage,printbridge))
