# config.mk
# lt version
VERSION = 0.0.1

PREFIX = /usr/local
MANPREFIX = $(PREFIX)/share/man

PKG_CONFIG = pkg-config
WAYLAND_SCANNER = wayland-scanner
WAYLAND_PROTOCOLS = `$(PKG_CONFIG) --variable=pkgdatadir wayland-protocols`

INCS = `$(PKG_CONFIG) --cflags wayland-client xkbcommon pixman-1 fontconfig freetype2`
LIBS = -lm -lrt -lutil \
       `$(PKG_CONFIG) --libs wayland-client xkbcommon pixman-1 fontconfig freetype2`

STCPPFLAGS = -DVERSION=\"$(VERSION)\" -D_POSIX_C_SOURCE=200809L -D_XOPEN_SOURCE=600
STCFLAGS = $(INCS) $(STCPPFLAGS) $(CPPFLAGS) $(CFLAGS)
STLDFLAGS = $(LIBS) $(LDFLAGS)
