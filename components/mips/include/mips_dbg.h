#pragma once

#include "emudbg.h"

/* The MIPS adapter for emudbg (mips_dbg.c): core = mips_t *, the machine
 * provides peek and poke on emudbg_cpu_t
 */
extern const emudbg_arch_t emudbg_arch_mips;
