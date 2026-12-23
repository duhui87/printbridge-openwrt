# PrintBridge OpenWrt/Linux port
CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror
CPPFLAGS += -D_GNU_SOURCE -Icore -Icore/drivers -Icore/tinf -Isrc
LDLIBS += -pthread

SRC := $(wildcard src/*.c)
CORE := core/raster.c core/jbig_ar.c $(wildcard core/tinf/*.c)
OBJ := $(SRC:.c=.o) $(CORE:.c=.o)
BIN := printbridge

all: $(BIN) web

$(BIN): $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

%.o: %.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

web:
	python3 web/build_web.py

clean:
	rm -f $(OBJ) $(BIN)

.PHONY: all clean web
