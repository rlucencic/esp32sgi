# The IP12 on the host: make -C components/sgi/host
#   build/sgi_host <boot PROM> [milliseconds]   (see host_main.c)
# The SCC is esp32emu's (../esp32emu/components/z8530 beside this repo).
MIPS    := ../../mips
SGI     := ..
Z8530   ?= ../../../../esp32emu/components/z8530
BUILD   := build
CFLAGS  := -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(SGI)/include -I$(MIPS)/include -I$(Z8530)/include
SRCS    := host_main.c $(wildcard $(SGI)/*.c) $(MIPS)/mips.c $(MIPS)/mips_fpu.c $(MIPS)/mips_dis.c $(Z8530)/z8530.c
HDRS    := $(wildcard $(SGI)/include/*.h) $(MIPS)/include/mips.h $(MIPS)/mips_internal.h $(Z8530)/include/z8530.h

$(BUILD)/sgi_host: $(SRCS) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -frounding-math $(SRCS) -lm -o $@

clean:
	rm -rf $(BUILD)

.PHONY: clean
