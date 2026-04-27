# SPDX-License-Identifier: LGPL-2.1-or-later

LIBNAME = libdattobd.so
SOVER = 1
SHARED_CCFLAGS = -fPIC -lc -shared -Wl,-soname,$(LIBNAME).$(SOVER)
LIBDIR = $(PREFIX)/lib64

SOURCES = libdattobd.c

.PHONY: all shared static install uninstall clean

all: shared static

shared:
	$(CC) $(CCFLAGS) $(SHARED_CCFLAGS) $(SOURCES) -o $(LIBNAME).$(SOVER)
	ln -sf $(LIBNAME).$(SOVER) $(LIBNAME)

static:
	$(CC) $(CCFLAGS) -c $(SOURCES)
	ar rcs libdattobd.a libdattobd.o

install: shared
	mkdir -p $(LIBDIR)
	install $(LIBNAME) $(LIBDIR)
	ln -sf $(LIBDIR)/$(LIBNAME) $(LIBDIR)/$(LIBNAME).$(SOVER)
	ldconfig

uninstall:
	$(RM) $(LIBDIR)/$(LIBNAME)
	$(RM) $(LIBDIR)/$(LIBNAME).$(SOVER)
	ldconfig

clean:
	$(RM) *.a *.o *.so*
