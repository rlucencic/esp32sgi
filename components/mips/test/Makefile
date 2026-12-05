# The MIPS core's tests (make -C components/mips/test):
#   make            the library for the Python tests (ctypes)
#   make test       all of them: programs.py (assembled programs with exact
#                   results), roundtrip.py (the disassembler through LLVM's
#                   assembler), diff.py (random instructions against Unicorn;
#                   PYTHON must have unicorn: ~/.venvs/unicorn/bin/python)
MIPS    := ..
BUILD   := build
CFLAGS  := -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(MIPS)/include -I$(MIPS)
LLVM    ?= /usr/lib/llvm-18/bin
PYTHON  ?= $(HOME)/.venvs/unicorn/bin/python
SRCS    := shim.c $(MIPS)/mips.c $(MIPS)/mips_fpu.c $(MIPS)/mips_dis.c
HDRS    := $(MIPS)/include/mips.h $(MIPS)/mips_internal.h

all: $(BUILD)/libmipsshim.so

$(BUILD)/libmipsshim.so: $(SRCS) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -frounding-math -shared -fPIC $(SRCS) -lm -o $@

test: all
	$(PYTHON) -I programs.py --llvm $(LLVM) --lib $(BUILD)/libmipsshim.so
	$(PYTHON) -I roundtrip.py --llvm $(LLVM) --lib $(BUILD)/libmipsshim.so
	$(PYTHON) -I diff.py --lib $(BUILD)/libmipsshim.so

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
