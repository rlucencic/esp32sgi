# The IP12 on the host: make -C components/sgi/host
#   build/sgi_host <boot PROM> [milliseconds]   (see host_main.c)
# The SCC, the SCSI targets and the WD33C93A are esp32emu's
# (../esp32emu/components/z8530, components/scsi, components/wd33c93 beside
# this repo).
MIPS    := ../../mips
SGI     := ..
Z8530   ?= ../../../../esp32emu/components/z8530
SCSI    ?= ../../../../esp32emu/components/scsi
WD33C93 ?= ../../../../esp32emu/components/wd33c93
DISKSPACE ?= ../../../../esp32emu/components/diskspace
DSP56K  ?= ../../../../esp32emu/components/dsp56k
USERNET ?= ../../../../esp32emu/components/usernet
RVJIT   ?= ../../../../esp32emu/components/rvjit
BUILD   := build
# (the translating cores, the MIPS's and the DSP's (SGI_DSPJIT=1): their
# RISC-V runs through esp32emu's rvjit/host/rvsim.c, every address in 32
# bits, so no position independence; rvsim.c keeps the heap low)
CFLAGS  := -O2 -g -Wall -Wextra -Wno-unused-parameter -DMIPS_JIT -DDSP56K_JIT -fno-pie -I$(SGI)/include -I$(MIPS)/include -I$(Z8530)/include -I$(SCSI)/include -I$(WD33C93)/include -I$(DISKSPACE)/include -I$(DSP56K)/include -I$(USERNET)/include -I$(RVJIT)/include
SRCS    := host_main.c $(wildcard $(SGI)/*.c) $(MIPS)/mips.c $(MIPS)/mips_wait.c $(MIPS)/mips_fpu.c $(MIPS)/mips_dis.c $(MIPS)/mips_jit.c $(MIPS)/mips_jit_rv.c $(RVJIT)/host/rvsim.c $(Z8530)/z8530.c $(SCSI)/scsi.c $(WD33C93)/wd33c93.c $(DISKSPACE)/unix.c $(DISKSPACE)/fat.c $(USERNET)/usernet.c $(DSP56K)/dsp56k.c $(DSP56K)/dsp56k_rom.c $(DSP56K)/dsp56k_dis.c
HDRS    := $(wildcard $(SGI)/include/*.h) $(MIPS)/include/mips.h $(MIPS)/mips_internal.h $(MIPS)/mips_jit.h $(MIPS)/rv.h $(RVJIT)/include/rv.h $(DSP56K)/dsp56k_jit.c $(Z8530)/include/z8530.h $(SCSI)/include/scsi.h $(WD33C93)/include/wd33c93.h $(USERNET)/include/usernet.h $(DSP56K)/include/dsp56k.h

$(BUILD)/sgi_host: $(SRCS) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -I$(MIPS) -frounding-math $(SRCS) -no-pie -lm -pthread -o $@

clean:
	rm -rf $(BUILD)

.PHONY: clean
