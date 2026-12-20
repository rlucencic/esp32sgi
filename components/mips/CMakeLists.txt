# A MIPS CPU (MIPS I with the R3000A's CP0 and the R3010 FPU first): platform
# independent; tests in test/
idf_component_register(SRCS "mips.c" "mips_wait.c" "mips_fpu.c" "mips_dis.c" "mips_dbg.c" "mips_jit.c" "mips_jit_rv.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_mm emudbg
                       LDFRAGMENTS linker.lf)

# The emulation loop: jump tables for the switches (the IDF turns them off
# for code that may run with the flash cache disabled; the emulation task
# never does). The FPU follows FCR31's rounding mode through <fenv.h>:
# -frounding-math keeps the compiler from assuming round-to-nearest.
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -fjump-tables -ftree-switch-conversion)
set_source_files_properties(mips_fpu.c PROPERTIES COMPILE_OPTIONS "-frounding-math")

# The translating core (docs/jit-design-2026-12-06.md): on for the Tab5, and
# for the components that call its hooks (the machine's DMA, its memory map)
target_compile_definitions(${COMPONENT_LIB} PUBLIC MIPS_JIT)
