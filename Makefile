# Makefile for convert-ext3-to-ext4
#
# Usage:
#   make          - compile the binary
#   make install  - install to DESTDIR/usr/sbin
#   make rpm      - build RPM package
#   make clean    - remove build artifacts

NAME    = convert-ext3-to-ext4
VERSION = $(shell grep '^\#define VERSION' $(NAME).c | sed 's/.*"\(.*\)"/\1/')
RELEASE = 1

CC      = gcc
CFLAGS  = -Wall -O2
PREFIX  = /usr/sbin
DESTDIR =

SRCS    = $(NAME).c
TARGET  = $(NAME)
MANPAGE = $(NAME).8

SPECFILE = $(NAME).spec
TARBALL  = $(NAME)-$(VERSION).tar.gz
RPMBUILD = rpmbuild

.PHONY: all clean install rpm tarball

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) -o $@ $<

install: $(TARGET)
	install -D -m 0755 $(TARGET) $(DESTDIR)$(PREFIX)/$(TARGET)
	install -D -m 0644 $(MANPAGE) $(DESTDIR)/usr/share/man/man8/$(MANPAGE)

clean:
	rm -f $(TARGET)
	rm -f $(TARBALL)

tarball: clean
	mkdir -p $(NAME)-$(VERSION)
	cp $(SRCS) Makefile $(SPECFILE) $(MANPAGE) README.md $(NAME)-$(VERSION)/
	tar czf $(TARBALL) $(NAME)-$(VERSION)
	rm -rf $(NAME)-$(VERSION)

rpm: tarball
	mkdir -p $(HOME)/rpmbuild/{SOURCES,SPECS,BUILD,RPMS,SRPMS}
	cp $(TARBALL) $(HOME)/rpmbuild/SOURCES/
	cp $(SPECFILE) $(HOME)/rpmbuild/SPECS/
	$(RPMBUILD) -ba --define "version $(VERSION)" $(HOME)/rpmbuild/SPECS/$(SPECFILE)
