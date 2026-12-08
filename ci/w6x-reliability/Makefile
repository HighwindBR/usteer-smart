include $(TOPDIR)/rules.mk

PKG_NAME:=usteer-ng
# Lab package version, not an upstream release tag.
PKG_VERSION:=0.2.0
PKG_RELEASE:=23
PKG_LICENSE:=GPL-2.0-only
PKG_BUILD_DEPENDS:=libpcap
PKG_BUILD_PARALLEL:=1

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/cmake.mk

define Package/usteer-ng
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=Wireless
  DEPENDS:=+libubox +libubus +libblobmsg-json +libnl-tiny +libjson-c
  TITLE:=usteer-ng W6x Smart Telemetry candidate (laboratory only)
  PROVIDES:=usteer
  REPLACES:=usteer
endef

define Package/usteer-ng/conffiles
/etc/config/usteer
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/. $(PKG_BUILD_DIR)/
endef

define Package/usteer-ng/install
	$(INSTALL_DIR) $(1)/sbin $(1)/etc/init.d $(1)/etc/config
	$(INSTALL_DATA) ./src/openwrt/usteer-ng/files/etc/config/usteer $(1)/etc/config/usteer
	$(INSTALL_BIN) ./src/openwrt/usteer-ng/files/etc/init.d/usteer $(1)/etc/init.d/usteer
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/usteerd $(1)/sbin/
endef

$(eval $(call BuildPackage,usteer-ng))
