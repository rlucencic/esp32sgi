#pragma once

/*
 * SGI Indy (IP24 / IP22) workstation board, platform independent (no SDL,
 * no host calls; desktop-only, gated on MIPS_III):
 *   - MIPS R4600 / R4400 CPU (components/mips, MIPS III 64-bit)
 *   - MC (Memory Controller at 0x1FA00000): 4 DRAM banks at 0x08000000,
 *     low 512 KB vector alias at 0x00000000, RPSS 10 MHz counter, SYSID
 *   - HPC3 (0x1FB80000): SCSI0 DMA + WD33C93B (0x44000), Ethernet DMA +
 *     Seeq 8003 (0x54000), 93CS56 EEPROM (0x20008), HAL2 audio stubs
 *     (0x58000), DS1286 RTC+NVRAM (0x60000)
 *   - IOC2 (0x1FBD9800): Z85230 ESCC serial ports 1 & 2, 8042 PS/2
 *     keyboard & mouse controller, INT3 interrupt controller, 8254 PIT
 *   - Newport XL24 graphics (newport.h) at GIO64 slot 0 (0x1F0F0000)
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "mips.h"
#include "pit8254.h"
#include "eeprom93cs56.h"
#include "escc.h"
#include "wd33c93.h"
#include "seeq8003.h"
#include "newport.h"
#include "sgi.h"

#define IP22_BANKS          4
#define IP22_PROM_BYTES     (512 * 1024)
#define IP22_NVRAM_WORDS    128
#define IP22_ENET_MAX       1514

enum { IP22_PORT1, IP22_PORT2 };

typedef struct {
    uint8_t bank_mb[IP22_BANKS];    /* 0, 8, 16, 32 or 64 MB per bank */
    uint8_t *bank_ram[IP22_BANKS];  /* host-order 32-bit words (pa ^ 3) */
    const uint8_t *prom;            /* 512 KB big-endian boot PROM */
    void *cache_mem;                /* ip22_cache_bytes() */
    uint16_t *nvram;                /* 128 words for 93CS56 EEPROM */
    scsi_target_t *scsi[8];
    newport_t *gfx;                 /* Newport XL24 graphics (NULL = serial console) */
    void (*log)(void *ctx, const char *text);
    void (*serial_tx)(void *ctx, int line, uint8_t byte);
    int64_t (*time_now)(void *ctx);
    void (*net_send)(void *ctx, const uint8_t *frame, int len);
    uint8_t *net_buf;
    void *ctx;
} ip22_config_t;

typedef struct ip22 {
    mips_t cpu;
    ip22_config_t cfg;
    const sgi_model_info_t *info;
    uint32_t clk_us;

    /* MC (Memory Controller) */
    uint32_t mc[64];
    uint32_t mc_dma[32];            /* MC VDMA registers (0x1FA02000..0x1FA020FF, 8-byte stride) */
    uint32_t memcfg[2];
    uint8_t *unit[256];             /* 0x00000000..0x3FFFFFFF: 256 x 4 MB units */
    uint8_t unit_kind[256];
    uint32_t floating;

    /* IOC2 / INT3 */
    uint8_t local0_mask, local1_mask, map_mask0, map_mask1, int3_config;
    uint8_t local0, local1;
    bool timer[2];
    uint64_t timer_seen[2];
    pit8254_t pit;
    uint8_t ioc_panel;
    uint8_t ioc_write, ioc_reset;

    /* 8042 PS/2 keyboard & mouse controller */
    uint8_t kbd_status;
    uint8_t kbd_cmd_byte;
    uint8_t kbd_pending_cmd;
    uint8_t kbd_out_buf;
    bool kbd_out_aux;
    uint8_t kbd_q[64];
    uint8_t kbd_q_aux[64];
    uint8_t kbd_q_head, kbd_q_tail;

    /* HPC3 */
    uint32_t hpc_scsi_cbp, hpc_scsi_nbdp, hpc_scsi_bc, hpc_scsi_ctrl;
    uint32_t hpc_scsi_gio, hpc_scsi_dev, hpc_scsi_dmacfg, hpc_scsi_piocfg;
    uint32_t hpc_scsi1_cbp, hpc_scsi1_nbdp, hpc_scsi1_bc, hpc_scsi1_ctrl;
    uint32_t hpc_scsi1_gio, hpc_scsi1_dev, hpc_scsi1_dmacfg, hpc_scsi1_piocfg;
    uint32_t hpc_enet_rx_cbp, hpc_enet_rx_nbdp, hpc_enet_rx_bc, hpc_enet_rx_ctrl;
    uint32_t hpc_enet_tx_cbp, hpc_enet_tx_nbdp, hpc_enet_tx_bc, hpc_enet_tx_ctrl;
    uint32_t hpc_enet_reset, hpc_enet_dmacfg, hpc_enet_piocfg;
    uint32_t hpc_misc;
    uint8_t hpc_eeprom_reg;
    uint32_t hal2_regs[64];

    /* DS1286 RTC + 50-byte NVRAM */
    uint8_t ds1286[64];
    int64_t rtc_base_sec;
    uint64_t rtc_base_clk;

    /* Peripherals */
    eeprom93cs56_t eeprom;
    escc_t scc;                     /* Z85230 serial ports 1 (B) & 2 (A) */
    wd33c93_t scsi;                 /* WD33C93B SCSI0 (0x1FBC0000) */
    wd33c93_t scsi1;                /* WD33C93B SCSI1 (0x1FBC8000) */
    seeq8003_t seeq;                /* Seeq 8003 Ethernet */
    bool enet_pending;
    uint32_t enet_frame;
    uint32_t enet_frames;

    bool reset_pending;
    uint64_t resets;
    uint32_t logged;
} ip22_t;

bool ip22_memory_banks(unsigned mb, uint8_t bank_mb[IP22_BANKS]);
size_t ip22_cache_bytes(void);

void ip22_init(ip22_t *m, const ip22_config_t *cfg);
void ip22_reset(ip22_t *m);
void ip22_run(ip22_t *m, uint64_t target_clk);

bool ip22_serial_input(ip22_t *m, int line, uint8_t byte);
void ip22_ps2_key(ip22_t *m, uint8_t hid_usage, bool pressed);
void ip22_ps2_mouse(ip22_t *m, int dx, int dy, uint8_t buttons);
int ip22_net_receive(ip22_t *m, const uint8_t *frame, int len);

bool ip22_nvram_changed(ip22_t *m);
int ip22_peek(ip22_t *m, uint32_t addr);
void ip22_poke(ip22_t *m, uint32_t addr, uint8_t v);
