# lt - wayland simple terminal
.POSIX:

include config.mk

SRC = lt.c wl.c
PROTO_SRC = xdg-shell-protocol.c xdg-decoration-protocol.c
PROTO_HDR = xdg-shell-client-protocol.h xdg-decoration-client-protocol.h
OBJ = $(SRC:.c=.o) $(PROTO_SRC:.c=.o)

all: lt

config.h:
	cp config.def.h config.h

xdg-shell-client-protocol.h:
	$(WAYLAND_SCANNER) client-header \
		$(WAYLAND_PROTOCOLS)/stable/xdg-shell/xdg-shell.xml $@

xdg-shell-protocol.c:
	$(WAYLAND_SCANNER) private-code \
		$(WAYLAND_PROTOCOLS)/stable/xdg-shell/xdg-shell.xml $@

xdg-decoration-client-protocol.h:
	$(WAYLAND_SCANNER) client-header \
		$(WAYLAND_PROTOCOLS)/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml $@

xdg-decoration-protocol.c:
	$(WAYLAND_SCANNER) private-code \
		$(WAYLAND_PROTOCOLS)/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml $@

.c.o:
	$(CC) $(STCFLAGS) -c $<

lt.o: config.h lt.h win.h
wl.o: arg.h config.h lt.h win.h $(PROTO_HDR)

$(OBJ): config.h config.mk

lt: $(OBJ)
	$(CC) -o $@ $(OBJ) $(STLDFLAGS)

clean:
	rm -f lt $(OBJ) $(PROTO_SRC) $(PROTO_HDR) lt-$(VERSION).tar.gz

install: lt
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	cp -f lt $(DESTDIR)$(PREFIX)/bin
	chmod 755 $(DESTDIR)$(PREFIX)/bin/lt
	mkdir -p $(DESTDIR)$(MANPREFIX)/man1
	sed "s/VERSION/$(VERSION)/g" < lt.1 > $(DESTDIR)$(MANPREFIX)/man1/lt.1
	chmod 644 $(DESTDIR)$(MANPREFIX)/man1/lt.1
	tic -sx lt.info

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/lt
	rm -f $(DESTDIR)$(MANPREFIX)/man1/lt.1

.PHONY: all clean install uninstall
