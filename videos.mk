VIDEOS_VERSION = 1.0
VIDEOS_SITE = $(BR2_EXTERNAL_AINOL_PATH)/package/videos/src
VIDEOS_SITE_METHOD = local
VIDEOS_LICENSE = GPL-3.0+
VIDEOS_DEPENDENCIES = xlib_libX11 cairo gstreamer1 gst1-plugins-base libegl libgles
define VIDEOS_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/videos $(@D)/videos.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo cairo-xlib x11 gstreamer-1.0 gstreamer-video-1.0 gstreamer-allocators-1.0 egl glesv2) -lm $(TARGET_LDFLAGS)
endef
define VIDEOS_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/videos $(TARGET_DIR)/usr/bin/videos
endef
$(eval $(generic-package))
