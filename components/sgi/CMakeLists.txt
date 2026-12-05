# Silicon Graphics' MIPS workstations (the IRIS Indigo R3000 first):
# platform independent; tests in test/, a runner without a window in host/.
# The CPU is components/mips, the SCC esp32emu's z8530
idf_component_register(SRCS "sgi.c" "ip12.c" "pit8254.c" "dp8573.c" "eeprom93cs56.c" "wd33c93.c"
                       INCLUDE_DIRS "include"
                       REQUIRES mips z8530
                       LDFRAGMENTS linker.lf)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -fjump-tables -ftree-switch-conversion)
