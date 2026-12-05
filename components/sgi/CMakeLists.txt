# Silicon Graphics' MIPS workstations (the IRIS Indigo R3000 first):
# platform independent; tests in test/. The CPU is components/mips (wired in
# by phase 3; required now so the board's build compiles it)
idf_component_register(SRCS "sgi.c"
                       INCLUDE_DIRS "include"
                       REQUIRES mips)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -fjump-tables -ftree-switch-conversion)
