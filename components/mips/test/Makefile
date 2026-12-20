# The MIPS core's tests (make -C components/mips/test):
#   make            the library for the Python tests (ctypes)
#   make test       all of them: programs.py (assembled programs with exact
#                   results), roundtrip.py (the disassembler through LLVM's
#                   assembler), diff.py (random instructions against Unicorn;
#                   PYTHON must have unicorn: ~/.venvs/unicorn/bin/python),
#                   jit_test (the translating core against the interpreter),
#                   rv_enc_check.py (rv.h against the GNU assembler)
MIPS    := ..
BUILD   := build
CFLAGS  := -O2 -g -Wall -Wextra -Wno-unused-parameter -I$(MIPS)/include -I$(MIPS)
LLVM    ?= /usr/lib/llvm-18/bin
PYTHON  ?= $(HOME)/.venvs/unicorn/bin/python
SRCS    := shim.c $(MIPS)/mips.c $(MIPS)/mips_wait.c $(MIPS)/mips_fpu.c $(MIPS)/mips_dis.c
HDRS    := $(MIPS)/include/mips.h $(MIPS)/mips_internal.h

all: $(BUILD)/libmipsshim.so $(BUILD)/jit_test $(BUILD)/rv_enc_test

# the translating core against the interpreter: RISC-V run through rvsim.c,
# every address in 32 bits (no position independence; rvsim.c keeps the
# heap low)
JIT_SRCS := jit_test.c rvsim.c $(MIPS)/mips.c $(MIPS)/mips_wait.c $(MIPS)/mips_fpu.c $(MIPS)/mips_dis.c \
            $(MIPS)/mips_jit.c $(MIPS)/mips_jit_rv.c
$(BUILD)/jit_test: $(JIT_SRCS) $(HDRS) $(MIPS)/mips_jit.h $(MIPS)/rv.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DMIPS_JIT -fno-pie -no-pie -frounding-math $(JIT_SRCS) -lm -o $@

# rv.h's encodings against the GNU assembler (rv_enc_check.py)
RVAS    ?= $(HOME)/.espressif/tools/riscv32-esp-elf/esp-14.2.0_20260121/riscv32-esp-elf/bin/riscv32-esp-elf-as
$(BUILD)/rv_enc_test: rv_enc_test.c $(MIPS)/rv.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) rv_enc_test.c -o $@

$(BUILD)/libmipsshim.so: $(SRCS) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -frounding-math -shared -fPIC $(SRCS) -lm -o $@

$(BUILD)/mips3_test: mips3_test.c $(filter-out shim.c,$(SRCS)) $(HDRS)
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -DMIPS_III $(filter %.c,$^) -lm -o $@

test: all $(BUILD)/mips3_test
	$(BUILD)/mips3_test
	$(PYTHON) -I programs.py --llvm $(LLVM) --lib $(BUILD)/libmipsshim.so
	$(PYTHON) -I roundtrip.py --llvm $(LLVM) --lib $(BUILD)/libmipsshim.so
	$(PYTHON) -I diff.py --lib $(BUILD)/libmipsshim.so
	$(BUILD)/jit_test 3000
	JIT_TEST_ARENA_KB=8192 $(BUILD)/jit_test 1000
	python3 -I rv_enc_check.py $(BUILD)/rv_enc_test $(RVAS)

clean:
	rm -rf $(BUILD)

.PHONY: all test clean
