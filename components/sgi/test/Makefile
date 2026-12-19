# The SGI machines' tests (make -C components/sgi/test test):
#   prom_test     the boot PROM's byte order and recognition
#   chips_test    the 8254, DP8573A, 93CS56 and WD33C93A on their own
#   storage_test  the drives on image files (sgi_storage.c)
#   machine_test  test PROMs (t_*.S, assembled by LLVM: clang's preprocessor,
#                 llvm-mc for MIPS I, no linker: written for 0xBFC00000) run
#                 as the IP12's boot PROM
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
BUILD   := build
LLVM    ?= /usr/lib/llvm-18/bin
CFLAGS  := -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(SGI)/include -I$(MIPS)/include -I$(Z8530)/include -I$(SCSI)/include -I$(WD33C93)/include -I$(DISKSPACE)/include -I$(DSP56K)/include
CHIPS   := $(SGI)/escc.c $(SGI)/sgikbd.c $(SGI)/lg1.c $(Z8530)/z8530.c $(SGI)/pit8254.c $(SGI)/dp8573.c $(SGI)/eeprom93cs56.c $(WD33C93)/wd33c93.c $(SCSI)/scsi.c $(DISKSPACE)/unix.c $(DISKSPACE)/fat.c
MACHINE := $(wildcard $(SGI)/*.c) $(MIPS)/mips.c $(MIPS)/mips_wait.c $(MIPS)/mips_fpu.c $(MIPS)/mips_dis.c $(Z8530)/z8530.c $(SCSI)/scsi.c $(WD33C93)/wd33c93.c $(DISKSPACE)/unix.c $(DISKSPACE)/fat.c $(DSP56K)/dsp56k.c $(DSP56K)/dsp56k_rom.c $(DSP56K)/dsp56k_dis.c
HDRS    := $(wildcard $(SGI)/include/*.h) $(MIPS)/include/mips.h $(Z8530)/include/z8530.h $(SCSI)/include/scsi.h $(WD33C93)/include/wd33c93.h $(DSP56K)/include/dsp56k.h
PROMS   := $(patsubst %.S,$(BUILD)/%.bin,$(wildcard t_*.S))

all: $(BUILD)/prom_test $(BUILD)/chips_test $(BUILD)/storage_test $(BUILD)/machine_test $(PROMS)

$(BUILD)/prom_test: prom_test.c $(SGI)/sgi.c $(SGI)/include/sgi.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) prom_test.c $(SGI)/sgi.c -o $@

$(BUILD)/chips_test: chips_test.c $(CHIPS) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) chips_test.c $(CHIPS) -o $@

$(BUILD)/storage_test: storage_test.c $(MACHINE) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -frounding-math storage_test.c $(MACHINE) -lm -o $@

$(BUILD)/machine_test: machine_test.c $(MACHINE) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -frounding-math machine_test.c $(MACHINE) -lm -o $@

$(BUILD)/%.bin: %.S prom.h
	@mkdir -p $(BUILD)
	$(LLVM)/clang -E -P -x assembler-with-cpp $< -o $(BUILD)/$*.s
	sed -i 's/;/\n/g' $(BUILD)/$*.s
	(printf '.set noreorder\n.set noat\n.set nomacro\n'; cat $(BUILD)/$*.s) > $(BUILD)/$*.in.s
	$(LLVM)/llvm-mc -triple=mips -mcpu=mips1 -filetype=obj $(BUILD)/$*.in.s -o $(BUILD)/$*.o
	$(LLVM)/llvm-objcopy -O binary -j .text $(BUILD)/$*.o $@

test: all
	$(BUILD)/prom_test
	$(BUILD)/chips_test
	$(BUILD)/storage_test $(BUILD)
	$(BUILD)/machine_test $(BUILD)

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
