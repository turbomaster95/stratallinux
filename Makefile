CC ?= cc
PKG_CONFIG ?= pkg-config
CSTD ?= -std=c99
CPPFLAGS += -D_GNU_SOURCE -Iinclude
CFLAGS ?= -O2 -g
CFLAGS += $(CSTD) -Wall -Wextra -Wpedantic -Wformat=2 -Wshadow -Wconversion
LDFLAGS ?=
COMMON = src/common.c
BINS = strata-init strat stratbd strata-ctl
ifeq ($(STATIC),1)
LDFLAGS += -static
endif

.PHONY: all clean check
all: $(BINS)

strat: src/strat.c $(COMMON) include/strata.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(COMMON) -o $@ $(LDFLAGS)

strata-init: src/strata-init.c $(COMMON) include/strata.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(COMMON) -o $@ $(LDFLAGS)

strata-ctl: src/strata-ctl.c $(COMMON) include/strata.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(COMMON) -o $@ $(LDFLAGS)

stratbd: src/stratbd.c $(COMMON) include/strata.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(COMMON) -o $@ $(LDFLAGS) $$( $(PKG_CONFIG) --cflags --libs fuse3 )

check: all
	./strata-ctl check-config tests/strata.conf
	STRATA_CONFIG=tests/strata.conf ./strat verify definitely-not-a-real-strata-command; test $$? -eq 1

clean:
	rm -f $(BINS) *.o
