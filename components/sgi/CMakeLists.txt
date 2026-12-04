# Silicon Graphics' MIPS workstations (the IRIS Indigo R3000 first):
# platform independent; tests in test/
idf_component_register(SRCS "sgi.c"
                       INCLUDE_DIRS "include")
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -fjump-tables -ftree-switch-conversion)
