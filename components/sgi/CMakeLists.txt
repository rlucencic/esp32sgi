# Silicon Graphics' MIPS workstations (the IRIS Indigo R3000 first):
# platform independent; tests in test/, a runner without a window in host/.
# The CPU is components/mips, the SCC esp32emu's z8530, the SCSI targets esp32emu's scsi,
# the WD33C93A esp32emu's wd33c93
idf_component_register(SRCS "sgi.c" "ip12.c" "pit8254.c" "dp8573.c" "eeprom93cs56.c" "seeq8003.c" "escc.c" "sgikbd.c" "lg1.c" "sgi_drives.c" "sgi_storage.c" "irix_kernel.c"
                       INCLUDE_DIRS "include"
                       REQUIRES mips z8530 scsi wd33c93 diskspace dsp56k
                       LDFRAGMENTS linker.lf)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -fjump-tables -ftree-switch-conversion)
