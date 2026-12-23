PKG_THIS_MAKEFILE:=$(lastword $(MAKEFILE_LIST))

include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-printbridge
PKG_VERSION:=1.0.0
PKG_RELEASE:=1
PKG_LICENSE:=PolyForm-Noncommercial-1.0.0
PKG_MAINTAINER:=duhui87

PKG_MAKE_DIR:=$(patsubst %/,%,$(dir $(realpath $(PKG_THIS_MAKEFILE))))

include $(INCLUDE_DIR)/package.mk

define Package/luci-app-printbridge
  SECTION:=luci
  CATEGORY:=LuCI
  SUBMENU:=3. Applications
  TITLE:=LuCI support for PrintBridge
  DEPENDS:=+luci-base +printbridge
  PKGARCH:=all
endef

define Package/luci-app-printbridge/description
  Adds a PrintBridge entry to the LuCI Services menu and opens the
  standalone PrintBridge printing page on port 8080.
endef

define Build/Compile
endef

define Package/luci-app-printbridge/install
	$(INSTALL_DIR) $(1)/usr/share/luci/menu.d
	$(INSTALL_DATA) $(PKG_MAKE_DIR)/files/luci-app-printbridge.json $(1)/usr/share/luci/menu.d/luci-app-printbridge.json
	$(INSTALL_DIR) $(1)/usr/share/rpcd/acl.d
	$(INSTALL_DATA) $(PKG_MAKE_DIR)/files/luci-app-printbridge.acl.json $(1)/usr/share/rpcd/acl.d/luci-app-printbridge.json
	$(INSTALL_DIR) $(1)/www/luci-static/resources/view/printbridge
	$(INSTALL_DATA) $(PKG_MAKE_DIR)/files/view/printbridge/main.js $(1)/www/luci-static/resources/view/printbridge/main.js
endef

$(eval $(call BuildPackage,luci-app-printbridge))
