/*
 * Nikon D850 (EXPEED 5 / E5) validation prototype machine.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * This is an *experimental validation prototype*, not a D850 emulator and
 * not a complete EXPEED 5 model.  It exists to answer a small, ordered set
 * of questions about a locally supplied, already decrypted b1330 module:
 *
 *   D0  does the image load at 0x10020000 (file 0 = VA 0x10020000) and
 *       start at the reset word 0x1037CBA8 with the expected CPU state?
 *   D1  what does the reset handler actually need from the boot ROM?
 *   D2  does the in-image init installer at 0x1037CE30 reach MMU enable
 *       and which registers does it program?
 *   D3  what is the first missing fixture after that point?
 *
 * The machine therefore favours *diagnostics* over plausible-looking data:
 * an unmodelled access is logged with PC/address/size/direction instead of
 * silently returning zero.  strict=on keeps the same window but records the
 * first access as "d850-strict:" and stops the run, so a strict run always
 * ends either at the assisted trampoline or at an explicit diagnostic.
 *
 * Inputs (nothing is downloaded or embedded):
 *   -kernel  FILE   the decrypted main image, normally b1330_131.bin
 *   -machine nikon-d850,payload=FILE,payload-base=0x10020000,entry=ADDR
 *
 * The default profile maps the payload into the flash window at 0x10020000
 * and enters the reset word.  The EXPEED-4 RAM window at 0x90000000 is used
 * only for the assisted stack and the halt trampoline.  See
 * nikon-d850-lab.h and ../evidence/bootrom-base.md.
 */

#include "qemu/osdep.h"

#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qemu/bswap.h"
#include "qemu/error-report.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "qemu/units.h"

#include "chardev/char-fe.h"
#include "exec/cpu-common.h"
#include "system/address-spaces.h"
#include "hw/arm/armv7m.h"
#include "hw/arm/machines-qom.h"
#include "hw/core/boards.h"
#include "hw/core/clock.h"
#include "hw/core/cpu.h"
#include "hw/core/loader.h"
#include "hw/core/qdev-clock.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/sysbus.h"
#include "hw/cpu/a9mpcore.h"
#include "hw/intc/arm_gic.h"
#include "qom/object.h"
#include "system/cpus.h"
#include "system/memory.h"
#include "system/reset.h"
#include "system/runstate.h"
#include "system/system.h"
#include "target/arm/cpu.h"
#include "target/arm/cpu-qom.h"

#include "nikon-d850-lab.h"

#define TYPE_NIKON_D850_MACHINE MACHINE_TYPE_NAME("nikon-d850")

/* qdev GPIO input order on every ARM CPU.  Kept local because the old
 * include/hw/arm/arm.h that carried this enum no longer exists. */
enum {
    D850_CPU_IRQ = 0,
    D850_CPU_FIQ,
    D850_CPU_VIRQ,
    D850_CPU_VFIQ,
};

struct D850IoStub;

typedef struct NikonD850MachineState {
    MachineState parent;
    MemoryRegion lowram;        /* vectors / boot globals at 0x0          */
    MemoryRegion halt;          /* return trampoline: fetch = clean exit   */
    MemoryRegion flash;         /* RAM-backed, read/write in this prototype */
    MemoryRegion auxram;        /* optional second RAM bank at 0x20000000  */
    MemoryRegion aux2;          /* optional handler RAM (E5: 0x40000000)  */
    MemoryRegion e6sram;        /* E6 boot SRAM at 0x04000000              */
    MemoryRegion e6stack;       /* E6 stacks at 0xC0000000                 */
    MemoryRegion probe;         /* catch-all diagnostic window             */
    MemoryRegion vbr;           /* virtual 0x40000000 boot-ROM window      */
    MemoryRegion uart;          /* candidate byte-register serial block    */
    MemoryRegion bootrom;       /* reconstructed 0x40000000 window         */
    MemoryRegion boottbl;       /* LPAE tables for the reconstructed ROM   */
    MemoryRegion bootarg;       /* 0x400E8450 boot-argument page           */
    MemoryRegion bootarg_hi;    /* 0x800E8450 alias after TTBR0_S mapping  */
    uint8_t bootarg_data[D850_BOOTARG_SIZE];
    MemoryRegion boottimer;     /* free-running counter for reset delays    */
    MemoryRegion bootstatus;    /* status bits for reset poll loops          */
    MemoryRegion bootpeer;      /* boot-ROM/CPU1 handshake page              */
    MemoryRegion bootstatus2;   /* 0x51100000 status/ack page               */
    MemoryRegion reg3000;       /* 0x30001000 register/tables block         */
    MemoryRegion regc011;       /* 0xC0110000 display/GPU register block    */
    MemoryRegion lowscratch;    /* 0x00700000 init scratch                  */
    MemoryRegion reg2e;         /* 0x2E000000 clock/PMU block               */
    MemoryRegion reset2110;     /* 0x21100000 reset display/clock poll page */
    MemoryRegion dram8000;      /* 0x80000000 DRAM/page tables/framebuffer  */
    MemoryRegion reg5430;       /* 0x54300000 LCD/clock register file       */
    MemoryRegion mbox;          /* optional shared-file mailbox (co-sim)    */
    char *mbox_path;            /* host path mapped by both co-sim sides    */
    ARMv7MState m4;             /* optional embedded M-core                 */
    MemoryRegion m4board, m4flash, m4sram, m4mbox, m4clk, m4cmd, m4scb;
    MemoryRegion m4probe;
    uint32_t m4scb_regs[0x100 / 4];
    char *mcore_path;
    uint8_t *mcore_image;
    gsize mcore_size;
    QEMUTimer *mbox_hook_timer;
    bool mbox_a_seen, mbox_m_seen;
    QEMUTimer *monitor_console_timer;
    bool monitor_console_done;

    CharFrontend chr;

    char *payload;
    char *flash_path;
    char *bootrom_path;         /* optional reconstructed 0x40000000 image */
    bool bootrom_tables;        /* install LPAE tables for bootrom_path     */
    bool bootrom_thumb;         /* set bit0 of the stage-2 hand-off literal */
    bool boot_context;          /* preset 0x400A761C for the stage-2 callback */
    bool watch;                 /* log writes in the 0x4007C000 bootrom page   */
    unsigned watch_events;      /* rate-limit counter for d850-watch lines     */
    uint8_t *bootrom_ram;       /* host pointer into the bootrom RAM           */
    MemoryRegion watch_mr;      /* write-watch overlay for that page           */
    bool readwatch;             /* log reads of the console object literal     */
    unsigned readwatch_events;  /* rate-limit counter for d850-readwatch lines */
    MemoryRegion readwatch_lo;  /* 4-byte read-watch at 0x40001F28             */
    MemoryRegion readwatch_hi;  /* 4-byte read-watch at 0x80001F28             */
    bool console;               /* fabricate console object + I/O stub         */
    char *console_input;        /* file with bytes to feed to the console      */
    MemoryRegion console_page;  /* 0x4007C000 shadow holding the two pointers  */
    MemoryRegion console_regs;  /* 0x400F0200 TX/RX registers                  */
    MemoryRegion console_lit1;  /* literal overlay at PA 0x80001F28            */
    MemoryRegion console_lit2;  /* literal overlay at PA 0x80028704            */
    MemoryRegion console_lit3;  /* literal overlay at PA 0x8002873C            */
    MemoryRegion console_lit4;  /* literal overlay at PA 0x80000A60            */
    MemoryRegion console_dev;   /* alias of [0x8007C3D0] at PA 0x800E8464      */
    MemoryRegion console_svc;   /* firmware dispatcher ptr at PA 0x8007C5D0    */
    uint32_t console_shadow[2]; /* {object ptr, service stub ptr}              */
    GByteArray *console_rx;     /* pending input bytes                         */
    unsigned con_events;        /* rate-limit counter for d850-con lines       */
    uint64_t bootrom_tables_base; /* default 0x40708000                     */
    uint64_t bootrom_arg;       /* value to place at [0x400E8450]          */
    uint32_t boottimer_count;   /* diagnostic free-running counter         */
    char *boot;                 /* "entry" (M0) or "stub" (M1)             */
    uint64_t entry;             /* UINT64_MAX means "use the inferred one" */
    uint64_t payload_base;      /* where the payload image is loaded        */
    uint64_t a1010_base;        /* where the a1010 module is mapped        */
    uint32_t a1010_size;        /* bytes actually loaded, 0 = none         */
    uint64_t flash_size;        /* flash window size (default 8 MiB)       */
    uint64_t auxram_size;       /* 0 = no bank at 0x20000000               */
    uint64_t aux2_base;         /* optional handler RAM base (0 = off)     */
    uint64_t aux2_size;         /* optional handler RAM size               */
    uint64_t mmu_table;         /* explicit identity-table address (0=auto)*/
    bool thumb_fix;             /* patch the bx literal to Thumb state     */
    bool vector_fix;            /* install a minimal ARM vector table      */
    uint64_t veneer_slot;       /* payload offset of one veneer to patch   */
    bool loader_copies;         /* apply the descriptor-table copy records */
    bool mmu_bringup;           /* emulate the missing boot-ROM MMU setup  */
    bool io_stub;               /* map A2/AD/AE/A340 register-block stubs  */
    bool e6_prep;               /* patch the D780 page table + map stacks  */
    bool vbr_on;                /* virtual 0x40000000 boot-ROM stubs       */
    bool e5_tables;             /* LPAE identity fixture for the E5 boot ROM */
    struct D850IoStub *io_blocks[4];
    uint64_t mpcore_base;       /* GIC/timers/watchdog block address       */
    bool strict;
    uint32_t uart_status;

    uint64_t probe_events;
    uint64_t uart_events;
    uint64_t a1010_io_events;

    /* Optional framebuffer dump path.  No address is guessed: the window is
     * inert until -machine lcd-base=... is supplied. */
    uint64_t lcd_base;
    uint32_t lcd_width;
    uint32_t lcd_height;
    uint32_t lcd_stride;
    char *lcd_format;
    char *lcd_out;
    QEMUTimer *lcd_timer;
    /* pool-end: value returned for the 0x4007C568 read (the block
     * allocator's pool end); stock boot compares it with [0x4007C564]
     * at 0x40017ECC and fails init_kernel when it is lower. */
    uint64_t pool_end;
    MemoryRegion pool_end_mr;
    /* disp_base: value served by the 0xFFD70000 register (used as a
     * memory pointer by the boot); 0 leaves the stock catch-all. */
    uint64_t disp_base;
    MemoryRegion disp_mr;
    uint64_t pool_cursor;
    MemoryRegion core_rel;
    /* 0x4007C5D4 is a service-request flag: the boot writes it and polls
     * until the service clears it.  Model a completion timer. */
    uint32_t svc_state;
    MemoryRegion svc_mr;
    QEMUTimer *svc_timer;
    /* Lazy console: the object/service pointers appear only when the
     * guest PC is inside the monitor window. */
    MemoryRegion lazy_obj;
    MemoryRegion lazy_svc;
    MemoryRegion periph5100;
    MemoryRegion periph5120;
    MemoryRegion periph512d;
    MemoryRegion doorbell;
    MemoryRegion doorbell_va;
    uint32_t doorbell_value;
    MemoryRegion heap_fixture;
    MemoryRegion heap_fixture_small;
    MemoryRegion svc_marker_sticky;
    MemoryRegion svc_bitmap_sticky;
    unsigned heap_fixture_reads;
    uint32_t heap_small_head;
    uint32_t heap_large_head;
    bool heap_small_live;
    bool heap_large_live;
    unsigned heap_fixture_node_index;
    MemoryRegion svc_table_probe;
    unsigned svc_table_probe_logs;
    MemoryRegion svc_hdr_probe;
    unsigned svc_hdr_probe_logs;
    MemoryRegion periph51a0;
    MemoryRegion periph5x;
    MemoryRegion periph5x_b;
} NikonD850MachineState;

DECLARE_INSTANCE_CHECKER(NikonD850MachineState, NIKON_D850_MACHINE,
                         TYPE_NIKON_D850_MACHINE)

static void d850_add_mcore(NikonD850MachineState *s);
static void d850_mbox_tick(void *opaque);
static void d850_monitor_console_tick(void *opaque);

/* ------------------------------------------------------------------ */
/* Diagnostics                                                         */
/* ------------------------------------------------------------------ */

static uint64_t d850_guest_pc(void)
{
    CPUState *cs = current_cpu;

    if (!cs) {
        return 0;
    }
    return ARM_CPU(cs)->env.regs[15];
}

/* True when the current instruction belongs to the a1010 module.  The M1
 * acceptance point is the first unmodelled access issued from this range:
 * b1010's own diagnostics are expected, a1010's are the next stage. */
static bool d850_pc_in_a1010(NikonD850MachineState *s)
{
    uint64_t pc = d850_guest_pc();

    return s->a1010_size != 0 &&
           pc >= s->a1010_base &&
           pc - s->a1010_base < s->a1010_size;
}

/*
 * One window, two contracts.  By default the access is logged and the guest
 * keeps running (the "collect a whole sequence" mode).  With strict=on the
 * first access is still logged -- but with the "d850-strict:" prefix, so the
 * address is not lost -- and the run is stopped instead of letting the guest
 * continue into an exception handler that could look like a clean return.
 */
static uint64_t d850_doorbell_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;

    return addr == 0 ? s->doorbell_value : 0;
}

static void d850_doorbell_write(void *opaque, hwaddr addr, uint64_t value,
                                unsigned size)
{
    NikonD850MachineState *s = opaque;

    if (addr == 0) {
        s->doorbell_value = value;
        info_report("d850-doorbell: pc=0x%08" PRIx64
                    " wr value=0x%08" PRIx64, d850_guest_pc(), value);
    }
}

static const MemoryRegionOps d850_doorbell_ops = {
    .read = d850_doorbell_read,
    .write = d850_doorbell_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static void d850_heap_node(NikonD850MachineState *s, uint32_t node,
                           uint32_t end)
{
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);

    stl_le_p(dram + node - 0x40000000 - 8, end);
    stl_le_p(dram + node - 0x40000000, node);
    stl_le_p(dram + node - 0x40000000 + 4, 0x400EA060);
    stl_le_p(dram + node - 0x40000000 + 8, node + 8);
    stl_le_p(dram + node - 0x40000000 + 0xC, node + 8);
}

static uint32_t d850_heap_fixture_next(NikonD850MachineState *s)
{
    uint32_t node;

    if (s->heap_fixture_node_index >= 8) {
        return 0;
    }
    /* The old stride (0x400EB000 + i*0x4000) put nodes 2 and 3 on top of
     * the service table (0x400F6CB0..0x400F8AB0); an allocation carved from
     * them was zeroed and wiped the entry marker (0x400F7674 = 0x103A49F0),
     * making service 0x28 fail.  Skip the table: continue at 0x400F9000. */
    node = s->heap_fixture_node_index < 2
        ? 0x400EB000 + s->heap_fixture_node_index * 0x4000
        : 0x400F9000 + (s->heap_fixture_node_index - 2) * 0x4000;
    s->heap_fixture_node_index++;
    d850_heap_node(s, node, node + 0x4000);
    info_report("nikon-d850: heap fixture serve 0x%08x", node);
    return node;
}

static uint64_t d850_heap_head_read(NikonD850MachineState *s, hwaddr addr,
                                    unsigned size, bool large)
{
    uint32_t *head = large ? &s->heap_large_head : &s->heap_small_head;
    bool *live = large ? &s->heap_large_live : &s->heap_small_live;
    uint32_t sentinel = 0x400EA060;

    if (!*live) {
        uint32_t node = d850_heap_fixture_next(s);

        if (!node) {
            return sentinel;
        }
        *head = node;
        *live = true;
    }
    info_report("heap %s head read addr=0x%" HWADDR_PRIx
                " size=%u head=0x%08x cpu=%u",
                large ? "large" : "small", addr, size, *head,
                current_cpu ? current_cpu->cpu_index : 99u);
    return *head;
}

static uint64_t d850_heap_small_read(void *opaque, hwaddr addr, unsigned size)
{
    return d850_heap_head_read(opaque, addr, size, false);
}

static uint64_t d850_heap_large_read(void *opaque, hwaddr addr, unsigned size)
{
    return d850_heap_head_read(opaque, addr, size, true);
}

static void d850_heap_head_write(NikonD850MachineState *s, hwaddr addr,
                                 uint64_t value, unsigned size, bool large)
{
    uint32_t *head = large ? &s->heap_large_head : &s->heap_small_head;
    bool *live = large ? &s->heap_large_live : &s->heap_small_live;

    info_report("heap %s head write addr=0x%" HWADDR_PRIx
                " size=%u value=0x%08" PRIx64 " cpu=%u",
                large ? "large" : "small", addr, size, value,
                current_cpu ? current_cpu->cpu_index : 99u);
    if (value == 0 || value == 0x400EA060 || value == 0x400EA064) {
        *head = 0;
        *live = false;
    } else {
        *head = (uint32_t)value;
        *live = true;
    }
}

static void d850_heap_small_write(void *opaque, hwaddr addr, uint64_t value,
                                  unsigned size)
{
    d850_heap_head_write(opaque, addr, value, size, false);
}

static void d850_heap_large_write(void *opaque, hwaddr addr, uint64_t value,
                                  unsigned size)
{
    d850_heap_head_write(opaque, addr, value, size, true);
}

static const MemoryRegionOps d850_heap_small_ops = {
    .read = d850_heap_small_read,
    .write = d850_heap_small_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static const MemoryRegionOps d850_heap_large_ops = {
    .read = d850_heap_large_read,
    .write = d850_heap_large_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static uint64_t d850_svc_marker_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);

    return ldl_le_p(dram + 0xF7674);
}

static void d850_svc_marker_write(void *opaque, hwaddr addr, uint64_t value,
                                  unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);

    /* A later heap allocation's zero-fill clears the service-table entry
     * marker at 0x400F7674.  Keep the marker sticky: ignore a zero write,
     * pass every other write through. */
    if ((uint32_t)value == 0) {
        return;
    }
    stl_le_p(dram + 0xF7674, (uint32_t)value);
}

static const MemoryRegionOps d850_svc_marker_ops = {
    .read = d850_svc_marker_read,
    .write = d850_svc_marker_write,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t d850_svc_bitmap_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);
    uint8_t *p = dram + 0xF52E0 + addr;

    switch (size) {
    case 1:
        return ldub_p(p);
    case 2:
        return lduw_le_p(p);
    default:
        return ldl_le_p(p);
    }
}

static void d850_svc_bitmap_write(void *opaque, hwaddr addr, uint64_t value,
                                  unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);
    uint8_t *p = dram + 0xF52E0 + addr;

    /* class-1 permission bitmap: 0x40021652 sets bit 0 (0x80), the alloc
     * zero-fill wipes it.  Keep set bits sticky. */
    if ((uint32_t)value == 0) {
        return;
    }
    switch (size) {
    case 1:
        *p = (uint8_t)value;
        break;
    case 2:
        stw_le_p(p, (uint16_t)value);
        break;
    default:
        stl_le_p(p, (uint32_t)value);
        break;
    }
}

static const MemoryRegionOps d850_svc_bitmap_ops = {
    .read = d850_svc_bitmap_read,
    .write = d850_svc_bitmap_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};


static uint64_t d850_svc_table_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);
    uint64_t value = 0;

    if (size <= sizeof(value)) {
        memcpy(&value, dram + 0xF6CB0 + addr, size);
    }
    if (addr >= 0x9C0 && addr < 0xA00 && s->svc_table_probe_logs++ < 200) {
        info_report("svc table read addr=0x%08" PRIx64
                    " va=0x%08" PRIx64 " value=0x%08" PRIx64
                    " size=%u pc=0x%08" PRIx64 " cpu=%u",
                    0x400F6CB0ULL + addr, 0x400F6CB0ULL + addr, value, size,
                    d850_guest_pc(),
                    current_cpu ? current_cpu->cpu_index : 99u);
    }
    return value;
}

static void d850_svc_table_write(void *opaque, hwaddr addr, uint64_t value,
                                 unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);

    if (size <= sizeof(value)) {
        memcpy(dram + 0xF6CB0 + addr, &value, size);
    }
    if (addr >= 0x9C0 && addr < 0xA00 && s->svc_table_probe_logs++ < 200) {
        info_report("svc table write addr=0x%08" PRIx64
                    " va=0x%08" PRIx64 " value=0x%08" PRIx64
                    " size=%u pc=0x%08" PRIx64 " cpu=%u",
                    0x400F6CB0ULL + addr, 0x400F6CB0ULL + addr, value, size,
                    d850_guest_pc(),
                    current_cpu ? current_cpu->cpu_index : 99u);
    }
}

static const MemoryRegionOps d850_svc_table_ops = {
    .read = d850_svc_table_read,
    .write = d850_svc_table_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static uint64_t d850_svc_hdr_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);
    uint64_t value = 0;

    if (size <= sizeof(value)) {
        memcpy(&value, dram + 0x7C6E8 + addr, size);
    }
    if (addr == 8 && current_cpu &&
        (uint32_t)ARM_CPU(current_cpu)->env.regs[0] == 0x28 &&
        s->svc_hdr_probe_logs++ < 200) {
        info_report("svc hdr read addr=0x%08" PRIx64
                    " va=0x%08" PRIx64 " value=0x%08" PRIx64
                    " size=%u pc=0x%08" PRIx64 " cpu=%u r0=0x%08x r4=0x%08x",
                    0x4007C6E8ULL + addr, 0x4007C6E8ULL + addr, value, size,
                    d850_guest_pc(),
                    current_cpu ? current_cpu->cpu_index : 99u,
                    current_cpu ? (uint32_t)ARM_CPU(current_cpu)->env.regs[0] : 0,
                    current_cpu ? (uint32_t)ARM_CPU(current_cpu)->env.regs[4] : 0);
    }
    return value;
}

static void d850_svc_hdr_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);

    if (size <= sizeof(value)) {
        memcpy(dram + 0x7C6E8 + addr, &value, size);
    }
    if (addr == 8 && current_cpu &&
        (uint32_t)ARM_CPU(current_cpu)->env.regs[0] == 0x28 &&
        s->svc_hdr_probe_logs++ < 200) {
        info_report("svc hdr write addr=0x%08" PRIx64
                    " va=0x%08" PRIx64 " value=0x%08" PRIx64
                    " size=%u pc=0x%08" PRIx64 " cpu=%u",
                    0x4007C6E8ULL + addr, 0x4007C6E8ULL + addr, value, size,
                    d850_guest_pc(),
                    current_cpu ? current_cpu->cpu_index : 99u);
    }
}

static const MemoryRegionOps d850_svc_hdr_ops = {
    .read = d850_svc_hdr_read,
    .write = d850_svc_hdr_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static uint64_t d850_probe_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;

    if (s->strict) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-strict: pc=0x%08" PRIx64
                      " rd addr=0x%08" HWADDR_PRIx " size=%u"
                      " (first unmodelled access, stopping)\n",
                      d850_guest_pc(), addr, size);
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
        return 0;
    }

    if (d850_pc_in_a1010(s)) {
        if (s->a1010_io_events < 64 || (s->a1010_io_events % 1024) == 0) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "d850-a1010-io: pc=0x%08" PRIx64
                          " rd addr=0x%08" HWADDR_PRIx " size=%u"
                          " (unmodelled read from a1010, returning 0)\n",
                          d850_guest_pc(), addr, size);
        }
        s->a1010_io_events++;
        return 0;
    }

    if (s->probe_events < 512 || (s->probe_events % 4096) == 0) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-probe: pc=0x%08" PRIx64
                      " rd addr=0x%08" HWADDR_PRIx " size=%u"
                      " (unmodelled read, returning 0)\n",
                      d850_guest_pc(), addr, size);
    }
    s->probe_events++;
    return 0;
}

static void d850_probe_write(void *opaque, hwaddr addr, uint64_t value,
                             unsigned size)
{
    NikonD850MachineState *s = opaque;

    if (s->strict) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-strict: pc=0x%08" PRIx64
                      " wr addr=0x%08" HWADDR_PRIx " size=%u value=0x%08" PRIx64
                      " (first unmodelled access, stopping)\n",
                      d850_guest_pc(), addr, size, value);
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
        return;
    }

    if (d850_pc_in_a1010(s)) {
        if (s->a1010_io_events < 64 || (s->a1010_io_events % 1024) == 0) {
            qemu_log_mask(LOG_GUEST_ERROR,
                          "d850-a1010-io: pc=0x%08" PRIx64
                          " wr addr=0x%08" HWADDR_PRIx " size=%u value=0x%08"
                          PRIx64 " (unmodelled write from a1010)\n",
                          d850_guest_pc(), addr, size, value);
        }
        s->a1010_io_events++;
        return;
    }

    if (s->probe_events < 512 || (s->probe_events % 4096) == 0) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-probe: pc=0x%08" PRIx64
                      " wr addr=0x%08" HWADDR_PRIx " size=%u value=0x%08" PRIx64
                      " (unmodelled write)\n",
                      d850_guest_pc(), addr, size, value);
    }
    s->probe_events++;
}

/*
 * The boot monitor keeps its control block in the 0x4007Cxxx page of the
 * reconstructed window: 0x4007C3B8 is the shell command table, 0x4007C3D0 the
 * console object pointer (NULL in the image, which is why putc/getc return -1
 * and the shell spins at 0x40002302) and 0x4007C5D0 the service dispatch slot
 * used by 0x40028868.  The page is RAM, so guest writes are invisible to the
 * unmodelled-access probe; this overlay forwards reads/writes to the same RAM
 * and logs the writes with the guest PC.
 */
#define D850_WATCH_BASE 0x4007C000
#define D850_WATCH_SIZE 0x1000
#define D850_WATCH_OFF  (D850_WATCH_BASE - D850_BOOTROM_BASE)

static bool d850_watch_hot(uint64_t va)
{
    return (va >= 0x4007C3B8 && va < 0x4007C3C4) ||   /* shell table[0]   */
           (va >= 0x4007C3D0 && va < 0x4007C3D4) ||   /* console object   */
           (va >= 0x4007C5D0 && va < 0x4007C5D4);     /* service slot     */
}

static uint64_t d850_watch_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint64_t value = 0;

    memcpy(&value, s->bootrom_ram + D850_WATCH_OFF + addr, size);
    return value;
}

static void d850_watch_write(void *opaque, hwaddr addr, uint64_t value,
                             unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint64_t va = D850_WATCH_BASE + addr;
    uint64_t pc = d850_guest_pc();

    memcpy(s->bootrom_ram + D850_WATCH_OFF + addr, &value, size);

    /* pc=0 is the rom loader filling the window at machine reset. */
    if (pc != 0 && s->watch_events < 8192) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-watch: pc=0x%08" PRIx64
                      " wr addr=0x%08" PRIx64 " size=%u value=0x%08" PRIx64
                      "%s\n", pc, va, size, value,
                      d850_watch_hot(va) ? "  <-- hot" : "");
    }
    s->watch_events++;
}

static const MemoryRegionOps d850_watch_ops = {
    .read = d850_watch_read,
    .write = d850_watch_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
    .impl.min_access_size = 1,
    .impl.max_access_size = 8,
};

/* 4-byte read watch at the console-object literal.  This answers whether the
 * guest reads PA 0x40001F28 (bootrom RAM) or PA 0x80001F28 (DRAM alias). */
#define D850_READWATCH_VA 0x40001F28u
#define D850_READWATCH_OFF (D850_READWATCH_VA - D850_BOOTROM_BASE)

static void d850_readwatch_log(NikonD850MachineState *s, const char *which,
                               uint64_t va, uint64_t value)
{
    uint64_t pc = d850_guest_pc();

    if (pc != 0 && s->readwatch_events < 8192) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-readwatch: pc=0x%08" PRIx64 " %s"
                      " addr=0x%08" PRIx64 " value=0x%08" PRIx64 "\n",
                      pc, which, va, value);
    }
    s->readwatch_events++;
}

static uint64_t d850_readwatch_lo_read(void *opaque, hwaddr addr,
                                       unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint64_t value = 0;

    memcpy(&value, s->bootrom_ram + D850_READWATCH_OFF + addr, size);
    d850_readwatch_log(s, "lo", D850_READWATCH_VA + addr, value);
    return value;
}

static void d850_readwatch_lo_write(void *opaque, hwaddr addr,
                                    uint64_t value, unsigned size)
{
    NikonD850MachineState *s = opaque;

    memcpy(s->bootrom_ram + D850_READWATCH_OFF + addr, &value, size);
}

static const MemoryRegionOps d850_readwatch_lo_ops = {
    .read = d850_readwatch_lo_read,
    .write = d850_readwatch_lo_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static uint64_t d850_readwatch_hi_read(void *opaque, hwaddr addr,
                                       unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->dram8000);
    uint64_t value = 0;

    memcpy(&value, ram + 0x1F28 + addr, size);
    d850_readwatch_log(s, "hi", 0x80001F28u + addr, value);
    return value;
}

static void d850_readwatch_hi_write(void *opaque, hwaddr addr,
                                    uint64_t value, unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint8_t *ram = memory_region_get_ram_ptr(&s->dram8000);

    memcpy(ram + 0x1F28 + addr, &value, size);
}

static const MemoryRegionOps d850_readwatch_hi_ops = {
    .read = d850_readwatch_hi_read,
    .write = d850_readwatch_hi_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

/*
 * Fabricated console (console=on).
 *
 * The boot monitor's console stack is dead because two pointers are zero:
 *   0x4007C3D0 -> console object, object[+4] = device handle
 *   0x4007C5D0 -> device I/O entry called by 0x40028708 (write, opcode
 *                 0x80840400) and 0x400286D0 (read, opcode 0x80830400) with
 *                 r0 = {handle, len, buf, consumed_ptr}, r1 = opcode,
 *                 r2 = caller LR, return 0 on success.
 *
 * This option presets both: a shadow page at 0x4007C000 returns the two
 * pointers while forwarding every other byte to the real bootrom RAM, a small
 * ARM stub at 0x400F0000 implements the ABI against TX/RX registers at
 * 0x400F0200/04/08, and the object lives at 0x400F0100.  Input bytes come from
 * the file named by console-input-file; output goes to the machine's serial
 * chardev.
 *
 * STATUS (2026-11-29): experimental.  The object, stub and registers are
 * installed and a machine-side read of 0x4007C3D0 returns the object pointer,
 * but the guest's putc/getc never consume them: a poison value written to the
 * 0x40001F28 literal is not read at all, and the stub at 0x400F0000 is never
 * executed.  The open question is which physical address the payload's MMU
 * maps 0x4007C3D0 / 0x40001F28 to (M1's TTBR1 maps 0x40000000 to 0x80000000),
 * i.e. whether the guest runs a second copy of the window in DRAM.
 */
#define D850_CONSOLE_PAGE      0x4007C000
#define D850_CONSOLE_PAGE_SIZE 0x1000
#define D850_CONSOLE_OBJ_OFF   0x3D0
#define D850_CONSOLE_SVC_OFF   0x5D0
#define D850_CONSOLE_STUB      0x400F0000
#define D850_CONSOLE_OBJ       0x400F0100
#define D850_CONSOLE_TX        0x400F0200
#define D850_CONSOLE_RXSTAT    0x400F0204
#define D850_CONSOLE_RXDATA    0x400F0208
#define D850_CONSOLE_SLOTS     0x400F0300
/* Real reset runs the 0x40000000 window from the PA 0x80000000 alias. */
#define D850_CONSOLE_DRAM_BASE 0x80000000
#define D850_CONSOLE_STUB_PA   (D850_CONSOLE_DRAM_BASE + 0x000F0000)
#define D850_CONSOLE_OBJ_PA    (D850_CONSOLE_DRAM_BASE + 0x000F0100)
#define D850_CONSOLE_TX_PA     (D850_CONSOLE_DRAM_BASE + 0x000F0200)
#define D850_CONSOLE_SLOTS_PA  (D850_CONSOLE_DRAM_BASE + 0x000F0300)
#define D850_CONSOLE_LIT1_PA   (D850_CONSOLE_DRAM_BASE + 0x00001F28)
#define D850_CONSOLE_LIT2_PA   (D850_CONSOLE_DRAM_BASE + 0x00028704)
#define D850_CONSOLE_LIT3_PA   (D850_CONSOLE_DRAM_BASE + 0x0002873C)

/* Assembled with arm-none-eabi-as (see docs/console.md). */
static const uint8_t d850_console_stub[] = {
    0xf0, 0x41, 0x2d, 0xe9, 0x00, 0x40, 0xa0, 0xe1, 0x04, 0x50, 0x94, 0xe5,
    0x08, 0x60, 0x94, 0xe5, 0x00, 0x80, 0xa0, 0xe3, 0x54, 0x70, 0x9f, 0xe5,
    0x07, 0x00, 0x51, 0xe1, 0x07, 0x00, 0x00, 0x0a, 0x00, 0x00, 0x55, 0xe3,
    0x0d, 0x00, 0x00, 0xda, 0x01, 0x00, 0xd6, 0xe4, 0x40, 0x70, 0x9f, 0xe5,
    0x00, 0x00, 0xc7, 0xe5, 0x01, 0x80, 0x88, 0xe2, 0x01, 0x50, 0x55, 0xe2,
    0xf7, 0xff, 0xff, 0xea, 0x30, 0x70, 0x9f, 0xe5, 0x00, 0x00, 0x97, 0xe5,
    0x00, 0x00, 0x50, 0xe3, 0x03, 0x00, 0x00, 0x0a, 0x24, 0x70, 0x9f, 0xe5,
    0x00, 0x00, 0xd7, 0xe5, 0x00, 0x00, 0xc6, 0xe5, 0x01, 0x80, 0xa0, 0xe3,
    0x0c, 0x00, 0x94, 0xe5, 0x00, 0x80, 0x80, 0xe5, 0x00, 0x00, 0xa0, 0xe3,
    0xf0, 0x81, 0xbd, 0xe8, 0x00, 0x04, 0x83, 0x80, 0x00, 0x02, 0x0f, 0x40,
    0x04, 0x02, 0x0f, 0x40, 0x08, 0x02, 0x0f, 0x40,
};

static uint64_t d850_console_reg_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;

    if (addr == 4) {                       /* status: input pending? */
        unsigned pending = s->console_rx && s->console_rx->len > 0;

        if (s->con_events < 12) {
            qemu_log_mask(LOG_GUEST_ERROR, "d850-con: rd rxstat -> %u\n",
                          pending);
        }
        s->con_events++;
        return pending;
    }
    if (addr == 8) {                       /* data */
        uint8_t c = 0;

        if (s->console_rx && s->console_rx->len > 0) {
            c = s->console_rx->data[0];
            g_byte_array_remove_index(s->console_rx, 0);
        }
        if (s->con_events < 12) {
            qemu_log_mask(LOG_GUEST_ERROR, "d850-con: rd rxdata -> 0x%02x\n",
                          c);
        }
        s->con_events++;
        return c;
    }
    return 0;
}

static void d850_console_reg_write(void *opaque, hwaddr addr, uint64_t value,
                                   unsigned size)
{
    NikonD850MachineState *s = opaque;

    if (addr == 0) {                       /* TX data */
        uint8_t c = value;

        if (s->con_events < 12) {
            qemu_log_mask(LOG_GUEST_ERROR, "d850-con: tx 0x%02x\n", c);
        }
        s->con_events++;
        qemu_chr_fe_write_all(&s->chr, &c, 1);
    }
}

static const MemoryRegionOps d850_console_reg_ops = {
    .read = d850_console_reg_read,
    .write = d850_console_reg_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static int d850_serial_can_read(void *opaque)
{
    return 1;
}

static void d850_serial_read(void *opaque, const uint8_t *buf, int size)
{
    NikonD850MachineState *s = opaque;

    if (!s->console_rx) {
        s->console_rx = g_byte_array_new();
    }
    g_byte_array_append(s->console_rx, buf, size);
}

static void d850_serial_event(void *opaque, QEMUChrEvent event)
{
}

/* The guest copies the 0x40000000 window into DRAM after machine init, so a
 * plain write to PA 0x80001F28 is overwritten.  These 4-byte overlays make the
 * console literals read as our slot pointers regardless of that copy. */
static uint64_t d850_console_lit1_read(void *opaque, hwaddr addr,
                                       unsigned size)
{
    return D850_CONSOLE_SLOTS;
}

static void d850_console_lit_write(void *opaque, hwaddr addr,
                                   uint64_t value, unsigned size)
{
}

static const MemoryRegionOps d850_console_lit1_ops = {
    .read = d850_console_lit1_read,
    .write = d850_console_lit_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static uint64_t d850_console_lit2_read(void *opaque, hwaddr addr,
                                       unsigned size)
{
    return D850_CONSOLE_SLOTS + 4;
}

static const MemoryRegionOps d850_console_lit2_ops = {
    .read = d850_console_lit2_read,
    .write = d850_console_lit_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

/* 0x40000A60 is the literal the boot code loads into r5 before reading the
 * console-object pointer; point it at the canonical 0x4007C3D0 slot. */
static uint64_t d850_console_lit4_read(void *opaque, hwaddr addr,
                                       unsigned size)
{
    return 0x4007C3D0;
}

static const MemoryRegionOps d850_console_lit4_ops = {
    .read = d850_console_lit4_read,
    .write = d850_console_lit_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

/* b1330 0x117B30A0 does: [0x4007C5D0] = 0x400288F8.  That dispatcher
 * indexes the table at 0x103A4FA0; use the firmware's own pointer. */
#define D850_CONSOLE_SVC 0x400288F8

static uint64_t d850_console_svc_read(void *opaque, hwaddr addr,
                                      unsigned size)
{
    return D850_CONSOLE_SVC;
}

static const MemoryRegionOps d850_console_svc_ops = {
    .read = d850_console_svc_read,
    .write = d850_console_lit_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static const MemoryRegionOps d850_probe_ops = {
    .read = d850_probe_read,
    .write = d850_probe_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
    .impl.min_access_size = 1,
    .impl.max_access_size = 8,
};

/*
 * Diagnostic free-running counter for the reset delay loops.  The real reset
 * polls [0x51340008] until it advances by >0x30 then >0x18; returning a
 * monotonically increasing value lets those loops terminate without claiming
 * to model the real timer.
 */
static uint64_t d850_boottimer_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;

    if (addr == 8 && size == 4) {
        s->boottimer_count += 0x40;
        return s->boottimer_count;
    }
    return 0;
}

static void d850_boottimer_write(void *opaque, hwaddr addr, uint64_t value,
                                 unsigned size)
{
}

static const MemoryRegionOps d850_boottimer_ops = {
    .read = d850_boottimer_read,
    .write = d850_boottimer_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

/*
 * Status bits for the reset path's poll loops.  The stock code waits for
 * bit31 at 0x5400101c/20/24/2c/30/34 before continuing; the real device sets
 * these when its block is ready.  Returning 0x80000000 only satisfies the
 * handshake, it does not model the block.
 */
static uint64_t d850_bootstatus_read(void *opaque, hwaddr addr, unsigned size)
{
    /* GDU/display status: most polls want a ready/ones bit, but the reset
     * path at 0x1037F34C waits for bit0 of 0x54007D00 to be clear. */
    /* 0x21100D00 virtual maps to the display/clock status page; the reset
     * loop waits for bit0 of physical 0x54000D00 to be clear. */
    if (addr == 0xD00 || addr == 0x7D00) {
        return 0;
    }
    return 0xffffffffu;
}

static void d850_bootstatus_write(void *opaque, hwaddr addr, uint64_t value,
                                  unsigned size)
{
}

static const MemoryRegionOps d850_bootstatus_ops = {
    .read = d850_bootstatus_read,
    .write = d850_bootstatus_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

/*
 * The stock reset writes zero to 0x800E845C/0x800E8460, then waits for a
 * peer (boot ROM or the second core) to publish non-zero values.  This page
 * answers the read side with 1 and ignores writes, so the handshake completes
 * without claiming to model the peer.
 */
static uint64_t d850_bootpeer_read(void *opaque, hwaddr addr, unsigned size)
{
    if (addr == 0x45c || addr == 0x460) {
        return 1;
    }
    return 0;
}

static void d850_bootpeer_write(void *opaque, hwaddr addr, uint64_t value,
                                unsigned size)
{
}

/*
 * Diagnostic page for the real reset's 0x21100D00 poll.  Logs the access and
 * returns zero (bit0 clear), so a "wait until clear" loop can proceed; if the
 * log stays empty, the code is polling a different address.
 */
static uint64_t d850_reset2110_read(void *opaque, hwaddr addr, unsigned size)
{
    info_report("d850-reset2110: pc=0x%08" PRIx64
                " rd addr=0x%08" HWADDR_PRIx " size=%u",
                d850_guest_pc(), addr, size);
    return 0;
}

static void d850_reset2110_write(void *opaque, hwaddr addr, uint64_t value,
                                 unsigned size)
{
    info_report("d850-reset2110: pc=0x%08" PRIx64
                " wr addr=0x%08" HWADDR_PRIx " size=%u value=0x%08" PRIx64,
                d850_guest_pc(), addr, size, value);
}

static const MemoryRegionOps d850_reset2110_ops = {
    .read = d850_reset2110_read,
    .write = d850_reset2110_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

static const MemoryRegionOps d850_bootpeer_ops = {
    .read = d850_bootpeer_read,
    .write = d850_bootpeer_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

/* RAM-backed boot-arg page, with diagnostic logging for the 0x400E8450 slot. */
static uint64_t d850_bootarg_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint64_t value = 0;

    if (addr + size <= D850_BOOTARG_SIZE) {
        memcpy(&value, s->bootarg_data + addr, size);
    }
    if (addr == D850_BOOTARG_SLOT) {
        info_report("d850-bootarg: pc=0x%08" PRIx64
                    " rd slot value=0x%08" PRIx64,
                    d850_guest_pc(), value);
    }
    return value;
}

static void d850_bootarg_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned size)
{
    NikonD850MachineState *s = opaque;

    if (addr + size <= D850_BOOTARG_SIZE) {
        memcpy(s->bootarg_data + addr, &value, size);
    }
    if (addr == D850_BOOTARG_SLOT) {
        info_report("d850-bootarg: pc=0x%08" PRIx64
                    " wr slot value=0x%08" PRIx64,
                    d850_guest_pc(), value);
    }
}

static bool d850_at_monitor(void)
{
    uint64_t pc = d850_guest_pc();

    /* putc/getc (0x40001E..), the service wrappers (0x400286..) and the
     * monitor itself (0x40002...).  Other code that inspects [0x4007C3D0]
     * (registration paths at 0x400009xx, 0x400175xx) still sees 0, so the
     * boot path is not diverted. */
    if (pc >= 0x40001e00 && pc < 0x40001f80) {
        return true;
    }
    if (pc >= 0x40028600 && pc < 0x40028800) {
        return true;
    }
    return pc >= 0x40002000 && pc < 0x40003000;
}

static uint64_t d850_lazy_obj_read(void *opaque, hwaddr addr, unsigned size)
{
    return d850_at_monitor() ? D850_CONSOLE_OBJ : 0;
}

static uint64_t d850_lazy_svc_read(void *opaque, hwaddr addr, unsigned size)
{
    return d850_at_monitor() ? D850_CONSOLE_STUB : 0;
}

static const MemoryRegionOps d850_lazy_obj_ops = {
    .read = d850_lazy_obj_read,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static const MemoryRegionOps d850_lazy_svc_ops = {
    .read = d850_lazy_svc_read,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void d850_svc_ack(void *opaque)
{
    NikonD850MachineState *s = opaque;

    s->svc_state = 0;
}

static uint64_t d850_svc_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;

    return s->svc_state;
}

static void d850_svc_write(void *opaque, hwaddr addr, uint64_t value,
                           unsigned size)
{
    NikonD850MachineState *s = opaque;

    s->svc_state = value & 0xffffffffu;
    if (s->svc_state) {
        /* Complete the request one millisecond later (virtual clock). */
        timer_mod(s->svc_timer,
                  qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000000);
    }
}

static const MemoryRegionOps d850_svc_ops = {
    .read = d850_svc_read,
    .write = d850_svc_write,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static uint64_t d850_pool_end_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;

    return s->pool_end & 0xffffffffu;
}

static uint64_t d850_disp_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;

    qemu_log_mask(LOG_GUEST_ERROR,
                  "d850-disp: rd addr=0x%08" PRIx64 " -> 0x%08" PRIx64 "\n",
                  (uint64_t)addr, s->disp_base & 0xffffffffu);
    return s->disp_base & 0xffffffffu;
}

static void d850_disp_write(void *opaque, hwaddr addr, uint64_t value,
                            unsigned size)
{
    NikonD850MachineState *s = opaque;

    qemu_log_mask(LOG_GUEST_ERROR,
                  "d850-disp: wr addr=0x%08" PRIx64 " val=0x%08" PRIx64 "\n",
                  (uint64_t)addr, value & 0xffffffffu);
    s->disp_base = value & 0xffffffffu;
}

static const MemoryRegionOps d850_disp_ops = {
    .read = d850_disp_read,
    .write = d850_disp_write,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static const MemoryRegionOps d850_pool_end_ops = {
    .read = d850_pool_end_read,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static const MemoryRegionOps d850_bootarg_ops = {
    .read = d850_bootarg_read,
    .write = d850_bootarg_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

/* ------------------------------------------------------------------ */
/* EXPEED 4 register-block stub (diagnostic)                            */
/* ------------------------------------------------------------------ */
/*
 * The older EXPEED-4 prototype's reset handler (and the D3300 one) touches
 * A2/AD/AE/A340 blocks that are not documented yet.  `io-stub=on` maps them
 * as simple register files and reports 0xAE00060C as ready, which is the bit
 * that handler polls 8048 times.  D850 defaults do not enable this; it is
 * scaffolding for cross-model tracing, not a model of the hardware.
 */
typedef struct D850IoStub {
    MemoryRegion mr;
    uint64_t base;
    uint32_t size;
    uint32_t *regs;
} D850IoStub;

static uint64_t d850_io_stub_read(void *opaque, hwaddr addr, unsigned size)
{
    D850IoStub *s = opaque;

    if (s->base + addr == D850_IO_AE_READY) {
        return 1;
    }
    if (addr + size > s->size) {
        return 0;
    }
    return s->regs[addr >> 2];
}

static void d850_io_stub_write(void *opaque, hwaddr addr, uint64_t value,
                               unsigned size)
{
    D850IoStub *s = opaque;

    if (addr + size > s->size) {
        return;
    }
    s->regs[addr >> 2] = (uint32_t)value;
}

static const MemoryRegionOps d850_io_stub_ops = {
    .read = d850_io_stub_read,
    .write = d850_io_stub_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
};

/* ------------------------------------------------------------------ */
/* Optional framebuffer dump                                           */
/* ------------------------------------------------------------------ */
/*
 * A host-side observation tool, not a display model.  It reads the
 * configured window from guest RAM and writes a PPM.  The window is inert
 * until -machine lcd-base=... is supplied, so no framebuffer address is
 * guessed.  Once G1 of docs/gui-cmos.md observes the real address and
 * format, only the machine options change.
 */

static void d850_lcd_dump(NikonD850MachineState *s)
{
    MachineState *machine = MACHINE(s);
    uint32_t bpp, stride, x, y;
    uint64_t size;
    uint8_t *ram, *row;
    FILE *f;

    if (!s->lcd_base || !s->lcd_out || !s->lcd_format) {
        return;
    }
    if (s->lcd_width == 0 || s->lcd_height == 0 ||
        s->lcd_width > 4096 || s->lcd_height > 4096) {
        return;
    }

    if (!strcmp(s->lcd_format, "rgb565")) {
        bpp = 2;
    } else if (!strcmp(s->lcd_format, "rgb888")) {
        bpp = 3;
    } else {
        bpp = 4;
    }
    stride = s->lcd_stride ? s->lcd_stride : s->lcd_width * bpp;
    size = (uint64_t)stride * s->lcd_height;
    if (s->lcd_base < D850_RAM_BASE || size > machine->ram_size ||
        s->lcd_base - D850_RAM_BASE > machine->ram_size - size) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-lcd: window 0x%08" PRIx64
                      " (%" PRIu64 " bytes) is outside the RAM window\n",
                      s->lcd_base, size);
        return;
    }

    ram = memory_region_get_ram_ptr(machine->ram) +
          (s->lcd_base - D850_RAM_BASE);
    f = fopen(s->lcd_out, "wb");
    if (!f) {
        qemu_log_mask(LOG_GUEST_ERROR, "d850-lcd: cannot open '%s'\n",
                      s->lcd_out);
        return;
    }
    fprintf(f, "P6\n%u %u\n255\n", s->lcd_width, s->lcd_height);
    for (y = 0; y < s->lcd_height; y++) {
        row = ram + (uint64_t)y * stride;
        for (x = 0; x < s->lcd_width; x++) {
            uint8_t rgb[3];

            if (bpp == 2) {
                uint16_t v = row[x * 2] | (row[x * 2 + 1] << 8);
                rgb[0] = (uint8_t)(((v >> 11) & 0x1f) * 255 / 31);
                rgb[1] = (uint8_t)(((v >> 5) & 0x3f) * 255 / 63);
                rgb[2] = (uint8_t)((v & 0x1f) * 255 / 31);
            } else if (bpp == 3) {
                const uint8_t *p = row + x * 3;
                rgb[0] = p[0];
                rgb[1] = p[1];
                rgb[2] = p[2];
            } else {
                /* little-endian ARGB8888: memory order B, G, R, A */
                const uint8_t *p = row + x * 4;
                rgb[0] = p[2];
                rgb[1] = p[1];
                rgb[2] = p[0];
            }
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
    qemu_log_mask(LOG_GUEST_ERROR,
                  "d850-lcd: dumped %ux%u (%s, stride %u) from 0x%08" PRIx64
                  " to %s\n", s->lcd_width, s->lcd_height, s->lcd_format,
                  stride, s->lcd_base, s->lcd_out);
}

static void d850_lcd_tick(void *opaque)
{
    NikonD850MachineState *s = opaque;

    d850_lcd_dump(s);
    timer_mod(s->lcd_timer,
              qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 2000);
}

/* ------------------------------------------------------------------ */
/* Return trampoline                                                   */
/* ------------------------------------------------------------------ */
/*
 * The inferred entry is a called function.  The assisted startup gives it
 * LR = D850_HALT_TRAMPOLINE; when it returns, the fetch from this
 * four-byte window is both the "entry finished" evidence and a clean
 * shutdown request, so a run terminates instead of spinning.
 *
 * A fault, however, enters the guest vector table (all zeros here), slides
 * through low memory and can reach the same 0xFF0 window from abort mode
 * with SP=0.  That would look exactly like a successful M0, so the state is
 * checked and recorded explicitly.
 */

static bool d850_halt_state_is_clean(NikonD850MachineState *s, ARMCPU *cpu)
{
    MachineState *machine = MACHINE(s);
    uint32_t expected_sp = (uint32_t)(D850_RAM_BASE + machine->ram_size - 0x100);
    uint32_t mode = cpu->env.uncached_cpsr & CPSR_M;

    return mode == ARM_CPU_MODE_SVC &&
           cpu->env.regs[14] == (uint32_t)D850_HALT_TRAMPOLINE &&
           cpu->env.regs[13] == expected_sp;
}

static uint64_t d850_halt_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;

    d850_lcd_dump(s);
    if (current_cpu) {
        ARMCPU *cpu = ARM_CPU(current_cpu);
        bool clean = d850_halt_state_is_clean(s, cpu);
        uint32_t mode = cpu->env.uncached_cpsr & CPSR_M;

        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-halt: pc=0x%08" PRIx64
                      " r0=0x%08" PRIx32 " r1=0x%08" PRIx32
                      " sp=0x%08" PRIx32 " lr=0x%08" PRIx32
                      " return_ok=%s mode=0x%02" PRIx32 " %s\n",
                      d850_guest_pc(),
                      cpu->env.regs[0], cpu->env.regs[1],
                      cpu->env.regs[13], cpu->env.regs[14],
                      clean ? "true" : "false", mode,
                      clean ? "firmware returned to the assisted trampoline"
                            : "unexpected state (exception or wild branch "
                              "reached the trampoline)");
    } else {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-halt: firmware returned to the assisted trampoline\n");
    }
    qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
    return 0;
}

static void d850_halt_write(void *opaque, hwaddr addr, uint64_t value,
                            unsigned size)
{
    d850_halt_read(opaque, addr, size);
}

static const MemoryRegionOps d850_halt_ops = {
    .read = d850_halt_read,
    .write = d850_halt_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

/* ------------------------------------------------------------------ */
/* Candidate serial block                                              */
/* ------------------------------------------------------------------ */
/*
 * The driver slice at file offset 0x27CC00..0x27D304 reaches a byte-wide
 * register block at 0x80005010..0x80005014.  We model the smallest useful
 * contract: a TX byte at +0x10, a status byte at +0x11, and a second
 * status/control byte at +0x14.  Everything else is logged and returns
 * zero.  A wrong decode shows up as a probe log line and a stalled poll,
 * which is exactly the information the next iteration needs.
 */

static uint64_t d850_uart_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;
    uint64_t value = 0;

    switch (addr) {
    case 0x11:
    case 0x14:
        value = s->uart_status;
        break;
    default:
        value = 0;
        break;
    }

    if (s->uart_events < 128) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-uart: pc=0x%08" PRIx64
                      " rd +0x%02" HWADDR_PRIx " size=%u -> 0x%02" PRIx64 "\n",
                      d850_guest_pc(), addr, size, value);
    }
    s->uart_events++;
    return value;
}

static void d850_uart_write(void *opaque, hwaddr addr, uint64_t value,
                            unsigned size)
{
    NikonD850MachineState *s = opaque;

    if (addr == 0x10) {
        uint8_t ch = value & 0xff;

        if (qemu_chr_fe_backend_connected(&s->chr)) {
            qemu_chr_fe_write_all(&s->chr, &ch, 1);
        }
        qemu_log_mask(LOG_TRACE, "d850-uart: tx 0x%02x ('%c')\n",
                      ch, (ch >= 0x20 && ch < 0x7f) ? ch : '.');
    } else {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "d850-uart: pc=0x%08" PRIx64
                      " wr +0x%02" HWADDR_PRIx " size=%u value=0x%02" PRIx64 "\n",
                      d850_guest_pc(), addr, size, value & 0xff);
    }
    s->uart_events++;
}

static const MemoryRegionOps d850_uart_ops = {
    .read = d850_uart_read,
    .write = d850_uart_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .impl.min_access_size = 1,
    .impl.max_access_size = 4,
};

/* ------------------------------------------------------------------ */
/* Machine properties                                                  */
/* ------------------------------------------------------------------ */

static char *nikon_d850_get_payload(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return g_strdup(s->payload);
}

static void nikon_d850_set_payload(Object *obj, const char *value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->payload);
    s->payload = g_strdup(value);
}

static char *nikon_d850_get_bootrom(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return g_strdup(s->bootrom_path);
}

static void nikon_d850_set_bootrom(Object *obj, const char *value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->bootrom_path);
    s->bootrom_path = g_strdup(value);
}

static char *nikon_d850_get_mbox(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return g_strdup(s->mbox_path);
}

static void nikon_d850_set_mbox(Object *obj, const char *value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->mbox_path);
    s->mbox_path = g_strdup(value);
}

static char *nikon_d850_get_mcore(Object *obj, Error **errp)
{
    return g_strdup(NIKON_D850_MACHINE(obj)->mcore_path);
}

static void nikon_d850_set_mcore(Object *obj, const char *value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->mcore_path);
    s->mcore_path = g_strdup(value);
}

static char *nikon_d850_get_flash(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return g_strdup(s->flash_path);
}

static void nikon_d850_set_flash(Object *obj, const char *value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->flash_path);
    s->flash_path = g_strdup(value);
}

static void nikon_d850_get_entry(Object *obj, Visitor *v, const char *name,
                                 void *opaque, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->entry;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_entry(Object *obj, Visitor *v, const char *name,
                                 void *opaque, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->entry = value;
}

static void nikon_d850_get_payload_base(Object *obj, Visitor *v,
                                        const char *name, void *opaque,
                                        Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->payload_base;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_payload_base(Object *obj, Visitor *v,
                                        const char *name, void *opaque,
                                        Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->payload_base = value;
}

static bool nikon_d850_get_strict(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->strict;
}

static void nikon_d850_set_strict(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->strict = value;
}

static char *nikon_d850_get_boot(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return g_strdup(s->boot);
}

static void nikon_d850_set_boot(Object *obj, const char *value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->boot);
    s->boot = g_strdup(value);
}

static void nikon_d850_get_a1010_base(Object *obj, Visitor *v,
                                      const char *name, void *opaque,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->a1010_base;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_a1010_base(Object *obj, Visitor *v,
                                      const char *name, void *opaque,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->a1010_base = value;
}

static bool nikon_d850_get_thumb_fix(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->thumb_fix;
}

static void nikon_d850_set_thumb_fix(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->thumb_fix = value;
}

static bool nikon_d850_get_mmu_bringup(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->mmu_bringup;
}

static void nikon_d850_set_mmu_bringup(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->mmu_bringup = value;
}

static void nikon_d850_get_mpcore_base(Object *obj, Visitor *v,
                                       const char *name, void *opaque,
                                       Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->mpcore_base;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_mpcore_base(Object *obj, Visitor *v,
                                       const char *name, void *opaque,
                                       Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->mpcore_base = value;
}

static void nikon_d850_get_flash_size(Object *obj, Visitor *v,
                                      const char *name, void *opaque,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->flash_size;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_flash_size(Object *obj, Visitor *v,
                                      const char *name, void *opaque,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->flash_size = value;
}

static void nikon_d850_get_auxram_size(Object *obj, Visitor *v,
                                       const char *name, void *opaque,
                                       Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->auxram_size;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_auxram_size(Object *obj, Visitor *v,
                                       const char *name, void *opaque,
                                       Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->auxram_size = value;
}

static void nikon_d850_get_aux2_base(Object *obj, Visitor *v,
                                     const char *name, void *opaque,
                                     Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->aux2_base;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_aux2_base(Object *obj, Visitor *v,
                                     const char *name, void *opaque,
                                     Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->aux2_base = value;
}

static void nikon_d850_get_aux2_size(Object *obj, Visitor *v,
                                     const char *name, void *opaque,
                                     Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->aux2_size;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_aux2_size(Object *obj, Visitor *v,
                                     const char *name, void *opaque,
                                     Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->aux2_size = value;
}

static void nikon_d850_get_mmu_table(Object *obj, Visitor *v,
                                     const char *name, void *opaque,
                                     Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->mmu_table;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_mmu_table(Object *obj, Visitor *v,
                                     const char *name, void *opaque,
                                     Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->mmu_table = value;
}

static bool nikon_d850_get_vector_fix(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->vector_fix;
}

static void nikon_d850_set_vector_fix(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->vector_fix = value;
}

static void nikon_d850_get_veneer_slot(Object *obj, Visitor *v,
                                       const char *name, void *opaque,
                                       Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->veneer_slot;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_veneer_slot(Object *obj, Visitor *v,
                                       const char *name, void *opaque,
                                       Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->veneer_slot = value;
}

static bool nikon_d850_get_loader_copies(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->loader_copies;
}

static void nikon_d850_set_loader_copies(Object *obj, bool value,
                                         Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->loader_copies = value;
}

static bool nikon_d850_get_io_stub(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->io_stub;
}

static void nikon_d850_set_io_stub(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->io_stub = value;
}

static bool nikon_d850_get_vbr(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->vbr_on;
}

static void nikon_d850_set_vbr(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->vbr_on = value;
}

static bool nikon_d850_get_e5_tables(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->e5_tables;
}

static void nikon_d850_set_e5_tables(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->e5_tables = value;
}

static bool nikon_d850_get_bootrom_tables(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->bootrom_tables;
}

static void nikon_d850_set_bootrom_tables(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->bootrom_tables = value;
}

static bool nikon_d850_get_bootrom_thumb(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->bootrom_thumb;
}

static void nikon_d850_set_bootrom_thumb(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->bootrom_thumb = value;
}

static bool nikon_d850_get_boot_context(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->boot_context;
}

static void nikon_d850_set_boot_context(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->boot_context = value;
}

static bool nikon_d850_get_watch(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->watch;
}

static void nikon_d850_set_watch(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->watch = value;
}

static bool nikon_d850_get_readwatch(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->readwatch;
}

static void nikon_d850_set_readwatch(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->readwatch = value;
}

static bool nikon_d850_get_console(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->console;
}

static void nikon_d850_set_console(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->console = value;
}

static char *nikon_d850_get_console_input(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return g_strdup(s->console_input);
}

static void nikon_d850_set_console_input(Object *obj, const char *value,
                                         Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->console_input);
    s->console_input = g_strdup(value);
}

static void nikon_d850_get_pool_end(Object *obj, Visitor *v,
                                    const char *name, void *opaque,
                                    Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->pool_end;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_pool_end(Object *obj, Visitor *v,
                                    const char *name, void *opaque,
                                    Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->pool_end = value;
}

static void nikon_d850_get_bootrom_tables_base(Object *obj, Visitor *v,
                                               const char *name, void *opaque,
                                               Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->bootrom_tables_base;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_bootrom_tables_base(Object *obj, Visitor *v,
                                               const char *name, void *opaque,
                                               Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->bootrom_tables_base = value;
}

static void nikon_d850_get_bootrom_arg(Object *obj, Visitor *v,
                                       const char *name, void *opaque,
                                       Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->bootrom_arg;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_bootrom_arg(Object *obj, Visitor *v,
                                       const char *name, void *opaque,
                                       Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->bootrom_arg = value;
}

static bool nikon_d850_get_e6_prep(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return s->e6_prep;
}

static void nikon_d850_set_e6_prep(Object *obj, bool value, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    s->e6_prep = value;
}

static void nikon_d850_get_lcd_base(Object *obj, Visitor *v,
                                    const char *name, void *opaque,
                                    Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value = s->lcd_base;

    visit_type_uint64(v, name, &value, errp);
}

static void nikon_d850_set_lcd_base(Object *obj, Visitor *v,
                                    const char *name, void *opaque,
                                    Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint64_t value;

    if (!visit_type_uint64(v, name, &value, errp)) {
        return;
    }
    s->lcd_base = value;
}

static void nikon_d850_get_lcd_width(Object *obj, Visitor *v,
                                     const char *name, void *opaque,
                                     Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint32_t value = s->lcd_width;

    visit_type_uint32(v, name, &value, errp);
}

static void nikon_d850_set_lcd_width(Object *obj, Visitor *v,
                                     const char *name, void *opaque,
                                     Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint32_t value;

    if (!visit_type_uint32(v, name, &value, errp)) {
        return;
    }
    s->lcd_width = value;
}

static void nikon_d850_get_lcd_height(Object *obj, Visitor *v,
                                      const char *name, void *opaque,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint32_t value = s->lcd_height;

    visit_type_uint32(v, name, &value, errp);
}

static void nikon_d850_set_lcd_height(Object *obj, Visitor *v,
                                      const char *name, void *opaque,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint32_t value;

    if (!visit_type_uint32(v, name, &value, errp)) {
        return;
    }
    s->lcd_height = value;
}

static void nikon_d850_get_lcd_stride(Object *obj, Visitor *v,
                                      const char *name, void *opaque,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint32_t value = s->lcd_stride;

    visit_type_uint32(v, name, &value, errp);
}

static void nikon_d850_set_lcd_stride(Object *obj, Visitor *v,
                                      const char *name, void *opaque,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);
    uint32_t value;

    if (!visit_type_uint32(v, name, &value, errp)) {
        return;
    }
    s->lcd_stride = value;
}

static char *nikon_d850_get_lcd_format(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return g_strdup(s->lcd_format);
}

static void nikon_d850_set_lcd_format(Object *obj, const char *value,
                                      Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->lcd_format);
    s->lcd_format = g_strdup(value);
}

static char *nikon_d850_get_lcd_out(Object *obj, Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    return g_strdup(s->lcd_out);
}

static void nikon_d850_set_lcd_out(Object *obj, const char *value,
                                   Error **errp)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    g_free(s->lcd_out);
    s->lcd_out = g_strdup(value);
}

/* ------------------------------------------------------------------ */
/* M1 boot-stub assistance                                             */
/* ------------------------------------------------------------------ */
/*
 * Payload offset 0x20000 is the address b1010's init installs as VBAR
 * (0x90020000).  Without the real boot ROM that area contains Thumb code, so
 * any exception lands on data.  `vector-fix=on` installs a minimal ARM vector
 * table: SVC returns, IRQ/FIQ return, all faults spin.  This is diagnostic
 * scaffolding, not a reconstruction of the firmware's handlers.
 */
static void d850_apply_vector_fix(uint8_t *data, gsize size)
{
    static const uint32_t handlers[8] = {
        0xEAFFFFFE,             /* reset:        b .                    */
        0xEAFFFFFE,             /* undefined:    b .                    */
        0xE14F1000,             /* SVC:          mrs r1, spsr           */
        0xE3811020,             /*               orr r1, r1, #0x20      */
        0xE16FF001,             /*               msr spsr_cxsf, r1      */
        0xE1B0F00E,             /*               movs pc, lr            */
        0xE25EF004,             /* IRQ:          subs pc, lr, #4        */
        0xE25EF004,             /* FIQ:          subs pc, lr, #4        */
    };
    int i;

    if (size < D850_VECTOR_OFF + D850_VECTOR_LEN) {
        warn_report("nikon-d850: payload is too small for the vector fix");
        return;
    }
    for (i = 0; i < 8; i++) {
        /* every vector is `b +0x38`: vector + 8 + 0x38 == vector + 0x40 */
        stl_le_p(data + D850_VECTOR_OFF + i * 4, 0xEA00000E);
        stl_le_p(data + D850_VECTOR_OFF + 0x40 + i * 4, handlers[i]);
    }
    memset(data + D850_VECTOR_OFF + 0x20, 0, 0x20);
    info_report("nikon-d850: minimal ARM vector table at 0x%08" PRIx64,
                (uint64_t)(D850_RAM_BASE + D850_VECTOR_OFF));
}

/*
 * The b1010 flash image contains veneer tables of the form
 *     04 f0 1f e5   ldr pc, [pc, #-4]
 *     <target>
 * where <target> is a flash address.  On real hardware the loader relocates
 * these slots and sets bit0 for Thumb functions; raw image targets are even,
 * so QEMU enters ARM state and executes Thumb bytes as garbage.  A blanket
 * scan is too broad (it also hits data and ARM entries), so the diagnostic
 * option takes one explicit file offset and sets bit0 there.
 */
static void d850_apply_veneer_slot(NikonD850MachineState *s, uint8_t *data,
                                   gsize size)
{
    uint64_t off = s->veneer_slot;
    uint32_t target;

    if (off + 4 > size) {
        warn_report("nikon-d850: veneer-slot 0x%08" PRIx64
                    " is outside the payload", off);
        return;
    }
    target = ldl_le_p(data + off);
    if (target < D850_FLASH_BASE || target >= D850_FLASH_BASE + size ||
        (target & 1)) {
        warn_report("nikon-d850: veneer-slot 0x%08" PRIx64 " is 0x%08"
                    PRIx32 " (not an even flash pointer); skipped",
                    off, target);
        return;
    }
    stl_le_p(data + off, target | 1);
    info_report("nikon-d850: veneer slot 0x%08" PRIx64 ": 0x%08" PRIx32
                " -> 0x%08" PRIx32, off, target, target | 1);
}

/*
 * The descriptor table at b1010 0x25D760..0x25D7B8 contains four
 * (dest, src, size) copy records.  The chains are exact:
 *   dest A + size A = dest B,  src A + size A = src B,
 *   src B + size B  = 0x1003FD16 (the value stored at 0x25D7D0),
 *   src C + size C  = 0x100F48CC (just past the config slots).
 * The destinations are zero-filled in the RAM image, so the boot ROM must
 * apply these copies before entering the payload.  `loader-copies=on`
 * reproduces them in the in-memory payload; because copy C runs past the
 * 20 MiB file image, the buffer is extended with zeros first.
 */
static const struct D850LoaderCopy {
    uint64_t dest;
    uint64_t src;
    uint32_t size;
} d850_loader_copies[] = {
    { 0x9128DB64, 0x10000000, 0x030344 },   /* A: jump table + code        */
    { 0x912BDEA8, 0x10030344, 0x00F9D2 },   /* B: continuation of A        */
    { 0x9132EC00, 0x100A1480, 0x05344C },   /* C: data block before config */
    { 0x9132EBF4, 0x100A1094, 0x000004 },   /* D: Thumb stub "movs r0,#0; bx lr" */
};

static void d850_apply_loader_copies(gchar **data, gsize *size)
{
    gsize need = *size;
    int i;

    for (i = 0; i < (int)ARRAY_SIZE(d850_loader_copies); i++) {
        uint64_t end = d850_loader_copies[i].dest
                       + d850_loader_copies[i].size - D850_RAM_BASE;
        if (end > need) {
            need = end;
        }
    }
    if (need > *size) {
        *data = g_realloc(*data, need);
        memset(*data + *size, 0, need - *size);
        *size = need;
    }
    for (i = 0; i < (int)ARRAY_SIZE(d850_loader_copies); i++) {
        uint64_t dest = d850_loader_copies[i].dest;
        uint64_t src = d850_loader_copies[i].src;
        uint32_t len = d850_loader_copies[i].size;
        uint64_t doff = dest - D850_RAM_BASE;
        uint64_t soff = src - D850_FLASH_BASE;

        if (soff + len > *size || doff + len > *size) {
            warn_report("nikon-d850: loader copy 0x%08" PRIx64
                        " -> 0x%08" PRIx64 " does not fit the payload",
                        src, dest);
            continue;
        }
        memcpy(*data + doff, *data + soff, len);
        info_report("nikon-d850: loader copy 0x%08" PRIx64 " -> 0x%08"
                    PRIx64 " (%" PRIu32 " bytes)", src, dest, len);
    }
}

/*
 * The measured hand-off is `bx ip` at 0x9025D750 with ip = 0x1002CB8C,
 * while file 0x14B8C is Thumb-2 code.  This is legacy EXPEED-4 support;
 * the D850 profile never reaches it.  The payload is read into a host
 * buffer, the 32-bit literal at b1010 file offset 0x25D7F8 is corrected
 * to 0x1002CB8D, and the patched image is registered as a ROM blob.  This
 * is the in-memory equivalent of the firmware repack described in
 * docs/findings.md: no instruction bytes change and the file on disk is
 * never touched.
 *
 * The patch has to happen here rather than through the loaded image:
 * load_image_targphys() registers a ROM blob whose bytes are only written
 * at machine reset, after nikon_d850_init() has returned.
 */
/*
 * Load a reconstructed 0x40000000 window.  Unlike the payload path this must
 * not apply M1/E6 patches: the bytes are already the image that the missing
 * boot ROM would place there.
 */
static void d850_load_bootrom(NikonD850MachineState *s, const char *path,
                              uint64_t addr, uint64_t max_size)
{
    gchar *data = NULL;
    gsize size = 0;
    GError *err = NULL;

    if (!g_file_get_contents(path, &data, &size, &err)) {
        error_report("nikon-d850: cannot load bootrom '%s': %s", path,
                     err ? err->message : "unknown error");
        g_clear_error(&err);
        exit(1);
    }
    if (size > max_size) {
        error_report("nikon-d850: bootrom '%s' (%" G_GSIZE_FORMAT
                     " bytes) does not fit in the 0x40000000 window "
                     "(%" PRIu64 " bytes)", path, size, max_size);
        g_free(data);
        exit(1);
    }
    /*
     * Load straight into the RAM at machine init instead of registering a
     * ROM blob: the window is a fixture, and rom_reset() would otherwise
     * overwrite the literal patches that console=on makes in it.
     */
    memcpy((uint8_t *)memory_region_get_ram_ptr(&s->bootrom) +
           (addr - D850_BOOTROM_BASE), data, size);
    info_report("nikon-d850: bootrom '%s' loaded: %" G_GSIZE_FORMAT
                " bytes at 0x%08" PRIx64, path, size, addr);
    g_free(data);
}

static void d850_load_payload(NikonD850MachineState *s, const char *path,
                              uint64_t addr, uint64_t max_size)
{
    gchar *data = NULL;
    gsize size = 0;
    GError *err = NULL;

    if (!g_file_get_contents(path, &data, &size, &err)) {
        error_report("nikon-d850: cannot load payload '%s': %s", path,
                     err ? err->message : "unknown error");
        g_clear_error(&err);
        exit(1);
    }
    if (size > max_size) {
        error_report("nikon-d850: payload '%s' (%" G_GSIZE_FORMAT
                     " bytes) does not fit in RAM (%" PRIu64 " bytes)",
                     path, size, max_size);
        g_free(data);
        exit(1);
    }

    if (s->loader_copies) {
        d850_apply_loader_copies(&data, &size);
    }

    if (s->e6_prep && size >= 0x14000) {
        int i;
        uint32_t patched = 0;

        /* D780 startup uses the table at payload+0x10000 (0x10030000);
         * the image stores bare 1 MiB physical addresses there, so turn
         * each into an identity section descriptor (AP=rw, C/B on). */
        for (i = 0; i < 4096; i++) {
            uint32_t w = ldl_le_p((uint8_t *)data + 0x10000 + i * 4);

            if ((w & 3) == 0) {
                stl_le_p((uint8_t *)data + 0x10000 + i * 4, w | 0x0C0E);
                patched++;
            }
        }
        info_report("nikon-d850: E6 page table patched at +0x10000: "
                    "%" PRIu32 " sections", patched);
    }

    if (!strcmp(s->boot, "stub") && s->thumb_fix &&
        size >= D850_BX_LITERAL_OFF + sizeof(uint32_t)) {
        uint32_t word = ldl_le_p(data + D850_BX_LITERAL_OFF);

        if (word == (uint32_t)D850_BX_TARGET) {
            stl_le_p(data + D850_BX_LITERAL_OFF, word | 1);
            info_report("nikon-d850: M1 thumb fix: [0x%08" PRIx64
                        "] 0x%08" PRIx64 " -> 0x%08" PRIx64,
                        (uint64_t)(D850_RAM_BASE + D850_BX_LITERAL_OFF),
                        (uint64_t)D850_BX_TARGET,
                        (uint64_t)D850_BX_TARGET | 1);
        } else {
            warn_report("nikon-d850: bx literal at payload offset 0x%08"
                        PRIx64 " is 0x%08" PRIx32 ", expected 0x%08" PRIx64
                        "; thumb-fix skipped",
                        (uint64_t)D850_BX_LITERAL_OFF, word,
                        (uint64_t)D850_BX_TARGET);
        }
    }

    if (s->veneer_slot) {
        d850_apply_veneer_slot(s, (uint8_t *)data, size);
    }
    if (s->vector_fix) {
        d850_apply_vector_fix((uint8_t *)data, size);
    }

    /* The reconstructed stage-2 at 0x40028FF8 is Thumb code, but the image's
     * `bx ip` literal has bit0 clear.  Host-assisted runs need the Thumb bit;
     * the real boot ROM is expected to patch the hand-off. */
    if (s->bootrom_path && s->bootrom_thumb &&
        size >= D850_STAGE2_LITERAL_OFF + sizeof(uint32_t)) {
        uint32_t word = ldl_le_p((uint8_t *)data + D850_STAGE2_LITERAL_OFF);

        if (word == (uint32_t)D850_STAGE2_TARGET) {
            stl_le_p((uint8_t *)data + D850_STAGE2_LITERAL_OFF,
                     word | 1);
            info_report("nikon-d850: stage-2 thumb fix: [0x%08" PRIx64
                        "] 0x%08" PRIx64 " -> 0x%08" PRIx64,
                        (uint64_t)(D850_PAYLOAD_BASE +
                                   D850_STAGE2_LITERAL_OFF),
                        (uint64_t)D850_STAGE2_TARGET,
                        (uint64_t)D850_STAGE2_TARGET | 1);
        } else {
            warn_report("nikon-d850: stage-2 literal at payload offset 0x%08"
                        PRIx64 " is 0x%08" PRIx32 ", expected 0x%08" PRIx64
                        "; stage-2 thumb fix skipped",
                        (uint64_t)D850_STAGE2_LITERAL_OFF, word,
                        (uint64_t)D850_STAGE2_TARGET);
        }
    }

    rom_add_blob_fixed(path, data, size, addr);
    g_free(data);
}

/*
 * Load the flash-window image through the same patch pipeline as the payload
 * (currently `veneer-slot`), so flash-resident code sees the same relocation.
 * Registers a ROM blob, like load_image_targphys did, and records the size for
 * the `d850-a1010-io` range check.
 */
static void d850_load_flash(NikonD850MachineState *s, const char *path,
                            uint64_t addr, uint64_t max_size)
{
    gchar *data = NULL;
    gsize size = 0;
    GError *err = NULL;

    if (!g_file_get_contents(path, &data, &size, &err)) {
        error_report("nikon-d850: cannot load flash image '%s': %s", path,
                     err ? err->message : "unknown error");
        g_clear_error(&err);
        exit(1);
    }
    if (size > max_size) {
        error_report("nikon-d850: flash image '%s' (%" G_GSIZE_FORMAT
                     " bytes) does not fit in the window (%" PRIu64
                     " bytes)", path, size, max_size);
        g_free(data);
        exit(1);
    }
    if (s->veneer_slot) {
        d850_apply_veneer_slot(s, (uint8_t *)data, size);
    }
    rom_add_blob_fixed(path, data, size, addr);
    g_free(data);
    s->a1010_size = (uint32_t)size;
}

static bool d850_addr_in_ram(NikonD850MachineState *s, MachineState *machine,
                             uint64_t addr, uint64_t len)
{
    if (len <= machine->ram_size && addr >= D850_RAM_BASE &&
        addr - D850_RAM_BASE <= machine->ram_size - len) {
        return true;
    }
    if (s->auxram_size >= len && addr >= D850_AUXRAM_BASE &&
        addr - D850_AUXRAM_BASE <= s->auxram_size - len) {
        return true;
    }
    return false;
}

/*
 * b1010's local init (0x9025DA40) ends with `mcr p15, 0, r2, c1, c0, 0`
 * writing SCTLR = 0x1C05, i.e. it enables the MMU.  On real hardware the
 * boot ROM has already installed TTBR0, DACR and an identity page table;
 * this prototype starts at the stub, so it has to supply that state.
 *
 * This builds the missing pieces architecturally (no CP15 field pokes):
 * a 4 GiB identity map of 1 MiB sections, plus a small ARM prologue in low
 * RAM that programs DACR/TTBR0/TTBCR and branches to the stub.
 *
 * By default the table goes at the top of DRAM and the config slot
 * 0x100F48C0 is overridden with its address.  With `mmu-table=ADDR` the
 * table is placed at ADDR instead and the config slot is left to the flash
 * image (this is how the image's own 0x201E2200 pointer is tested).
 */
static uint64_t d850_build_boot_mmu(MachineState *machine,
                                    NikonD850MachineState *s)
{
    uint64_t table_base;
    uint64_t vec = D850_LOWRAM_BASE + D850_BOOT_MMU_TRAMPOLINE;
    bool override_slot;
    uint8_t *table;
    uint32_t code[10] = {
        0xE59F0014,             /* ldr r0, [pc, #0x14]  -> 0xFFFFFFFF     */
        0xEE030F10,             /* mcr p15, 0, r0, c3, c0, 0  (DACR)      */
        0xE59F0010,             /* ldr r0, [pc, #0x10]  -> table_base     */
        0xEE020F10,             /* mcr p15, 0, r0, c2, c0, 0  (TTBR0)     */
        0xE3A00000,             /* mov r0, #0                             */
        0xEE020F50,             /* mcr p15, 0, r0, c2, c0, 2  (TTBCR)     */
        0xE59FF004,             /* ldr pc, [pc, #4]     -> stub           */
        0xFFFFFFFF,             /* DACR literal                           */
        0,                      /* TTBR0 literal, filled below            */
        0,                      /* stub entry literal, filled below       */
    };
    uint8_t blob[sizeof(code)];
    int i;

    if (s->mmu_table) {
        table_base = s->mmu_table;
        override_slot = false;
    } else {
        table_base = D850_RAM_BASE + machine->ram_size
                     - D850_BOOT_MMU_TABLE_DELTA;
        override_slot = true;
    }
    if (table_base & (D850_BOOT_MMU_TABLE_SIZE - 1)) {
        error_report("nikon-d850: mmu-table 0x%08" PRIx64
                     " is not %" PRIu64 "-byte aligned",
                     table_base, (uint64_t)D850_BOOT_MMU_TABLE_SIZE);
        exit(1);
    }
    if (!d850_addr_in_ram(s, machine, table_base,
                          D850_BOOT_MMU_TABLE_SIZE)) {
        error_report("nikon-d850: mmu-table 0x%08" PRIx64
                     " is not backed by main or aux RAM", table_base);
        exit(1);
    }

    table = g_malloc0(D850_BOOT_MMU_TABLE_SIZE);
    for (i = 0; i < 4096; i++) {
        /* section descriptor: PA | AP=rw | C=1 | B=1 | type=section */
        stl_le_p(table + i * 4, ((uint32_t)i << 20) | 0x0C0E);
    }
    rom_add_blob_fixed("d850.boot-pagetable", table,
                       D850_BOOT_MMU_TABLE_SIZE, table_base);
    g_free(table);

    /*
     * b1010's init does:
     *     r0 = *(0x100F48C0);
     *     TTBR0 = (r0 & ~0x3FF) | 0x42;
     *     TTBR1 = TTBR0;
     * so the config slot is the page-table base.  With zero flash it is 0
     * and the MMU comes up with TTBR0 = 0x42; supply our table instead.
     */
    if (override_slot) {
        uint8_t slot[4];

        stl_le_p(slot, (uint32_t)table_base);
        rom_add_blob_fixed("d850.boot-cfg0", slot, sizeof(slot),
                           D850_CONFIG_SLOT0);
    }

    code[8] = (uint32_t)table_base;
    code[9] = (uint32_t)D850_BOOT_STUB;
    for (i = 0; i < (int)ARRAY_SIZE(code); i++) {
        stl_le_p(blob + i * 4, code[i]);
    }
    rom_add_blob_fixed("d850.boot-mmu", blob, sizeof(blob), vec);

    info_report("nikon-d850: M1 boot-ROM MMU shim: identity 4 GiB, "
                "table=0x%08" PRIx64 " (config slot %s), trampoline=0x%08"
                PRIx64, table_base,
                override_slot ? "overridden" : "from image", vec);
    return vec;
}

/* ------------------------------------------------------------------ */
/* Machine                                                             */
/* ------------------------------------------------------------------ */

static void nikon_d850_init(MachineState *machine)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(machine);
    MemoryRegion *sysmem = get_system_memory();
    const char *payload = s->payload ? s->payload : machine->kernel_filename;
    const char *flash = s->flash_path ? s->flash_path : machine->firmware;
    DeviceState *mpcore;
    SysBusDevice *busdev;
    uint64_t entry;
    uint64_t start;
    int i;
    int a15_count = s->mcore_path ? 2 : machine->smp.cpus;

    if (!payload) {
        error_report("nikon-d850: a decrypted main payload is required; "
                     "pass -kernel FILE or -machine nikon-d850,payload=FILE");
        exit(1);
    }
    if (strcmp(s->boot, "entry") != 0 && strcmp(s->boot, "stub") != 0) {
        error_report("nikon-d850: boot must be 'entry' (M0) or 'stub' (M1), "
                     "not '%s'", s->boot);
        exit(1);
    }
    if (machine->ram_size < D850_RAM_MIN ||
        machine->ram_size > D850_RAM_MAX) {
        error_report("nikon-d850: RAM size must be between %" PRIu64
                     " and %" PRIu64 " bytes",
                     (uint64_t)D850_RAM_MIN, (uint64_t)D850_RAM_MAX);
        exit(1);
    }
    if (s->flash_size < 1 * MiB || s->flash_size > D850_FLASH_SIZE_MAX ||
        (s->flash_size & 0xFFFF)) {
        error_report("nikon-d850: flash-size must be a 64 KiB multiple "
                     "between 1 MiB and %" PRIu64 " bytes",
                     (uint64_t)D850_FLASH_SIZE_MAX);
        exit(1);
    }
    if (s->auxram_size > 64 * MiB || (s->auxram_size & 0xFFFF)) {
        error_report("nikon-d850: aux-ram-size must be a 64 KiB multiple "
                     "up to 64 MiB");
        exit(1);
    }
    if ((s->aux2_size && !s->aux2_base) || s->aux2_size > 64 * MiB ||
        (s->aux2_size & 0xFFFF)) {
        error_report("nikon-d850: aux2-base and a 64 KiB-multiple aux2-size "
                     "(up to 64 MiB) are required together");
        exit(1);
    }
    if (!((s->payload_base >= D850_RAM_BASE &&
           s->payload_base < D850_RAM_BASE + machine->ram_size) ||
          (s->payload_base >= D850_FLASH_BASE &&
           s->payload_base < D850_FLASH_BASE + s->flash_size))) {
        error_report("nikon-d850: payload-base 0x%08" PRIx64
                     " is outside both the RAM and flash windows",
                     s->payload_base);
        exit(1);
    }

    /* Main DRAM window. */
    memory_region_add_subregion(sysmem, D850_RAM_BASE, machine->ram);

    /* First-stage / flash window.  RAM-backed so the prototype can load a
     * module into it; the production model should become a real ROM. */
    memory_region_init_ram(&s->flash, NULL, "nikon-d850.flash",
                           s->flash_size, &error_fatal);
    memory_region_add_subregion(sysmem, D850_FLASH_BASE, &s->flash);
    if (flash) {
        uint64_t limit = D850_FLASH_BASE + s->flash_size;

        if (s->a1010_base < D850_FLASH_BASE || s->a1010_base >= limit) {
            error_report("nikon-d850: a1010-base 0x%08" PRIx64
                         " is outside the flash window [0x%08" PRIx64
                         ", 0x%08" PRIx64 ")",
                         s->a1010_base, (uint64_t)D850_FLASH_BASE, limit);
            exit(1);
        }
        d850_load_flash(s, flash, s->a1010_base, limit - s->a1010_base);
    }

    /* Optional second RAM bank at 0x20000000 (the M-core's SRAM window and
     * the likely page-table home; see docs/m1-tracks-2026-11-09.md). */
    if (s->auxram_size) {
        memory_region_init_ram(&s->auxram, NULL, "nikon-d850.auxram",
                               s->auxram_size, &error_fatal);
        memory_region_add_subregion(sysmem, D850_AUXRAM_BASE, &s->auxram);
    }

    /* Reconstructed 0x40000000 window (experimental).  The in-image loader
     * table describes two segments ending at 0x40041CA8; this maps them as a
     * RAM-backed window and, optionally, provides the LPAE tables plus the
     * [0x400E8450] boot argument the init uses to find them. */
    if (s->bootrom_path) {
        if (s->e5_tables || s->vbr_on) {
            error_report("nikon-d850: bootrom and e5-tables/virtual-boot-rom "
                         "both use 0x40000000; enable only one");
            exit(1);
        }
        if (s->aux2_size &&
            s->aux2_base < D850_BOOTROM_BASE + D850_BOOTROM_SIZE &&
            D850_BOOTROM_BASE < s->aux2_base + s->aux2_size) {
            error_report("nikon-d850: bootrom overlaps aux2-base=0x%08" PRIx64,
                         s->aux2_base);
            exit(1);
        }
        memory_region_init_ram(&s->bootrom, NULL, "nikon-d850.bootrom",
                               D850_BOOTROM_SIZE, &error_fatal);
        memory_region_add_subregion(sysmem, D850_BOOTROM_BASE, &s->bootrom);
        d850_load_bootrom(s, s->bootrom_path, D850_BOOTROM_BASE,
                          D850_BOOTROM_SIZE);
        if (s->boot_context) {
            uint8_t *p = (uint8_t *)memory_region_get_ram_ptr(&s->bootrom);

            if (D850_BOOT_CONTEXT_OFF + 4 <= D850_BOOTROM_SIZE) {
                stl_le_p(p + D850_BOOT_CONTEXT_OFF, 1);
                info_report("nikon-d850: boot context [0x%08" PRIx64
                            "] = 1", (uint64_t)(D850_BOOTROM_BASE +
                            D850_BOOT_CONTEXT_OFF));
            }
        }

        /* The real reset executes VA 0x40000000 from this DRAM alias; the
         * console setup below must be able to write it. */
        memory_region_init_ram(&s->dram8000, NULL, "nikon-d850.dram8000",
                               0x10000000, &error_fatal);
        memory_region_add_subregion_overlap(sysmem, 0x80000000,
                                            &s->dram8000, 0);

        if (s->mbox_path) {
            memory_region_init_ram_from_file(&s->mbox, OBJECT(s),
                                             "nikon-d850.mbox", 0x1000, 0,
                                             RAM_SHARED, s->mbox_path, 0,
                                             &error_fatal);
            memory_region_add_subregion_overlap(sysmem, 0x900F0000,
                                                &s->mbox, 1);
            info_report("nikon-d850: shared mailbox '%s' at 0x900f0000",
                        s->mbox_path);
        }

        if (s->watch) {
            s->bootrom_ram = memory_region_get_ram_ptr(&s->bootrom);
            memory_region_init_io(&s->watch_mr, OBJECT(s), &d850_watch_ops, s,
                                  "nikon-d850.bootrom-watch",
                                  D850_WATCH_SIZE);
            memory_region_add_subregion_overlap(sysmem, D850_WATCH_BASE,
                                                &s->watch_mr, 1);
            info_report("nikon-d850: watching writes in "
                        "0x%08x..0x%08x", D850_WATCH_BASE,
                        D850_WATCH_BASE + D850_WATCH_SIZE);
        }

        if (s->readwatch) {
            s->bootrom_ram = memory_region_get_ram_ptr(&s->bootrom);
            memory_region_init_io(&s->readwatch_lo, OBJECT(s),
                                  &d850_readwatch_lo_ops, s,
                                  "nikon-d850.readwatch-lo", 4);
            memory_region_add_subregion_overlap(sysmem, D850_READWATCH_VA,
                                                &s->readwatch_lo, 2);
            memory_region_init_io(&s->readwatch_hi, OBJECT(s),
                                  &d850_readwatch_hi_ops, s,
                                  "nikon-d850.readwatch-hi", 4);
            memory_region_add_subregion_overlap(sysmem, 0x80001F28,
                                                &s->readwatch_hi, 2);
            info_report("nikon-d850: read-watch 0x40001f28 and 0x80001f28");
        }

        if (s->console) {
            uint32_t *obj;
            uint32_t *slot;
            uint8_t *dram;

            s->bootrom_ram = memory_region_get_ram_ptr(&s->bootrom);
            dram = memory_region_get_ram_ptr(&s->dram8000);
            if (!dram) {
                error_report("nikon-d850: console=on needs the 0x80000000 "
                             "DRAM alias");
                exit(1);
            }

            /* The real reset executes VA 0x40000000 from PA 0x80000000;
             * put the stub/object/slots in that alias, not in bootrom RAM. */
            memcpy(dram + (D850_CONSOLE_STUB_PA - D850_CONSOLE_DRAM_BASE),
                   d850_console_stub, sizeof(d850_console_stub));
            obj = (uint32_t *)(dram +
                               (D850_CONSOLE_OBJ_PA - D850_CONSOLE_DRAM_BASE));
            obj[0] = 0x100;             /* object id                     */
            obj[1] = 1;                 /* device handle                 */
            obj[2] = 0;
            obj[3] = 0;
            slot = (uint32_t *)(dram +
                                (D850_CONSOLE_SLOTS_PA -
                                 D850_CONSOLE_DRAM_BASE));
            slot[0] = D850_CONSOLE_OBJ;
            slot[1] = D850_CONSOLE_STUB;

            /* Repoint the literals in the DRAM alias (their VAs are
             * 0x40001F28 and 0x40028704/0x4002873C). */
            stl_le_p(dram + (D850_CONSOLE_LIT1_PA -
                             D850_CONSOLE_DRAM_BASE),
                     D850_CONSOLE_SLOTS);
            stl_le_p(dram + (D850_CONSOLE_LIT2_PA -
                             D850_CONSOLE_DRAM_BASE),
                     D850_CONSOLE_SLOTS + 4);
            stl_le_p(dram + (D850_CONSOLE_LIT3_PA -
                             D850_CONSOLE_DRAM_BASE),
                     D850_CONSOLE_SLOTS + 4);

            memory_region_init_io(&s->console_regs, OBJECT(s),
                                  &d850_console_reg_ops, s,
                                  "nikon-d850.console-regs", 0x20);
            memory_region_add_subregion_overlap(sysmem, D850_CONSOLE_TX_PA,
                                                &s->console_regs, 1);
            memory_region_init_io(&s->console_lit1, OBJECT(s),
                                  &d850_console_lit1_ops, s,
                                  "nikon-d850.console-lit1", 4);
            memory_region_add_subregion_overlap(sysmem, 0x80001F28,
                                                &s->console_lit1, 3);
            memory_region_init_io(&s->console_lit2, OBJECT(s),
                                  &d850_console_lit2_ops, s,
                                  "nikon-d850.console-lit2", 4);
            memory_region_add_subregion_overlap(sysmem, 0x80028704,
                                                &s->console_lit2, 3);
            memory_region_init_io(&s->console_lit3, OBJECT(s),
                                  &d850_console_lit2_ops, s,
                                  "nikon-d850.console-lit3", 4);
            memory_region_add_subregion_overlap(sysmem, 0x8002873C,
                                                &s->console_lit3, 3);
            memory_region_init_io(&s->console_lit4, OBJECT(s),
                                  &d850_console_lit4_ops, s,
                                  "nikon-d850.console-lit4", 4);
            memory_region_add_subregion_overlap(sysmem, 0x80000A60,
                                                &s->console_lit4, 3);
            memory_region_init_io(&s->console_svc, OBJECT(s),
                                  &d850_console_svc_ops, s,
                                  "nikon-d850.console-svc", 4);
            memory_region_add_subregion_overlap(sysmem, 0x8007C5D0,
                                                &s->console_svc, 3);
            s->console_rx = g_byte_array_new();
            if (s->console_input) {
                gchar *data = NULL;
                gsize size = 0;
                GError *err = NULL;

                if (!g_file_get_contents(s->console_input, &data, &size,
                                         &err)) {
                    error_report("nikon-d850: cannot read "
                                 "console-input-file '%s': %s",
                                 s->console_input,
                                 err ? err->message : "unknown error");
                    g_clear_error(&err);
                    exit(1);
                }
                g_byte_array_append(s->console_rx, (const guint8 *)data, size);
                g_free(data);
            }
            info_report("nikon-d850: console object 0x%08x, stub 0x%08x, "
                        "DRAM alias 0x%08x, %u input bytes",
                        D850_CONSOLE_OBJ, D850_CONSOLE_STUB,
                        D850_CONSOLE_DRAM_BASE, s->console_rx->len);
        }

        /* Minimal console: same stub/object as console=on, but only the two
         * pointers the firmware actually loads (0x4007C3D0 and 0x4007C5D0)
         * are supplied - no literal overlays, no page shadow.  Use this to
         * observe/interact without diverting the boot path. */
        if (g_getenv("D850_CONSOLE_LAZY")) {
            uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);
            uint32_t *obj;

            memcpy(dram + (D850_CONSOLE_STUB_PA - D850_CONSOLE_DRAM_BASE),
                   d850_console_stub, sizeof(d850_console_stub));
            obj = (uint32_t *)(dram +
                               (D850_CONSOLE_OBJ_PA - D850_CONSOLE_DRAM_BASE));
            obj[0] = 0x100;
            obj[1] = 1;
            obj[2] = 0;
            obj[3] = 0;
            memory_region_init_io(&s->lazy_obj, OBJECT(s),
                                  &d850_lazy_obj_ops, s,
                                  "nikon-d850.lazy-obj", 4);
            memory_region_add_subregion_overlap(sysmem, 0x8007C3D0,
                                                &s->lazy_obj, 5);
            memory_region_init_io(&s->lazy_svc, OBJECT(s),
                                  &d850_lazy_svc_ops, s,
                                  "nikon-d850.lazy-svc", 4);
            memory_region_add_subregion_overlap(sysmem, 0x8007C5D0,
                                                &s->lazy_svc, 5);
            memory_region_init_io(&s->console_regs, OBJECT(s),
                                  &d850_console_reg_ops, s,
                                  "nikon-d850.lazy-regs", 0x20);
            memory_region_add_subregion_overlap(sysmem, D850_CONSOLE_TX_PA,
                                                &s->console_regs, 1);
            s->console_rx = g_byte_array_new();
            if (s->console_input) {
                gchar *data = NULL;
                gsize size = 0;
                GError *err = NULL;

                if (g_file_get_contents(s->console_input, &data, &size,
                                        &err)) {
                    g_byte_array_append(s->console_rx,
                                        (const guint8 *)data, size);
                    g_free(data);
                } else {
                    g_clear_error(&err);
                }
            }
            info_report("nikon-d850: lazy console armed (%u input bytes)",
                        s->console_rx->len);
        }

        if (g_getenv("D850_CONSOLE_MIN")) {
            uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);
            uint32_t *obj;

            if (!dram) {
                error_report("nikon-d850: console-min needs the 0x80000000 "
                             "DRAM alias");
                exit(1);
            }
            memcpy(dram + (D850_CONSOLE_STUB_PA - D850_CONSOLE_DRAM_BASE),
                   d850_console_stub, sizeof(d850_console_stub));
            obj = (uint32_t *)(dram +
                               (D850_CONSOLE_OBJ_PA - D850_CONSOLE_DRAM_BASE));
            obj[0] = 0x100;
            obj[1] = 1;
            obj[2] = 0;
            obj[3] = 0;
            /* [0x4007C3D0] is read through the VA->PA alias (0x8007C3D0). */
            stl_le_p(dram + 0x7C3D0, D850_CONSOLE_OBJ);
            memory_region_init_io(&s->console_regs, OBJECT(s),
                                  &d850_console_reg_ops, s,
                                  "nikon-d850.console-regs", 0x20);
            memory_region_add_subregion_overlap(sysmem, D850_CONSOLE_TX_PA,
                                                &s->console_regs, 1);
            memory_region_init_io(&s->console_svc, OBJECT(s),
                                  &d850_console_svc_ops, s,
                                  "nikon-d850.console-svc", 4);
            memory_region_add_subregion_overlap(sysmem, 0x8007C5D0,
                                                &s->console_svc, 3);
            s->console_rx = g_byte_array_new();
            if (s->console_input) {
                gchar *data = NULL;
                gsize size = 0;
                GError *err = NULL;

                if (!g_file_get_contents(s->console_input, &data, &size,
                                         &err)) {
                    error_report("nikon-d850: cannot read console-input "
                                 "'%s': %s", s->console_input,
                                 err ? err->message : "unknown error");
                    g_clear_error(&err);
                    exit(1);
                }
                g_byte_array_append(s->console_rx, (const guint8 *)data, size);
                g_free(data);
            }
            info_report("nikon-d850: console-min object 0x%08x stub 0x%08x, "
                        "%u input bytes", D850_CONSOLE_OBJ, D850_CONSOLE_STUB,
                        s->console_rx->len);
        }

        if (s->bootrom_tables && (s->bootrom_tables_base & 0xfff)) {
            error_report("nikon-d850: boot-tables-base 0x%08" PRIx64
                         " must be 4 KiB aligned",
                         s->bootrom_tables_base);
            exit(1);
        }

        /* 0x1037CCC0 copies 0x9000 bytes here and builds the LPAE root;
         * map a clean 64 KiB page so the real reset can do it itself. */
        memory_region_init_ram(&s->boottbl, NULL, "nikon-d850.bootram",
                               D850_BOOTRAM_SIZE, &error_fatal);
        memory_region_add_subregion(sysmem, D850_BOOTRAM_BASE,
                                    &s->boottbl);
        memory_region_init_io(&s->bootarg, OBJECT(s), &d850_bootarg_ops,
                              s, "nikon-d850.bootarg", D850_BOOTARG_SIZE);
        memory_region_add_subregion_overlap(sysmem, D850_BOOTARG_BASE,
                                            &s->bootarg, 1);
        memory_region_init_io(&s->boottimer, OBJECT(s), &d850_boottimer_ops,
                              s, "nikon-d850.boottimer",
                              D850_BOOT_TIMER_SIZE);
        memory_region_add_subregion(sysmem, D850_BOOT_TIMER_BASE,
                                    &s->boottimer);
        memory_region_init_io(&s->bootstatus, OBJECT(s), &d850_bootstatus_ops,
                              s, "nikon-d850.bootstatus",
                              D850_BOOT_STATUS_SIZE);
        memory_region_add_subregion(sysmem, D850_BOOT_STATUS_BASE,
                                    &s->bootstatus);
        memory_region_init_io(&s->bootarg_hi, OBJECT(s), &d850_bootarg_ops,
                              s, "nikon-d850.bootarg-hi", 0x458);
        memory_region_add_subregion_overlap(sysmem, 0x800E8000,
                                            &s->bootarg_hi, 2);
        /* 0x400E8464 is a second global that must hold the same device
         * object pointer as 0x4007C3D0.  Alias the DRAM word rather than
         * copying a stale value; without it the stock boot reads 0 here
         * and faults on the +0xC store at 0x400009B8 (DFAR 0xC). */
        memory_region_init_alias(&s->console_dev, OBJECT(s),
                                 "nikon-d850.console-dev",
                                 &s->dram8000, 0x7C3D0, 4);
        memory_region_add_subregion_overlap(sysmem, 0x800E8464,
                                            &s->console_dev, 3);

        if (s->disp_base) {
            memory_region_init_io(&s->disp_mr, OBJECT(s), &d850_disp_ops, s,
                                  "nikon-d850.disp", 4);
            memory_region_add_subregion_overlap(sysmem, 0xFFD70000,
                                                &s->disp_mr, 4);
            info_report("nikon-d850: 0xFFD70000 serves 0x%08" PRIx64,
                        s->disp_base);
        }
        /* FIXTURE (not a model): the head at 0x400EA064 is read after heap
         * init has built the empty bins, so serve the test nodes lazily
         * instead of writing them before the guest clears the heap. */
        if (g_getenv("D850_HEAP_FIXTURE")) {
            memory_region_init_io(&s->heap_fixture, OBJECT(s),
                                  &d850_heap_large_ops, s,
                                  "nikon-d850.heap-large", 4);
            memory_region_add_subregion_overlap(sysmem, 0x800EA064,
                                                &s->heap_fixture, 3);
            memory_region_init_io(&s->heap_fixture_small, OBJECT(s),
                                  &d850_heap_small_ops, s,
                                  "nikon-d850.heap-small", 4);
            memory_region_add_subregion_overlap(sysmem, 0x800EA060,
                                                &s->heap_fixture_small, 3);
            info_report("nikon-d850: heap fixture at small/large bin heads");
        }
        if (g_getenv("D850_SVC_RELOC")) {
            /* Fixture-level table relocation.  The boot's heap hands out
             * 0x400F7660 and the alloc wrapper's zero-fill wipes the 0x28
             * entry marker at 0x400F7674.  The table base comes from one
             * literal (0x40013064 -> 0x400F6CB0, end = base + 0x1E00 in the
             * init at 0x40012D14), so point it at a scratch area instead. */
            uint8_t *dram = memory_region_get_ram_ptr(&s->dram8000);
            stl_le_p(dram + 0x13064, 0x40140000);
            if (s->bootrom_ram) {
                stl_le_p(s->bootrom_ram + 0x13064, 0x40140000);
            }
            info_report("nikon-d850: service table base literal -> "
                        "0x40140000 (dram + bootrom)");
        }
        if (g_getenv("D850_SVC_STICKY")) {
            memory_region_init_io(&s->svc_marker_sticky, OBJECT(s),
                                  &d850_svc_marker_ops, s,
                                  "nikon-d850.svc-marker-sticky", 4);
            memory_region_add_subregion_overlap(sysmem, 0x800F7674,
                                                &s->svc_marker_sticky, 4);
            memory_region_init_io(&s->svc_bitmap_sticky, OBJECT(s),
                                  &d850_svc_bitmap_ops, s,
                                  "nikon-d850.svc-bitmap-sticky", 4);
            memory_region_add_subregion_overlap(sysmem, 0x800F52E0,
                                                &s->svc_bitmap_sticky, 4);
            info_report("nikon-d850: class-1 permission bitmap sticky at "
                        "0x800F52E0");
            info_report("nikon-d850: service-0x28 marker sticky at "
                        "0x800F7674");
        }
        if (g_getenv("D850_SVC_PROBE")) {
            memory_region_init_io(&s->svc_table_probe, OBJECT(s),
                                  &d850_svc_table_ops, s,
                                  "nikon-d850.svc-table-probe", 0x1E00);
            memory_region_add_subregion_overlap(sysmem, 0x800F6CB0,
                                                &s->svc_table_probe, 4);
            info_report("nikon-d850: service table probe at 0x800F6CB0");
        }
        if (g_getenv("D850_SVC_HDR_PROBE")) {
            memory_region_init_io(&s->svc_hdr_probe, OBJECT(s),
                                  &d850_svc_hdr_ops, s,
                                  "nikon-d850.svc-hdr-probe", 0x40);
            memory_region_add_subregion_overlap(sysmem, 0x8007C6E8,
                                                &s->svc_hdr_probe, 4);
            info_report("nikon-d850: service header probe at 0x8007C6E8");
        }
        if (s->pool_cursor) {
            stl_le_p((uint8_t *)memory_region_get_ram_ptr(&s->dram8000) +
                     0x7C564, (uint32_t)s->pool_cursor);
            info_report("nikon-d850: pool cursor 0x%08" PRIx64
                        " stored at PA 0x8007C564", s->pool_cursor);
        }
        if (s->pool_end) {
            /* Plain DRAM poke: the guest reads 0x4007C568 once the MMU maps
             * 0x40000000 to 0x80000000, and nothing writes that word. */
            stl_le_p((uint8_t *)memory_region_get_ram_ptr(&s->dram8000) +
                     0x7C568, (uint32_t)s->pool_end);
            info_report("nikon-d850: pool end 0x%08" PRIx64
                        " stored at PA 0x8007C568", s->pool_end);
        }
        /* Z9 first-failure: the first unmodelled accesses are plain
         * peripheral register blocks; back them with RAM so writes are
         * visible and reads return what was written. */
        if (g_getenv("D850_DOORBELL")) {
            memory_region_init_io(&s->doorbell, OBJECT(s),
                                  &d850_doorbell_ops, s,
                                  "nikon-d850.doorbell", 0x1000);
            memory_region_add_subregion_overlap(sysmem, 0x912D0000,
                                                &s->doorbell, 3);
            memory_region_init_alias(&s->doorbell_va, OBJECT(s),
                                     "nikon-d850.doorbell-va",
                                     &s->doorbell, 0, 0x1000);
            memory_region_add_subregion_overlap(sysmem, 0x512D0000,
                                                &s->doorbell_va, 3);
            info_report("nikon-d850: doorbell at VA 0x512d0000 / PA 0x912d0000");
        }

        if (g_getenv("D850_PERIPH")) {
            memory_region_init_ram(&s->periph5100, NULL,
                                   "nikon-d850.periph5100", 0x1000,
                                   &error_fatal);
            memory_region_add_subregion_overlap(sysmem, 0x51000000,
                                                &s->periph5100, 2);
            memory_region_init_ram(&s->periph5120, NULL,
                                   "nikon-d850.periph5120", 0x1000,
                                   &error_fatal);
            memory_region_add_subregion_overlap(sysmem, 0x51200000,
                                                &s->periph5120, 2);
            memory_region_init_ram(&s->periph512d, NULL,
                                   "nikon-d850.periph512d", 0x1000,
                                   &error_fatal);
            memory_region_add_subregion_overlap(sysmem, 0x512D0000,
                                                &s->periph512d, 2);
            memory_region_init_ram(&s->periph51a0, NULL,
                                   "nikon-d850.periph51a0", 0x10000,
                                   &error_fatal);
            memory_region_add_subregion_overlap(sysmem, 0x51A00000,
                                                &s->periph51a0, 2);
            info_report("nikon-d850: peripheral blocks modelled "
                        "(0x51000000, 0x51200000, 0x512D0000)");
        }

        /* Blanket model for the 0x51xxxxxx peripheral register space:
         * plain RAM at low priority, so specifically modelled blocks still
         * win.  Use with strict=on to walk the Z9 first-failure list. */
        if (g_getenv("D850_PERIPH_BIG")) {
            /* Leave 0x51340000-0x5134FFFF to the timer model: the probe
             * handler already serves the free-running counter there. */
            memory_region_init_ram(&s->periph5x, NULL,
                                   "nikon-d850.periph5x", 0x340000,
                                   &error_fatal);
            memory_region_add_subregion_overlap(sysmem, 0x51000000,
                                                &s->periph5x, 0);
            memory_region_init_ram(&s->periph5x_b, NULL,
                                   "nikon-d850.periph5x.b", 0xcb0000,
                                   &error_fatal);
            memory_region_add_subregion_overlap(sysmem, 0x51350000,
                                                &s->periph5x_b, 0);
            info_report("nikon-d850: 0x51xxxxxx modelled as RAM "
                        "(0x51340000 left to the timer)");
        }

        /* 0x5E0014EC is the core-release register: CPU0 sets bit23 and
         * sevs, the secondary core waits for that bit.  Model the 4 KiB
         * block as plain RAM so writes are visible to both cores. */
        memory_region_init_ram(&s->core_rel, NULL, "nikon-d850.core-rel",
                               0x10000, &error_fatal);
        memory_region_add_subregion_overlap(sysmem, 0x5E001000,
                                            &s->core_rel, 2);

        if (g_getenv("D850_SERVICE_ACK")) {
            memory_region_init_io(&s->svc_mr, OBJECT(s), &d850_svc_ops, s,
                                  "nikon-d850.svc", 4);
            memory_region_add_subregion_overlap(sysmem, 0x8007C5D4,
                                                &s->svc_mr, 4);
            s->svc_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, d850_svc_ack, s);
            info_report("nikon-d850: service ack model at 0x8007C5D4");
        }

        /* The 0x800E845C/0x800E8460 words are the two-A-core MPIDR
         * rendezvous (D850 helper at 0x1037D048: mrc MPIDR, offset 4*cpuid,
         * str 1 to 0x800E845C+offset).  Faking them from the host defeats the
         * real mechanism, so the stub is opt-in via D850_PEER_STUB only. */
        if (g_getenv("D850_PEER_STUB")) {
            memory_region_init_io(&s->bootpeer, OBJECT(s), &d850_bootpeer_ops,
                                  s, "nikon-d850.bootpeer",
                                  D850_BOOT_PEER_SIZE);
            memory_region_add_subregion_overlap(sysmem, D850_BOOT_PEER_BASE,
                                                &s->bootpeer, 1);
        }
        memory_region_init_io(&s->bootstatus2, OBJECT(s), &d850_bootstatus_ops,
                              s, "nikon-d850.bootstatus2",
                              D850_BOOT_STATUS2_SIZE);
        memory_region_add_subregion(sysmem, D850_BOOT_STATUS2_BASE,
                                    &s->bootstatus2);
        /* RAM-backed register files: read-back the last written value.  This
         * removes the catch-all probes and keeps the block's table/register
         * state consistent for later reads. */
        memory_region_init_ram(&s->reg3000, NULL, "nikon-d850.reg3000",
                               0x1000, &error_fatal);
        memory_region_add_subregion(sysmem, 0x30001000, &s->reg3000);
        memory_region_init_ram(&s->regc011, NULL, "nikon-d850.regc011",
                               0x2000, &error_fatal);
        memory_region_add_subregion(sysmem, 0xC0110000, &s->regc011);
        memory_region_init_ram(&s->lowscratch, NULL, "nikon-d850.lowscratch",
                               0x10000, &error_fatal);
        memory_region_add_subregion(sysmem, 0x00700000, &s->lowscratch);
        memory_region_init_ram(&s->reg2e, NULL, "nikon-d850.reg2e",
                               0x2000, &error_fatal);
        memory_region_add_subregion(sysmem, 0x2E000000, &s->reg2e);
        memory_region_init_ram(&s->reg5430, NULL, "nikon-d850.reg5430",
                               0x1000, &error_fatal);
        memory_region_add_subregion_overlap(sysmem, 0x54300000,
                                            &s->reg5430, 1);
        memory_region_init_io(&s->reset2110, OBJECT(s), &d850_reset2110_ops,
                              s, "nikon-d850.reset2110", 0x2000);
        memory_region_add_subregion(sysmem, 0x21100000, &s->reset2110);

        if (s->bootrom_tables) {
            uint64_t *t;
            unsigned n;
            uint64_t off = s->bootrom_tables_base - D850_BOOTRAM_BASE;

            if (off + 0x2000 > D850_BOOTRAM_SIZE) {
                error_report("nikon-d850: boot-tables-base 0x%08" PRIx64
                             " is outside the 0x%08" PRIx64
                             " boot RAM window",
                             s->bootrom_tables_base,
                             (uint64_t)D850_BOOTRAM_BASE);
                exit(1);
            }
            t = (uint64_t *)memory_region_get_ram_ptr(&s->boottbl);
            t += off / 8;
            for (n = 0; n < 4; n++) {
                /* LPAE level-1 block: valid, 1 GiB, AF=1, SH=inner, AP=rw */
                t[n] = ((uint64_t)n << 30) | 0x701;
                t[0x1000 / 8 + n] = ((uint64_t)n << 30) | 0x701;
            }
            stl_le_p(s->bootarg_data + D850_BOOTARG_SLOT,
                     (uint32_t)s->bootrom_arg);
            info_report("nikon-d850: bootrom tables at 0x%08" PRIx64
                        ", [0x%" PRIx64 "] = 0x%08" PRIx32,
                        s->bootrom_tables_base, (uint64_t)D850_BOOT_SCRATCH_REG,
                        (uint32_t)s->bootrom_arg);
        } else {
            info_report("nikon-d850: boot RAM at 0x%08" PRIx64
                        " (%" PRIu64 " bytes), real reset builds the tables",
                        (uint64_t)D850_BOOTRAM_BASE,
                        (uint64_t)D850_BOOTRAM_SIZE);
        }
    }

    /* E5 boot-ROM fixture: the in-image init points TTBR1 at 0x40000000 and
     * TTBR0 at 0x40001000 and enables LPAE.  Install two 4-entry LPAE level-1
     * tables (1 GiB blocks, identity) there so the MMU-on fetch can resolve.
     * This is a fixture, not a dump of the real boot ROM: it only satisfies
     * translation, it does not provide the boot ROM's code or services. */
    if (s->e5_tables) {
        uint64_t blob[0x2000 / 8] = { 0 };
        unsigned n;

        if (s->vbr_on) {
            error_report("nikon-d850: e5-tables and virtual-boot-rom both map "
                         "0x40000000; enable only one");
            exit(1);
        }
        if (!s->aux2_size) {
            s->aux2_base = D850_HANDLER_BASE;
            s->aux2_size = D850_HANDLER_SIZE;
        }
        if (s->aux2_base != D850_HANDLER_BASE || s->aux2_size < 0x2000) {
            error_report("nikon-d850: e5-tables needs aux2-base=0x40000000 "
                         "and aux2-size >= 0x2000");
            exit(1);
        }
        for (n = 0; n < 4; n++) {
            /* LPAE level-1 block: valid, 1 GiB, AF=1, SH=inner, AP=rw EL1 */
            blob[n] = ((uint64_t)n << 30) | 0x701;
            blob[0x1000 / 8 + n] = ((uint64_t)n << 30) | 0x701;
        }
        rom_add_blob_fixed("d850.e5-lpae", blob, sizeof(blob),
                           D850_HANDLER_BASE);
        info_report("nikon-d850: e5-tables fixture installed at 0x%08" PRIx64
                    " (LPAE identity, 1 GiB blocks)",
                    (uint64_t)D850_HANDLER_BASE);
    }

    /* Optional handler RAM (E5 D850 vectors point at 0x4002xxxx). */
    if (s->aux2_size) {
        memory_region_init_ram(&s->aux2, NULL, "nikon-d850.aux2",
                               s->aux2_size, &error_fatal);
        memory_region_add_subregion(sysmem, s->aux2_base, &s->aux2);
    }

    /* D780 boot SRAM, high stacks and the 0x20022300 poll word. */
    if (s->e6_prep) {
        uint8_t ready[4];

        memory_region_init_ram(&s->e6sram, NULL, "nikon-d850.e6sram",
                               0x10000, &error_fatal);
        memory_region_add_subregion(sysmem, 0x04000000, &s->e6sram);
        memory_region_init_ram(&s->e6stack, NULL, "nikon-d850.e6stack",
                               0x4000000, &error_fatal);
        memory_region_add_subregion(sysmem, 0xC0000000, &s->e6stack);
        if (!s->auxram_size) {
            memory_region_init_ram(&s->auxram, NULL, "nikon-d850.e6ram",
                                   4 * MiB, &error_fatal);
            memory_region_add_subregion(sysmem, D850_AUXRAM_BASE,
                                        &s->auxram);
        }
        stl_le_p(ready, 1);
        rom_add_blob_fixed("d850.e6-ready", ready, sizeof(ready), 0x20022300);
        rom_add_blob_fixed("d850.e6-ready2", ready, sizeof(ready), 0x20070008);
    }

    /* EXPEED 4 register-block stubs: A2/AD/AE/A340. */
    if (s->io_stub) {
        static const struct {
            uint64_t base;
            uint32_t size;
            const char *name;
        } blocks[4] = {
            { D850_IO_A2_BASE, D850_IO_A2_SIZE, "a2" },
            { D850_IO_AD_BASE, D850_IO_AD_SIZE, "ad" },
            { D850_IO_AE_BASE, D850_IO_AE_SIZE, "ae" },
            { D850_IO_A340_BASE, D850_IO_A340_SIZE, "a340" },
        };
        int b;

        for (b = 0; b < 4; b++) {
            struct D850IoStub *st = g_new0(struct D850IoStub, 1);

            st->base = blocks[b].base;
            st->size = blocks[b].size;
            st->regs = g_new0(uint32_t, blocks[b].size / 4);
            memory_region_init_io(&st->mr, OBJECT(s), &d850_io_stub_ops, st,
                                  g_strdup_printf("nikon-d850.io-%s",
                                                  blocks[b].name),
                                  blocks[b].size);
            memory_region_add_subregion(sysmem, blocks[b].base, &st->mr);
            s->io_blocks[b] = st;
        }
    }

    /* Catch-all diagnostics.  The window is always present: strict mode
     * changes the contract from "log and continue" to "log and stop", so
     * the first missing access still leaves an address in qemu.log. */
    memory_region_init_io(&s->probe, OBJECT(s), &d850_probe_ops, s,
                          "nikon-d850.probe", D850_PROBE_SIZE);
    memory_region_add_subregion_overlap(sysmem, 0, &s->probe,
                                        D850_PROBE_PRIORITY);

    /* Virtual 0x40000000 boot ROM: map handler RAM and place "bx lr" stubs
     * at the D850/D5 exception-vector targets so the image can run without the
     * real boot ROM. */
    if (s->vbr_on) {
        static const uint32_t stubs[] = {
            0x4002DFA0, 0x4002DFC0, 0x4002E050, 0x4002E070, 0x4002E0C8,
            0x4002E0D8, 0x4002E0E8, 0x4002E0F8, 0x4002E108, 0x4002E10C,
            0x4002E12C,
        };
        static const uint8_t bx_lr[4] = { 0x1e, 0xff, 0x2f, 0xe1 };
        unsigned n;

        memory_region_init_ram(&s->vbr, NULL, "nikon-d850.vbr",
                               0x40000, &error_fatal);
        memory_region_add_subregion(sysmem, 0x40000000, &s->vbr);
        for (n = 0; n < ARRAY_SIZE(stubs); n++) {
            rom_add_blob_fixed("d850.vbr", bx_lr, sizeof(bx_lr), stubs[n]);
        }
    }

    /* Low memory: the entry stores a word at address 0 and reads it back,
     * so the first 64 KiB must be writable RAM.  A four-byte halt window
     * sits at the assisted return address: fetching it ends the run. */
    memory_region_init_ram(&s->lowram, NULL, "nikon-d850.lowram",
                           D850_LOWRAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, D850_LOWRAM_BASE, &s->lowram);
    memory_region_init_io(&s->halt, NULL, &d850_halt_ops, s,
                          "nikon-d850.halt", 4);
    memory_region_add_subregion_overlap(sysmem, D850_HALT_TRAMPOLINE,
                                        &s->halt, 1);

    /* CPUs.  The firmware is ARMv7-A Thumb-2 with VFP/NEON; Cortex-A9 is
     * the working hypothesis for EXPEED 4.  -cpu overrides it. */
    for (i = 0; i < a15_count; i++) {
        Object *cpuobj = object_new(machine->cpu_type);

        qdev_realize(DEVICE(cpuobj), NULL, &error_fatal);
    }

    /* Cortex-A9 MPCore private block (GIC + timers + watchdog).  A non-A9
     * CPU (D780/E6 uses Cortex-A15-class cores with UDIV) gets a generic
     * GIC at the same distributor/CPU-interface offsets instead. */
    if (!strcmp(machine->cpu_type, ARM_CPU_TYPE_NAME("cortex-a9"))) {
        mpcore = qdev_new(TYPE_A9MPCORE_PRIV);
        qdev_prop_set_uint32(mpcore, "num-cpu", a15_count);
        qdev_prop_set_uint32(mpcore, "num-irq", D850_GIC_NUM_IRQ);
        busdev = SYS_BUS_DEVICE(mpcore);
        sysbus_realize_and_unref(busdev, &error_fatal);
        sysbus_mmio_map(busdev, 0, s->mpcore_base);
        for (i = 0; i < a15_count; i++) {
            DeviceState *cpudev = DEVICE(qemu_get_cpu(i));

            sysbus_connect_irq(busdev, i,
                               qdev_get_gpio_in(cpudev, D850_CPU_IRQ));
            sysbus_connect_irq(busdev, i + a15_count,
                               qdev_get_gpio_in(cpudev, D850_CPU_FIQ));
            sysbus_connect_irq(busdev, i + 2 * a15_count,
                               qdev_get_gpio_in(cpudev, D850_CPU_VIRQ));
            sysbus_connect_irq(busdev, i + 3 * a15_count,
                               qdev_get_gpio_in(cpudev, D850_CPU_VFIQ));
        }
    } else {
        DeviceState *gic = qdev_new(TYPE_ARM_GIC);

        qdev_prop_set_uint32(gic, "num-cpu", a15_count);
        qdev_prop_set_uint32(gic, "num-irq", D850_GIC_NUM_IRQ);
        busdev = SYS_BUS_DEVICE(gic);
        sysbus_realize_and_unref(busdev, &error_fatal);
        sysbus_mmio_map(busdev, 0, s->mpcore_base + 0x1000);
        sysbus_mmio_map(busdev, 1, s->mpcore_base + 0x2000);
        for (i = 0; i < a15_count; i++) {
            DeviceState *cpudev = DEVICE(qemu_get_cpu(i));

            sysbus_connect_irq(busdev, i,
                               qdev_get_gpio_in(cpudev, D850_CPU_IRQ));
            sysbus_connect_irq(busdev, i + a15_count,
                               qdev_get_gpio_in(cpudev, D850_CPU_FIQ));
        }
    }

    /* Candidate serial block. */
    memory_region_init_io(&s->uart, OBJECT(s), &d850_uart_ops, s,
                          "nikon-d850.uart", D850_UART_SIZE);
    memory_region_add_subregion(sysmem, D850_UART_BASE, &s->uart);
    if (serial_hd(0)) {
        qemu_chr_fe_init(&s->chr, serial_hd(0), &error_abort);
        qemu_chr_fe_set_handlers(&s->chr, d850_serial_can_read,
                                 d850_serial_read, d850_serial_event,
                                 NULL, s, NULL, true);
    }

    /* Payload goes in last, after the RAM window exists. */
    d850_load_payload(s, payload, s->payload_base,
                      s->payload_base >= D850_RAM_BASE
                      ? machine->ram_size - (s->payload_base - D850_RAM_BASE)
                      : s->flash_size - (s->payload_base - D850_FLASH_BASE));

    entry = s->entry == UINT64_MAX ? D850_ENTRY_ADDR : s->entry;
    if (strcmp(s->boot, "stub") != 0) {
        start = entry;
    } else if (s->mmu_bringup) {
        start = d850_build_boot_mmu(machine, s);
    } else {
        start = D850_BOOT_STUB;
    }

    for (i = 0; i < a15_count; i++) {
        CPUState *cs = qemu_get_cpu(i);
        ARMCPU *cpu = ARM_CPU(cs);

        if (!strcmp(s->boot, "stub")) {
            /* M1: start where the real chain starts and let b1010 hand
             * control to a1010.  SVC mode with IRQ/FIQ masked, a stack near
             * the top of DRAM, LR=0 so an unexpected return is visible. */
            cpu->env.uncached_cpsr = ARM_CPU_MODE_SVC | CPSR_I | CPSR_F;
            cpu->env.thumb = 0;
            cpu->env.regs[13] = D850_RAM_BASE + machine->ram_size
                                - D850_BOOT_STUB_SP_DELTA;
            cpu->env.regs[14] = 0;
            memset(&cpu->env.regs[0], 0,
                   sizeof(cpu->env.regs[0]) * 13);
            cpu_set_pc(cs, start);
        } else {
            /* Assisted startup: supply the SVC state and a stack the real
             * boot ROM would have provided; LR points at the halt window so
             * a stray `pop {..., pc}` is visible.  With the correct payload
             * base (0x10020000) the reset word is a real handler and this
             * path is only needed for `--init` experiments. */
            cpu->env.uncached_cpsr = ARM_CPU_MODE_SVC | CPSR_I | CPSR_F;
            cpu->env.thumb = 0;
            /* The real boot ROM enables VFP before the payload; the assisted
             * entry does not.  The reconstructed stage-2 reaches VFP
             * instructions early, so enable CP10/CP11 and FPEXC.EN here. */
            cpu->env.cp15.cpacr_el1 = 0x00F00000;
            cpu->env.vfp.xregs[ARM_VFP_FPEXC] = 1 << 30;
            cpu->env.regs[13] = D850_RAM_BASE + machine->ram_size - 0x100;
            cpu->env.regs[14] = D850_HALT_TRAMPOLINE;
            cpu->env.regs[0] = 0;
            cpu_set_pc(cs, entry);
        }
    }

    if (s->mcore_path) {
        d850_add_mcore(s);
        if (s->mbox_path) {
            s->mbox_hook_timer = timer_new_ms(QEMU_CLOCK_REALTIME,
                                              d850_mbox_tick, s);
            timer_mod(s->mbox_hook_timer,
                      qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 100);
        }
    }
    if (!s->console) {
        s->monitor_console_timer = timer_new_ms(QEMU_CLOCK_REALTIME,
                                                d850_monitor_console_tick,
                                                s);
        timer_mod(s->monitor_console_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 100);
    }

    if (s->lcd_base) {
        s->lcd_timer = timer_new_ms(QEMU_CLOCK_REALTIME, d850_lcd_tick, s);
        timer_mod(s->lcd_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 2000);
    }

    info_report("nikon-d850: boot=%s, payload=%s @ 0x%08" PRIx64
                ", flash=%s"
                ", start=0x%08" PRIx64 ", ram=%" PRIu64 " MiB, cpus=%u"
                "%s%s%s%s%s%s%s%s%s%s%s%s",
                s->boot, payload, s->payload_base,
                flash ? flash : "(none)",
                start,
                machine->ram_size / MiB, a15_count,
                s->strict ? ", strict" : "",
                s->thumb_fix ? ", thumb-fix" : "",
                s->vector_fix ? ", vector-fix" : "",
                s->veneer_slot ? ", veneer-slot" : "",
                s->loader_copies ? ", loader-copies" : "",
                s->io_stub ? ", io-stub" : "",
                s->flash_size != D850_FLASH_SIZE ? ", custom-flash" : "",
                s->auxram_size ? ", aux-ram" : "",
                s->e5_tables ? ", e5-tables" : "",
                s->bootrom_path ? ", bootrom" : "",
                s->bootrom_tables ? ", bootrom-tables" : "",
                s->mmu_table ? ", mmu-table" : "");
}

static void nikon_d850_instance_init(Object *obj)
{
    NikonD850MachineState *s = NIKON_D850_MACHINE(obj);

    {
        const char *pe = g_getenv("D850_POOL_END");

        if (pe) {
            s->pool_end = g_ascii_strtoull(pe, NULL, 0);
        }

        {
            const char *db = g_getenv("D850_DISPLAY_BASE");

            if (db) {
                s->disp_base = g_ascii_strtoull(db, NULL, 0);
            }
        }

        {
            const char *pc = g_getenv("D850_POOL_CURSOR");

            if (pc) {
                s->pool_cursor = g_ascii_strtoull(pc, NULL, 0);
            }
        }
    }

    s->entry = UINT64_MAX;
    s->payload_base = D850_PAYLOAD_BASE;
    s->boot = g_strdup("entry");
    s->a1010_base = D850_A1010_BASE;
    s->flash_size = D850_FLASH_SIZE;
    s->thumb_fix = false;
    s->vector_fix = false;
    s->veneer_slot = 0;
    s->loader_copies = false;
    s->io_stub = false;
    s->e6_prep = false;
    s->vbr_on = false;
    s->e5_tables = false;
    s->bootrom_path = NULL;
    s->bootrom_tables = false;
    s->bootrom_thumb = false;
    s->boot_context = false;
    s->bootrom_tables_base = D850_BOOT_TABLES_BASE;
    s->bootrom_arg = D850_BOOT_ARG_DEFAULT;
    s->mmu_bringup = false;
    s->mmu_table = 0;
    s->auxram_size = 0;
    s->aux2_base = 0;
    s->aux2_size = 0;
    s->mpcore_base = D850_MPCORE_BASE;
    s->uart_status = 0x03;
    s->lcd_width = 640;
    s->lcd_height = 480;
    s->lcd_format = g_strdup("argb8888");
    s->lcd_out = g_strdup("lcd.ppm");
}

static void nikon_d850_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);
    static const char *const valid_cpu_types[] = {
        ARM_CPU_TYPE_NAME("cortex-a9"),
        ARM_CPU_TYPE_NAME("cortex-a7"),
        ARM_CPU_TYPE_NAME("cortex-a15"),
        NULL
    };

    mc->desc = "Nikon D850 validation prototype (EXPEED 5 / E5, boot-ROM experiments)";
    mc->init = nikon_d850_init;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-a15");
    mc->valid_cpu_types = valid_cpu_types;
    mc->max_cpus = 3;
    mc->min_cpus = 1;
    mc->default_ram_size = 128 * MiB;
    mc->default_ram_id = "nikon-d850.ram";

    object_class_property_add_str(oc, "payload",
                                  nikon_d850_get_payload,
                                  nikon_d850_set_payload);
    object_class_property_set_description(oc, "payload",
        "Path to the decrypted main payload (normally b1330_<ver>.bin)");
    object_class_property_add_str(oc, "flash",
                                  nikon_d850_get_flash,
                                  nikon_d850_set_flash);
    object_class_property_set_description(oc, "flash",
        "Path to an optional second flash image (legacy cross-model runs; "
        "the D850 profile loads everything with 'payload')");
    object_class_property_add(oc, "entry", "uint64",
                              nikon_d850_get_entry, nikon_d850_set_entry,
                              NULL, NULL);
    object_class_property_set_description(oc, "entry",
        "Initial PC; default is the D850 reset word target (0x1037CBA8)");
    object_class_property_add(oc, "payload-base", "uint64",
                              nikon_d850_get_payload_base,
                              nikon_d850_set_payload_base, NULL, NULL);
    object_class_property_set_description(oc, "payload-base",
        "Address the b1330 image is loaded at (default 0x10000000, the "
        "D850 flash window)");
    object_class_property_add_bool(oc, "strict",
                                   nikon_d850_get_strict,
                                   nikon_d850_set_strict);
    object_class_property_set_description(oc, "strict",
        "Stop the run at the first unmodelled MMIO access (logs d850-strict:)");

    object_class_property_add(oc, "poolend", "uint64",
                              nikon_d850_get_pool_end,
                              nikon_d850_set_pool_end, NULL, NULL);
    object_class_property_set_description(oc, "poolend",
        "Value read back from 0x8007C568 (the block-allocator pool end); "
        "0 leaves the stock behaviour untouched");

    object_class_property_add_str(oc, "boot-mode",
                                  nikon_d850_get_boot,
                                  nikon_d850_set_boot);
    object_class_property_set_description(oc, "boot-mode",
        "Startup mode: 'entry' (default, assisted D850 start at --entry) or "
        "'stub' (legacy EXPEED-4 boot chain)");
    object_class_property_add(oc, "a1010-base", "uint64",
                              nikon_d850_get_a1010_base,
                              nikon_d850_set_a1010_base, NULL, NULL);
    object_class_property_set_description(oc, "a1010-base",
        "Address where the a1010 module is mapped inside the flash window (default 0x10018000)");
    object_class_property_add_bool(oc, "thumb-fix",
                                   nikon_d850_get_thumb_fix,
                                   nikon_d850_set_thumb_fix);
    object_class_property_set_description(oc, "thumb-fix",
        "Patch the in-memory bx literal to 0x1002CB8D so a1010 is entered in Thumb state");
    object_class_property_add_bool(oc, "mmu-bringup",
                                   nikon_d850_get_mmu_bringup,
                                   nikon_d850_set_mmu_bringup);
    object_class_property_set_description(oc, "mmu-bringup",
        "Supply the boot ROM's identity page table and TTBR0/DACR before the "
        "stub enables the MMU (default on; use off only to experiment)");
    object_class_property_add(oc, "mpcore-base", "uint64",
                              nikon_d850_get_mpcore_base,
                              nikon_d850_set_mpcore_base, NULL, NULL);
    object_class_property_set_description(oc, "mpcore-base",
        "Cortex-A9 MPCore (GIC/timers/watchdog) base; default 0xE000E000, "
        "inherited from the EXPEED-4 prototype until D850 makes its own "
        "access");
    object_class_property_add(oc, "flash-size", "uint64",
                              nikon_d850_get_flash_size,
                              nikon_d850_set_flash_size, NULL, NULL);
    object_class_property_set_description(oc, "flash-size",
        "Flash window size (default 32 MiB, enough for the 25.7 MB D850 "
        "b1330 image; up to 64 MiB)");
    object_class_property_add(oc, "aux-ram-size", "uint64",
                              nikon_d850_get_auxram_size,
                              nikon_d850_set_auxram_size, NULL, NULL);
    object_class_property_set_description(oc, "aux-ram-size",
        "Optional RAM bank at 0x20000000 (0 = disabled); e.g. 4M for the "
        "0x201E2000 page-table experiment");
    object_class_property_add(oc, "aux2-base", "uint64",
                              nikon_d850_get_aux2_base,
                              nikon_d850_set_aux2_base, NULL, NULL);
    object_class_property_set_description(oc, "aux2-base",
        "Optional handler-RAM base (E5 D850 vectors point at 0x40000000)");
    object_class_property_add(oc, "aux2-size", "uint64",
                              nikon_d850_get_aux2_size,
                              nikon_d850_set_aux2_size, NULL, NULL);
    object_class_property_set_description(oc, "aux2-size",
        "Optional handler-RAM size (64 KiB multiple, up to 64 MiB)");
    object_class_property_add(oc, "mmu-table", "uint64",
                              nikon_d850_get_mmu_table,
                              nikon_d850_set_mmu_table, NULL, NULL);
    object_class_property_set_description(oc, "mmu-table",
        "Place the identity table at this address and leave config slot "
        "0x100F48C0 to the flash image (0 = auto at top of DRAM)");
    object_class_property_add_bool(oc, "vector-fix",
                                   nikon_d850_get_vector_fix,
                                   nikon_d850_set_vector_fix);
    object_class_property_set_description(oc, "vector-fix",
        "Install a minimal ARM vector table at 0x90020000 (SVC returns "
        "with the Thumb bit restored, IRQ/FIQ return, faults spin)");
    object_class_property_add(oc, "veneer-slot", "uint64",
                              nikon_d850_get_veneer_slot,
                              nikon_d850_set_veneer_slot, NULL, NULL);
    object_class_property_set_description(oc, "veneer-slot",
        "Payload offset of one ldr-pc veneer target to mark as Thumb (0 = off)");
    object_class_property_add_bool(oc, "loader-copies",
                                   nikon_d850_get_loader_copies,
                                   nikon_d850_set_loader_copies);
    object_class_property_set_description(oc, "loader-copies",
        "Apply the four descriptor-table (dest,src,size) flash-to-RAM copies "
        "to the in-memory payload before boot");
    object_class_property_add_bool(oc, "io-stub",
                                   nikon_d850_get_io_stub,
                                   nikon_d850_set_io_stub);
    object_class_property_set_description(oc, "io-stub",
        "Map the A2/AD/AE/A340 register blocks as a register file and report "
        "0xAE00060C as ready (diagnostic)");
    object_class_property_add_bool(oc, "e6-prep",
                                   nikon_d850_get_e6_prep,
                                   nikon_d850_set_e6_prep);
    object_class_property_set_description(oc, "e6-prep",
        "D780 prep: turn the page table at payload+0x10000 into identity "
        "sections and map boot SRAM 0x04000000 plus stacks at 0xC0000000");
    object_class_property_add_bool(oc, "virtual-boot-rom",
                                   nikon_d850_get_vbr,
                                   nikon_d850_set_vbr);
    object_class_property_set_description(oc, "virtual-boot-rom",
        "Map 0x40000000 as RAM and place bx lr stubs at the E5 handler "
        "addresses (diagnostic; the real boot ROM contents are unknown)");
    object_class_property_add_bool(oc, "e5-tables",
                                   nikon_d850_get_e5_tables,
                                   nikon_d850_set_e5_tables);
    object_class_property_set_description(oc, "e5-tables",
        "Map 0x40000000 as handler RAM and install LPAE identity tables at "
        "0x40000000/0x40001000 (fixture for the missing E5 boot ROM tables)");
    object_class_property_add_str(oc, "bootrom",
                                  nikon_d850_get_bootrom,
                                  nikon_d850_set_bootrom);
    object_class_property_set_description(oc, "bootrom",
        "Optional reconstructed 512 KiB image for 0x40000000 (experimental)");
    object_class_property_add_str(oc, "mbox",
                                  nikon_d850_get_mbox,
                                  nikon_d850_set_mbox);
    object_class_property_set_description(oc, "mbox",
        "Optional host file mapped as a 4 KiB shared mailbox at 0x900F0000");
    object_class_property_add_str(oc, "mcore-image",
                                  nikon_d850_get_mcore,
                                  nikon_d850_set_mcore);
    object_class_property_set_description(oc, "mcore-image",
        "Optional a1330 image for an embedded Cortex-M4 co-sim core");
    object_class_property_add_bool(oc, "bootrom-tables",
                                   nikon_d850_get_bootrom_tables,
                                   nikon_d850_set_bootrom_tables);
    object_class_property_set_description(oc, "bootrom-tables",
        "Install LPAE identity tables for the bootrom and preset [0x400E8450]");
    object_class_property_add_bool(oc, "bootrom-thumb",
                                   nikon_d850_get_bootrom_thumb,
                                   nikon_d850_set_bootrom_thumb);
    object_class_property_set_description(oc, "bootrom-thumb",
        "Set bit0 of the in-image 0x40028FF8 hand-off literal (default off)");
    object_class_property_add_bool(oc, "boot-context",
                                   nikon_d850_get_boot_context,
                                   nikon_d850_set_boot_context);
    object_class_property_set_description(oc, "boot-context",
        "Preset [0x400A761C]=1 to skip the uninitialized stage-2 callback");
    object_class_property_add_bool(oc, "watch",
                                   nikon_d850_get_watch,
                                   nikon_d850_set_watch);
    object_class_property_set_description(oc, "watch",
        "Log guest writes in the bootrom control page 0x4007C000..0x4007CFFF "
        "(shell table 0x4007C3B8, console object 0x4007C3D0, service slot "
        "0x4007C5D0) with the writing PC");
    object_class_property_add_bool(oc, "readwatch",
                                   nikon_d850_get_readwatch,
                                   nikon_d850_set_readwatch);
    object_class_property_set_description(oc, "readwatch",
        "Log reads of the console-object literal at 0x40001F28 and its "
        "0x80001F28 DRAM alias, with the reading PC");
    object_class_property_add_bool(oc, "console",
                                   nikon_d850_get_console,
                                   nikon_d850_set_console);
    object_class_property_set_description(oc, "console",
        "Fabricate the console object and the 0x4007C5D0 service stub so the "
        "boot monitor's prompt/getc work against the serial chardev");
    object_class_property_add_str(oc, "console-input",
                                  nikon_d850_get_console_input,
                                  nikon_d850_set_console_input);
    object_class_property_set_description(oc, "console-input",
        "File whose bytes are fed to the fabricated console as input");
    object_class_property_add(oc, "bootrom-tables-base", "uint64",
                              nikon_d850_get_bootrom_tables_base,
                              nikon_d850_set_bootrom_tables_base, NULL, NULL);
    object_class_property_set_description(oc, "bootrom-tables-base",
        "LPAE table base for bootrom-tables (default 0x40708000)");
    object_class_property_add(oc, "bootrom-arg", "uint64",
                              nikon_d850_get_bootrom_arg,
                              nikon_d850_set_bootrom_arg, NULL, NULL);
    object_class_property_set_description(oc, "bootrom-arg",
        "Value written to [0x400E8450] for bootrom-tables "
        "(default 0x00708000)");

    object_class_property_add(oc, "lcd-base", "uint64",
                              nikon_d850_get_lcd_base,
                              nikon_d850_set_lcd_base, NULL, NULL);
    object_class_property_set_description(oc, "lcd-base",
        "Guest framebuffer base for the optional PPM dump (0 = disabled)");
    object_class_property_add(oc, "lcd-width", "uint32",
                              nikon_d850_get_lcd_width,
                              nikon_d850_set_lcd_width, NULL, NULL);
    object_class_property_set_description(oc, "lcd-width",
        "Framebuffer width in pixels (default 640)");
    object_class_property_add(oc, "lcd-height", "uint32",
                              nikon_d850_get_lcd_height,
                              nikon_d850_set_lcd_height, NULL, NULL);
    object_class_property_set_description(oc, "lcd-height",
        "Framebuffer height in pixels (default 480)");
    object_class_property_add(oc, "lcd-stride", "uint32",
                              nikon_d850_get_lcd_stride,
                              nikon_d850_set_lcd_stride, NULL, NULL);
    object_class_property_set_description(oc, "lcd-stride",
        "Framebuffer stride in bytes (0 = width * bytes-per-pixel)");
    object_class_property_add_str(oc, "lcd-format",
                                  nikon_d850_get_lcd_format,
                                  nikon_d850_set_lcd_format);
    object_class_property_set_description(oc, "lcd-format",
        "argb8888 (default), rgb888 or rgb565");
    object_class_property_add_str(oc, "lcd-out",
                                  nikon_d850_get_lcd_out,
                                  nikon_d850_set_lcd_out);
    object_class_property_set_description(oc, "lcd-out",
        "PPM output path (default lcd.ppm)");
}

static const TypeInfo nikon_d850_info = {
    .name = TYPE_NIKON_D850_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(NikonD850MachineState),
    .instance_init = nikon_d850_instance_init,
    .class_init = nikon_d850_class_init,
    .interfaces = arm_machine_interfaces,
};

static void nikon_d850_register_types(void)
{
    type_register_static(&nikon_d850_info);
}

type_init(nikon_d850_register_types);

/* ================================================================== */
/* Nikon D850 M-core (Firmware A / a1330) validation prototype        */
/* ================================================================== */
/*
 * The D850 carries a second, Cortex-M class core whose firmware is the
 * "Firmware A" image (a1330, 1 MiB, BE8: little-endian Thumb code with a
 * big-endian vector table).  This machine is deliberately minimal -- 1 MiB
 * flash at 0, 256 KiB SRAM at 0x20000000, and a catch-all diagnostic window.
 * It exists to answer one question at a time: which peripheral does the
 * M-core touch first, and how far does its reset path get before a modelled
 * device is required?
 *
 * The image is a local, user-supplied input; nothing is embedded here.
 */

#define TYPE_NIKON_D850_MCORE_MACHINE MACHINE_TYPE_NAME("nikon-d850-mcore")

#define MCORE_FLASH_SIZE (1 * MiB)
#define MCORE_SRAM_BASE  0x20000000ULL
#define MCORE_SRAM_SIZE  (256 * KiB)

typedef struct NikonD850McoreState {
    MachineState parent;
    MemoryRegion board;         /* passed to armv7m as the physical space */
    MemoryRegion flash;         /* a1330 at 0x00000000                    */
    MemoryRegion sram;          /* MSP lives near the top of this bank    */
    MemoryRegion probe;         /* catch-all diagnostic window            */
    ARMv7MState armv7m;
    MemoryRegion scb;           /* BE8-visible CPACR/VTOR shim            */
    MemoryRegion mbox;          /* optional shared-file mailbox (co-sim)  */
    char *mbox_path;
    MemoryRegion a15ram;        /* optional A15 test payload at 0x10020000 */
    MemoryRegion a15_low;       /* A-core vectors/globals at 0x0            */
    MemoryRegion a15_flash;     /* stock A-core payload at 0x10000000       */
    MemoryRegion a15_rom;       /* stock bootrom at 0x40000000              */
    MemoryRegion a15_dram;      /* stock A-core DRAM at 0x90000000          */
    MemoryRegion a15_pt;        /* A-core page-table/framebuffer 0x80000000 */
    MemoryRegion a15_bootarg;   /* 0x800E8000 bootarg/peer page             */
    MemoryRegion a15_mmio;      /* first observed A-core MMIO page          */
    MemoryRegion a15_mmio2;     /* second observed A-core MMIO page         */
    MemoryRegion a15_mmio3;     /* third observed A-core MMIO page          */
    MemoryRegion a15_mmio4;     /* fourth observed A-core MMIO page         */
    MemoryRegion a15_mmio5;     /* fifth observed A-core MMIO page          */
    MemoryRegion a15_mmio6;     /* sixth observed A-core MMIO page          */
    MemoryRegion a15_mmio7;     /* seventh observed A-core MMIO page        */
    MemoryRegion a15_timer_alias; /* identity alias of the timer page       */
    MemoryRegion a15_mmio_id1;  /* identity aliases for pre-MMU early boot  */
    MemoryRegion a15_mmio_id2;
    MemoryRegion a15_mmio_id3;
    MemoryRegion a15_mmio_id4;
    MemoryRegion a15_mmio_id6;
    MemoryRegion a15_mmio8;
    MemoryRegion a15_mmio_id8;
    MemoryRegion a15_mmio9;
    MemoryRegion a15_mmio_id9;
    MemoryRegion a15_mmio10;
    MemoryRegion a15_mmio_id10;
    MemoryRegion a15_aux;       /* A-core boot auxiliary RAM at 0x30000000 */
    MemoryRegion a15_aux2;      /* A-core boot auxiliary RAM at 0x21000000 */
    MemoryRegion a15_aux3;      /* A-core boot auxiliary RAM at 0x21100000 */
    MemoryRegion a15_pt_ns;     /* forced NS page-table entry for 0x21100000 */
    MemoryRegion mbox_a;        /* sysmem alias of mbox at 0x900F0000       */
    ARMCPU *a15;
    char *a15_path;
    char *a15_bootrom;
    bool a15_stock;
    uint32_t scb_regs[0x100 / 4];
    uint8_t *image;
    uint8_t *flash_image;
    gsize image_size;
    bool strict;
    uint64_t probe_events;
} NikonD850McoreState;

DECLARE_INSTANCE_CHECKER(NikonD850McoreState, NIKON_D850_MCORE,
                         TYPE_NIKON_D850_MCORE_MACHINE)

static uint32_t mcore_guest_pc(void)
{
    CPUState *cs = current_cpu;

    return cs ? ARM_CPU(cs)->env.regs[15] : 0;
}

static uint64_t mcore_probe_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850McoreState *s = opaque;

    if (s->strict) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "mcore-strict: pc=0x%08x rd addr=0x%08" HWADDR_PRIx
                      " size=%u (first unmodelled access, stopping)\n",
                      mcore_guest_pc(), addr, size);
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
        return 0;
    }

    if (s->probe_events < 256 || (s->probe_events % 1024) == 0) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "mcore-probe: pc=0x%08x rd addr=0x%08" HWADDR_PRIx
                      " size=%u (unmodelled read, returning 0)\n",
                      mcore_guest_pc(), addr, size);
    }
    s->probe_events++;
    return 0;
}

static void mcore_probe_write(void *opaque, hwaddr addr, uint64_t value,
                              unsigned size)
{
    NikonD850McoreState *s = opaque;

    if (s->strict) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "mcore-strict: pc=0x%08x wr addr=0x%08" HWADDR_PRIx
                      " size=%u value=0x%08" PRIx64
                      " (first unmodelled access, stopping)\n",
                      mcore_guest_pc(), addr, size, value);
        qemu_system_shutdown_request(SHUTDOWN_CAUSE_GUEST_SHUTDOWN);
        return;
    }

    if (s->probe_events < 256 || (s->probe_events % 1024) == 0) {
        qemu_log_mask(LOG_GUEST_ERROR,
                      "mcore-probe: pc=0x%08x wr addr=0x%08" HWADDR_PRIx
                      " size=%u value=0x%08" PRIx64
                      " (unmodelled write)\n",
                      mcore_guest_pc(), addr, size, value);
    }
    s->probe_events++;
}

static const MemoryRegionOps mcore_probe_ops = {
    .read = mcore_probe_read,
    .write = mcore_probe_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
    .impl.min_access_size = 1,
    .impl.max_access_size = 8,
};

/*
 * Diagnostic register file for the first M-core peripherals seen in the
 * reset path: 0x400F2000 (clock/reset-ish) and 0x400F3000 (command/status,
 * polled).  Reads return the last written value, which is enough to satisfy
 * the write/read-back handshakes in the reset code; it is not a model of the
 * hardware.  Reuses the A-core D850IoStub register-file ops.
 */
static void mcore_add_regfile(NikonD850McoreState *s, uint64_t base,
                              uint32_t size, const char *name)
{
    D850IoStub *st = g_new0(D850IoStub, 1);

    st->base = base;
    st->size = size;
    st->regs = g_new0(uint32_t, size / 4);
    memory_region_init_io(&st->mr, OBJECT(s), &d850_io_stub_ops, st, name,
                          size);
    memory_region_add_subregion(&s->board, base, &st->mr);
}

/*
 * The ARMv7-M NVIC models its system registers as little-endian.  A BE8
 * guest writes 0x2000FC00 to VTOR and 0x00F00000 to CPACR; through the LE
 * NVIC those arrive as 0x00FC0020 and 0x0000F000, so the vector base and the
 * FPU enable are wrong.  This tiny big-endian window shadows just the SCB
 * page and keeps VTOR/CPACR in CPUARMState, which is what the CPU actually
 * uses.  It is a BE8 fixup, not a hardware model.
 */
static uint64_t mcore_scb_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850McoreState *s = opaque;
    CPUARMState *env = &s->armv7m.cpu->env;

    switch (addr) {
    case 0x08:
        return env->v7m.vecbase[M_REG_NS];
    case 0x88:
        return env->v7m.cpacr[M_REG_NS];
    default:
        return (addr < sizeof(s->scb_regs)) ? s->scb_regs[addr / 4] : 0;
    }
}

static void mcore_scb_write(void *opaque, hwaddr addr, uint64_t value,
                            unsigned size)
{
    NikonD850McoreState *s = opaque;
    CPUARMState *env = &s->armv7m.cpu->env;

    switch (addr) {
    case 0x08:
        env->v7m.vecbase[M_REG_NS] = value & 0xffffff80u;
        break;
    case 0x88:
        env->v7m.cpacr[M_REG_NS] = value & (0xfu << 20);
        break;
    default:
        if (addr < sizeof(s->scb_regs)) {
            s->scb_regs[addr / 4] = value;
        }
        break;
    }
}

static const MemoryRegionOps mcore_scb_ops = {
    .read = mcore_scb_read,
    .write = mcore_scb_write,
    .endianness = DEVICE_BIG_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

/*
 * The a1330 vector table is stored big-endian while the Thumb code is
 * little-endian (BE8).  QEMU's M-profile reset reads the table with ldl_p
 * (little-endian), so it gets 0x30fa0020/0x0dc20000 instead of the real
 * MSP/PC.  We therefore take SP/PC from the raw file and force CPSR.E so
 * data accesses are big-endian while instruction fetch stays little-endian.
 * The ROM blob is copied into place during the same reset; the reset
 * handler only has to fix up the CPU state.
 */
static void nikon_d850_mcore_reset(void *opaque)
{
    NikonD850McoreState *s = opaque;
    ARMCPU *cpu;
    CPUARMState *env;
    uint32_t sp, pc;

    if (!s->armv7m.cpu || s->image_size < 8) {
        return;
    }
    cpu = s->armv7m.cpu;
    env = &cpu->env;

    sp = ldl_be_p(s->image);
    pc = ldl_be_p(s->image + 4);

    env->regs[13] = sp & ~3u;
    env->regs[15] = pc & ~1u;
    env->thumb = 1;
    env->regs[14] = 0xffffffff;
    env->v7m.exception = 0;
    env->v7m.vecbase[M_REG_NS] = 0;
    env->v7m.control[M_REG_NS] = 0;
    env->uncached_cpsr |= CPSR_E;
    arm_rebuild_hflags(env);
}

static void nikon_d850_dual_a15_mmio_write(void *opaque, hwaddr addr,
                                           uint64_t value, unsigned size);

static uint64_t nikon_d850_dual_a15_mmio_read(void *opaque, hwaddr addr,
                                              unsigned size)
{
    qemu_log_mask(LOG_GUEST_ERROR,
                  "a15-mcore-mmio: rd 0x%08" HWADDR_PRIx " size=%u\n",
                  addr, size);
    return 0;
}

static uint64_t nikon_d850_dual_a15_timer_read(void *opaque, hwaddr addr,
                                               unsigned size)
{
    if (addr == 0x40008 || addr == 0x51340008) {
        uint64_t now = qemu_clock_get_ns(QEMU_CLOCK_REALTIME) / 1000;
        qemu_log_mask(LOG_GUEST_ERROR, "a15-timer: rd 0x%08" HWADDR_PRIx
                      " -> 0x%08" PRIx64 "\n", addr, now);
        return (uint32_t)now;
    }
    return 0;
}

static const MemoryRegionOps nikon_d850_dual_a15_timer_ops = {
    .read = nikon_d850_dual_a15_timer_read,
    .write = nikon_d850_dual_a15_mmio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
};

static void nikon_d850_dual_a15_mmio_write(void *opaque, hwaddr addr,
                                           uint64_t value, unsigned size)
{
    qemu_log_mask(LOG_GUEST_ERROR,
                  "a15-mcore-mmio: wr 0x%08" HWADDR_PRIx
                  " size=%u value=0x%08" PRIx64 "\n",
                  addr, size, value);
}

static const MemoryRegionOps nikon_d850_dual_a15_mmio_ops = {
    .read = nikon_d850_dual_a15_mmio_read,
    .write = nikon_d850_dual_a15_mmio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
};

static uint64_t nikon_d850_dual_a15_status_read(void *opaque, hwaddr addr,
                                                unsigned size)
{
    qemu_log_mask(LOG_GUEST_ERROR,
                  "a15-status: rd 0x%08" HWADDR_PRIx " size=%u\n",
                  addr, size);
    switch (addr) {
    case 0x7000:
    case 0x80018:
        return 0x80000001u;
    case 0x220:
        return 0x80000008u;
    case 0x1c:
    case 0x20:
    case 0x24:
    case 0x2c:
    case 0x30:
    case 0x34:
        return 0x80000000u;
    default:
        return 0x80000000u;
    }
}

static const MemoryRegionOps nikon_d850_dual_a15_status_ops = {
    .read = nikon_d850_dual_a15_status_read,
    .write = nikon_d850_dual_a15_mmio_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
};

static void nikon_d850_dual_a15_dump(void *opaque)
{
    NikonD850McoreState *s = opaque;
    CPUARMState *env = &s->a15->env;

    fprintf(stderr, "a15-state: cpsr=%08x sctlr=%016" PRIx64
             " ttbr0_s=%016" PRIx64 " ttbr1_s=%016" PRIx64
             " tcr=%016" PRIx64 " scr=%016" PRIx64 "\n",
             env->uncached_cpsr, env->cp15.sctlr_el[1],
             env->cp15.ttbr0_s, env->cp15.ttbr1_s, env->cp15.tcr_el[1],
             env->cp15.scr_el3);
    fflush(stderr);
}

static uint64_t nikon_d850_dual_a15_bootarg_read(void *opaque, hwaddr addr,
                                                 unsigned size)
{
    switch (addr) {
    case 0x450:
        return 0x40708000u;
    case 0x45c:
    case 0x460:
        return 1;
    default:
        return 0;
    }
}

static void nikon_d850_dual_a15_bootarg_write(void *opaque, hwaddr addr,
                                              uint64_t value, unsigned size)
{
}

static const MemoryRegionOps nikon_d850_dual_a15_bootarg_ops = {
    .read = nikon_d850_dual_a15_bootarg_read,
    .write = nikon_d850_dual_a15_bootarg_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
};

static uint64_t nikon_d850_dual_a15_ptns_read(void *opaque, hwaddr addr,
                                              unsigned size)
{
    return 0x51000701u;
}

static void nikon_d850_dual_a15_ptns_write(void *opaque, hwaddr addr,
                                           uint64_t value, unsigned size)
{
}

static const MemoryRegionOps nikon_d850_dual_a15_ptns_ops = {
    .read = nikon_d850_dual_a15_ptns_read,
    .write = nikon_d850_dual_a15_ptns_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

static void nikon_d850_dual_a15_reset(void *opaque)
{
    NikonD850McoreState *s = opaque;
    CPUARMState *env;
    if (!s->a15) {
        return;
    }
    env = &s->a15->env;
    if (s->a15_stock) {
        env->regs[15] = 0x1037CBA8;
        env->regs[13] = 0x97ffff00;
        env->uncached_cpsr = 0x13 | CPSR_I | CPSR_F;
        env->thumb = 0;
        env->cp15.cpacr_el1 = 0x00F00000;
        env->vfp.xregs[ARM_VFP_FPEXC] = 1 << 30;
    } else {
        env->regs[15] = 0x10020000;
        env->regs[13] = 0x90000000;
        env->uncached_cpsr = 0x13;
        env->thumb = 0;
    }
    arm_rebuild_hflags(env);
}

static void nikon_d850_mcore_init(MachineState *machine)
{
    NikonD850McoreState *s = NIKON_D850_MCORE(machine);
    DeviceState *dev;
    Clock *clk;
    gsize size = 0;
    GError *err = NULL;
    unsigned i;

    if (!machine->kernel_filename) {
        error_report("nikon-d850-mcore: -kernel FILE (a1330 Firmware A) is "
                     "required");
        exit(1);
    }
    if (!g_file_get_contents(machine->kernel_filename, (gchar **)&s->image,
                             &size, &err)) {
        error_report("%s", err->message);
        g_error_free(err);
        exit(1);
    }
    if (size < 8 || size > MCORE_FLASH_SIZE) {
        error_report("nikon-d850-mcore: image must be 8..%" PRIu64 " bytes",
                     (uint64_t)MCORE_FLASH_SIZE);
        exit(1);
    }
    s->image_size = size;

    /*
     * QEMU's M-profile reset and exception entry read the vector table with
     * ldl_p (little-endian).  The a1330 table is big-endian, so put a
     * word-swapped copy of the 16-entry table in flash for the CPU, while
     * keeping the original big-endian image for SP/PC values.  This is a
     * fixture for QEMU's LE vector fetch, not a modification of the dump.
     */
    s->flash_image = g_memdup2(s->image, s->image_size);
    for (i = 0; i < 0x40 && i + 4 <= s->image_size; i += 4) {
        stl_le_p(s->flash_image + i, ldl_be_p(s->image + i));
    }

    memory_region_init(&s->board, OBJECT(machine), "mcore.board",
                       0x100000000ULL);
    memory_region_init_ram(&s->flash, NULL, "mcore.flash",
                           MCORE_FLASH_SIZE, &error_fatal);
    memory_region_init_ram(&s->sram, NULL, "mcore.sram",
                           MCORE_SRAM_SIZE, &error_fatal);
    memcpy(memory_region_get_ram_ptr(&s->flash), s->flash_image,
           s->image_size);
    memory_region_add_subregion(&s->board, 0, &s->flash);
    memory_region_add_subregion(&s->board, MCORE_SRAM_BASE, &s->sram);

    /* The M-core has no MMU; anything not modelled must leave an address
     * and PC rather than a plausible-looking zero. */
    memory_region_init_io(&s->probe, OBJECT(machine), &mcore_probe_ops, s,
                          "mcore.probe", 0x100000000ULL);
    memory_region_add_subregion_overlap(&s->board, 0, &s->probe, -1000);

    if (s->mbox_path) {
        memory_region_init_ram_from_file(&s->mbox, OBJECT(machine),
                                         "mcore.mbox", 0x1000, 0,
                                         RAM_SHARED, s->mbox_path, 0,
                                         &error_fatal);
        memory_region_add_subregion_overlap(&s->board, 0x30000000,
                                            &s->mbox, 1);
        info_report("nikon-d850-mcore: shared mailbox '%s' at 0x30000000",
                    s->mbox_path);
    }

    if (s->a15_path) {
        gchar *adata = NULL;
        gsize asize = 0;
        GError *aerr = NULL;

        if (!g_file_get_contents(s->a15_path, &adata, &asize, &aerr)) {
            error_report("nikon-d850-mcore: cannot read a15 image '%s': %s",
                         s->a15_path, aerr ? aerr->message : "unknown");
            exit(1);
        }
        if (asize > 0x2000000) {
            error_report("nikon-d850-mcore: a15 image too large");
            exit(1);
        }

        if (s->a15_bootrom || asize > 0x10000) {
            gchar *rom = NULL;
            gsize romsize = 0;
            GError *rerr = NULL;
            uint8_t *p;

            s->a15_stock = true;
            memory_region_init_ram(&s->a15_low, NULL, "mcore.a15low",
                                   0x200000, &error_fatal);
            memory_region_add_subregion(get_system_memory(), 0,
                                        &s->a15_low);
            memory_region_init_ram(&s->a15_flash, NULL, "mcore.a15flash",
                                   0x2000000, &error_fatal);
            p = memory_region_get_ram_ptr(&s->a15_flash);
            memcpy(p + 0x20000, adata, asize);
            memory_region_add_subregion(get_system_memory(), 0x10000000,
                                        &s->a15_flash);
            memory_region_init_ram(&s->a15_dram, NULL, "mcore.a15dram",
                                   0x8000000, &error_fatal);
            memory_region_add_subregion(get_system_memory(), 0x90000000,
                                        &s->a15_dram);
            memory_region_init_ram(&s->a15_pt, NULL, "mcore.a15pt",
                                   0x10000000, &error_fatal);
            memory_region_add_subregion(get_system_memory(), 0x80000000,
                                        &s->a15_pt);
            memory_region_init_io(&s->a15_bootarg, NULL,
                                  &nikon_d850_dual_a15_bootarg_ops, s,
                                  "mcore.a15bootarg", 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x800E8000,
                                        &s->a15_bootarg);
            memory_region_init_io(&s->a15_mmio, NULL,
                                  &nikon_d850_dual_a15_mmio_ops, s,
                                  "mcore.a15mmio", 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x912d0000,
                                        &s->a15_mmio);
            memory_region_init_io(&s->a15_mmio2, NULL,
                                  &nikon_d850_dual_a15_mmio_ops, s,
                                  "mcore.a15mmio2", 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x9e001000,
                                        &s->a15_mmio2);
            memory_region_init_io(&s->a15_mmio3, NULL,
                                  &nikon_d850_dual_a15_status_ops, s,
                                  "mcore.a15mmio3", 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x94300000,
                                        &s->a15_mmio3);
            memory_region_init_io(&s->a15_mmio4, NULL,
                                  &nikon_d850_dual_a15_mmio_ops, s,
                                  "mcore.a15mmio4", 0x200000);
            memory_region_add_subregion(get_system_memory(), 0x95000000,
                                        &s->a15_mmio4);
            memory_region_init_io(&s->a15_mmio6, NULL,
                                  &nikon_d850_dual_a15_status_ops, s,
                                  "mcore.a15mmio6", 0x100000);
            memory_region_add_subregion(get_system_memory(), 0x94000000,
                                        &s->a15_mmio6);
            memory_region_init_io(&s->a15_mmio7, NULL,
                                  &nikon_d850_dual_a15_timer_ops, s,
                                  "mcore.a15mmio7", 0x100000);
            memory_region_add_subregion(get_system_memory(), 0x91300000,
                                        &s->a15_mmio7);
            memory_region_init_alias(&s->a15_timer_alias, NULL,
                                     "mcore.a15timer-id", &s->a15_mmio7,
                                     0, 0x100000);
            memory_region_add_subregion(get_system_memory(), 0x51300000,
                                        &s->a15_timer_alias);
            memory_region_init_alias(&s->a15_mmio_id1, NULL, "mcore.a15id1",
                                     &s->a15_mmio, 0, 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x512d0000,
                                        &s->a15_mmio_id1);
            memory_region_init_alias(&s->a15_mmio_id2, NULL, "mcore.a15id2",
                                     &s->a15_mmio2, 0, 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x5e001000,
                                        &s->a15_mmio_id2);
            memory_region_init_alias(&s->a15_mmio_id3, NULL, "mcore.a15id3",
                                     &s->a15_mmio3, 0, 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x54300000,
                                        &s->a15_mmio_id3);
            memory_region_init_alias(&s->a15_mmio_id4, NULL, "mcore.a15id4",
                                     &s->a15_mmio4, 0, 0x200000);
            memory_region_add_subregion(get_system_memory(), 0x55000000,
                                        &s->a15_mmio_id4);
            memory_region_init_alias(&s->a15_mmio_id6, NULL, "mcore.a15id6",
                                     &s->a15_mmio6, 0, 0x100000);
            memory_region_add_subregion(get_system_memory(), 0x54000000,
                                        &s->a15_mmio_id6);
            memory_region_init_io(&s->a15_mmio8, NULL,
                                  &nikon_d850_dual_a15_status_ops, s,
                                  "mcore.a15mmio8", 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x91200000,
                                        &s->a15_mmio8);
            memory_region_init_alias(&s->a15_mmio_id8, NULL, "mcore.a15id8",
                                     &s->a15_mmio8, 0, 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x51200000,
                                        &s->a15_mmio_id8);
            memory_region_init_io(&s->a15_mmio9, NULL,
                                  &nikon_d850_dual_a15_status_ops, s,
                                  "mcore.a15mmio9", 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x91000000,
                                        &s->a15_mmio9);
            memory_region_init_alias(&s->a15_mmio_id9, NULL, "mcore.a15id9",
                                     &s->a15_mmio9, 0, 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x51000000,
                                        &s->a15_mmio_id9);
            memory_region_init_io(&s->a15_mmio10, NULL,
                                  &nikon_d850_dual_a15_status_ops, s,
                                  "mcore.a15mmio10", 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x97100000,
                                        &s->a15_mmio10);
            memory_region_init_alias(&s->a15_mmio_id10, NULL, "mcore.a15id10",
                                     &s->a15_mmio10, 0, 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x57100000,
                                        &s->a15_mmio_id10);
            memory_region_init_ram(&s->a15_aux, NULL, "mcore.a15aux",
                                   0x100000, &error_fatal);
            memory_region_add_subregion(get_system_memory(), 0x30000000,
                                        &s->a15_aux);
            memory_region_init_ram(&s->a15_aux2, NULL, "mcore.a15aux2",
                                   0x100000, &error_fatal);
            memory_region_add_subregion(get_system_memory(), 0x21000000,
                                        &s->a15_aux2);
            memory_region_init_ram(&s->a15_aux3, NULL, "mcore.a15aux3",
                                   0x100000, &error_fatal);
            memory_region_add_subregion(get_system_memory(), 0x21100000,
                                        &s->a15_aux3);
            if (s->a15_bootrom) {
                if (!g_file_get_contents(s->a15_bootrom, &rom, &romsize,
                                         &rerr)) {
                    error_report("nikon-d850-mcore: cannot read bootrom '%s'",
                                 s->a15_bootrom);
                    exit(1);
                }
                if (romsize > 0x100000) {
                    error_report("nikon-d850-mcore: bootrom too large");
                    exit(1);
                }
                memory_region_init_ram(&s->a15_rom, NULL, "mcore.a15rom",
                                       0x100000, &error_fatal);
                memcpy(memory_region_get_ram_ptr(&s->a15_rom), rom, romsize);
                memory_region_add_subregion(get_system_memory(), 0x40000000,
                                            &s->a15_rom);
                g_free(rom);
            }
            info_report("nikon-d850-mcore: stock A15 payload '%s' at 0x10020000",
                        s->a15_path);
        } else {
            memory_region_init_ram(&s->a15ram, NULL, "mcore.a15ram",
                                   0x10000, &error_fatal);
            memcpy(memory_region_get_ram_ptr(&s->a15ram), adata, asize);
            memory_region_add_subregion(get_system_memory(), 0x10020000,
                                        &s->a15ram);
            info_report("nikon-d850-mcore: A15 test payload '%s' at 0x10020000",
                        s->a15_path);
        }
        if (s->mbox_path) {
            memory_region_init_alias(&s->mbox_a, NULL,
                                     "mcore.mbox-a", &s->mbox, 0, 0x1000);
            memory_region_add_subregion(get_system_memory(), 0x900F0000,
                                        &s->mbox_a);
        }
        {
            CPUState *acs = CPU(object_new("cortex-a15-arm-cpu"));
            ARMCPU *a15 = ARM_CPU(acs);

            acs->memory = get_system_memory();
            a15->secure_memory = get_system_memory();
            a15->has_el3 = true;
            object_property_set_bool(OBJECT(acs), "has_el3", true,
                                     &error_fatal);
            object_property_set_link(OBJECT(acs), "secure-memory",
                                     OBJECT(get_system_memory()), &error_fatal);
            object_property_set_uint(OBJECT(acs), "midr", 0x410FC0F4,
                                     &error_fatal);
            qdev_realize(DEVICE(acs), NULL, &error_fatal);
            acs->as = &address_space_memory;
            s->a15 = a15;
        }
        qemu_register_reset(nikon_d850_dual_a15_reset, s);
        {
            QEMUTimer *dbg = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                          nikon_d850_dual_a15_dump, s);
            timer_mod(dbg, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 1000);
        }
        info_report("nikon-d850-mcore: A15 CPU created (%s)",
                    s->a15_stock ? "stock" : "test");
        g_free(adata);
    }

    /* First two peripherals touched by the a1330 reset path. */
    mcore_add_regfile(s, 0x400F2000, 0x1000, "mcore.clk");
    mcore_add_regfile(s, 0x400F3000, 0x1000, "mcore.cmd");

    object_initialize_child(OBJECT(machine), "armv7m", &s->armv7m,
                            TYPE_ARMV7M);
    dev = DEVICE(&s->armv7m);
    if (!machine->cpu_type) {
        machine->cpu_type = ARM_CPU_TYPE_NAME("cortex-m4");
    }
    qdev_prop_set_string(dev, "cpu-type", machine->cpu_type);
    qdev_prop_set_uint32(dev, "num-irq", 96);
    qdev_prop_set_bit(dev, "enable-bitband", true);
    qdev_prop_set_bit(dev, "vfp", true);
    object_property_set_link(OBJECT(&s->armv7m), "memory",
                             OBJECT(&s->board), &error_fatal);

    clk = clock_new(OBJECT(machine), "mcore.cpuclk");
    clock_set_hz(clk, 100000000);
    qdev_connect_clock_in(dev, "cpuclk", clk);

    /*
     * Reset-handler ordering in QEMU's resettable container is not stable
     * across versions.  Register the state fixup on both sides of the CPU
     * realize so whichever pass runs last has the final say; the call is
     * idempotent and no-ops until armv7m.cpu exists.
     */
    qemu_register_reset(nikon_d850_mcore_reset, s);
    sysbus_realize(SYS_BUS_DEVICE(dev), &error_fatal);

    /* BE8 fixup: shadow the LE NVIC's VTOR/CPACR with a big-endian window. */
    memory_region_init_io(&s->scb, OBJECT(machine), &mcore_scb_ops, s,
                          "mcore.scb", 0x100);
    memory_region_add_subregion_overlap(&s->armv7m.container, 0xE000ED00,
                                        &s->scb, 1);

    qemu_register_reset(nikon_d850_mcore_reset, s);
    nikon_d850_mcore_reset(s);
}

static bool nikon_d850_mcore_get_strict(Object *obj, Error **errp)
{
    return NIKON_D850_MCORE(obj)->strict;
}

static void nikon_d850_mcore_set_strict(Object *obj, bool value, Error **errp)
{
    NIKON_D850_MCORE(obj)->strict = value;
}

static char *nikon_d850_mcore_get_mbox(Object *obj, Error **errp)
{
    return g_strdup(NIKON_D850_MCORE(obj)->mbox_path);
}

static void nikon_d850_mcore_set_mbox(Object *obj, const char *value,
                                      Error **errp)
{
    NikonD850McoreState *s = NIKON_D850_MCORE(obj);

    g_free(s->mbox_path);
    s->mbox_path = g_strdup(value);
}

static char *nikon_d850_mcore_get_a15(Object *obj, Error **errp)
{
    return g_strdup(NIKON_D850_MCORE(obj)->a15_path);
}

static void nikon_d850_mcore_set_a15(Object *obj, const char *value,
                                     Error **errp)
{
    NikonD850McoreState *s = NIKON_D850_MCORE(obj);

    g_free(s->a15_path);
    s->a15_path = g_strdup(value);
}

static char *nikon_d850_mcore_get_a15_bootrom(Object *obj, Error **errp)
{
    return g_strdup(NIKON_D850_MCORE(obj)->a15_bootrom);
}

static void nikon_d850_mcore_set_a15_bootrom(Object *obj, const char *value,
                                             Error **errp)
{
    NikonD850McoreState *s = NIKON_D850_MCORE(obj);

    g_free(s->a15_bootrom);
    s->a15_bootrom = g_strdup(value);
}

static void nikon_d850_mcore_class_init(ObjectClass *oc, const void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Nikon D850 M-core (Firmware A / a1330) validation prototype";
    mc->init = nikon_d850_mcore_init;
    mc->max_cpus = 2;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-m4");

    object_class_property_add_bool(oc, "strict",
                                   nikon_d850_mcore_get_strict,
                                   nikon_d850_mcore_set_strict);
    object_class_property_set_description(oc, "strict",
        "Stop on the first unmodelled access (the access is still logged)");
    object_class_property_add_str(oc, "mbox",
                                  nikon_d850_mcore_get_mbox,
                                  nikon_d850_mcore_set_mbox);
    object_class_property_set_description(oc, "mbox",
        "Optional host file mapped as a 4 KiB shared mailbox at 0x30000000");
    object_class_property_add_str(oc, "a15-image",
                                  nikon_d850_mcore_get_a15,
                                  nikon_d850_mcore_set_a15);
    object_class_property_set_description(oc, "a15-image",
        "Optional A-core test payload loaded at 0x10020000 in the same machine");
    object_class_property_add_str(oc, "a15-bootrom",
                                  nikon_d850_mcore_get_a15_bootrom,
                                  nikon_d850_mcore_set_a15_bootrom);
    object_class_property_set_description(oc, "a15-bootrom",
        "Optional bootrom image for a stock A-core payload at 0x40000000");
}

static const TypeInfo nikon_d850_mcore_info = {
    .name = TYPE_NIKON_D850_MCORE_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(NikonD850McoreState),
    .class_init = nikon_d850_mcore_class_init,
    .interfaces = arm_machine_interfaces,
};

static void nikon_d850_mcore_register_types(void)
{
    type_register_static(&nikon_d850_mcore_info);
}

type_init(nikon_d850_mcore_register_types);

static uint64_t d850_m4_probe_read(void *opaque, hwaddr addr, unsigned size)
{
    return 0;
}

static void d850_m4_probe_write(void *opaque, hwaddr addr, uint64_t value,
                                unsigned size)
{
}

static const MemoryRegionOps d850_m4_probe_ops = {
    .read = d850_m4_probe_read,
    .write = d850_m4_probe_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
};

static uint64_t d850_m4_scb_read(void *opaque, hwaddr addr, unsigned size)
{
    NikonD850MachineState *s = opaque;
    CPUARMState *env = &s->m4.cpu->env;

    switch (addr) {
    case 0x08:
        return env->v7m.vecbase[M_REG_NS];
    case 0x88:
        return env->v7m.cpacr[M_REG_NS];
    default:
        return (addr < sizeof(s->m4scb_regs)) ? s->m4scb_regs[addr / 4] : 0;
    }
}

static void d850_m4_scb_write(void *opaque, hwaddr addr, uint64_t value,
                              unsigned size)
{
    NikonD850MachineState *s = opaque;
    CPUARMState *env = &s->m4.cpu->env;

    switch (addr) {
    case 0x08:
        env->v7m.vecbase[M_REG_NS] = value & 0xffffff80u;
        break;
    case 0x88:
        env->v7m.cpacr[M_REG_NS] = value & (0xfu << 20);
        break;
    default:
        if (addr < sizeof(s->m4scb_regs)) {
            s->m4scb_regs[addr / 4] = value;
        }
        break;
    }
}

static const MemoryRegionOps d850_m4_scb_ops = {
    .read = d850_m4_scb_read,
    .write = d850_m4_scb_write,
    .endianness = DEVICE_BIG_ENDIAN,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .impl.max_access_size = 4,
};

static void d850_mbox_tick(void *opaque)
{
    NikonD850MachineState *s = opaque;
    uint32_t *mb = memory_region_get_ram_ptr(&s->mbox);
    CPUState *a = qemu_get_cpu(0);
    CPUState *b = qemu_get_cpu(1);
    ARMCPU *m = s->m4.cpu;

    if (!mb) {
        return;
    }
    if (a) {
        uint32_t pc = ARM_CPU(a)->env.regs[15];

        if (pc >= 0x40002000 && pc < 0x40003000) {
            mb[0] = 0x41313521; /* "A15!" */
            s->mbox_a_seen = true;
        }
    }
    if (b) {
        uint32_t pc = ARM_CPU(b)->env.regs[15];

        if (pc >= 0x40002000 && pc < 0x40003000) {
            mb[0] = 0x41313521; /* "A15!" */
            s->mbox_a_seen = true;
        }
    }
    if (m && m->env.regs[15] == 0xc05e) {
        mb[2] = 0x4d344f4b; /* "M4OK" */
        s->mbox_m_seen = true;
    }
    if (s->mbox_a_seen && s->mbox_m_seen) {
        mb[4] = 1; /* doorbell/visible flag */
        return;
    }
    timer_mod(s->mbox_hook_timer,
              qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 100);
}

static void d850_monitor_console_tick(void *opaque)
{
    NikonD850MachineState *s = opaque;
    CPUState *a = qemu_get_cpu(0);
    CPUState *b = qemu_get_cpu(1);
    bool at_monitor = false;
    uint8_t *dram;
    uint32_t *obj, *slot;

    if (s->monitor_console_done || s->console) {
        return;
    }
    if (a) {
        uint32_t pc = ARM_CPU(a)->env.regs[15];
        at_monitor |= pc >= 0x40002000 && pc < 0x40003000;
    }
    if (b) {
        uint32_t pc = ARM_CPU(b)->env.regs[15];
        at_monitor |= pc >= 0x40002000 && pc < 0x40003000;
    }
    if (!at_monitor) {
        timer_mod(s->monitor_console_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_REALTIME) + 100);
        return;
    }

    dram = memory_region_get_ram_ptr(&s->dram8000);
    if (!dram) {
        return;
    }
    memcpy(dram + 0x0F0000, d850_console_stub, sizeof(d850_console_stub));
    obj = (uint32_t *)(dram + 0x0F0100);
    obj[0] = 0x100;
    obj[1] = 1;
    obj[2] = 0;
    obj[3] = 0;
    slot = (uint32_t *)(dram + 0x0F0300);
    slot[0] = 0x400F0100;
    slot[1] = 0x400F0000;
    stl_le_p(dram + 0x7C3D0, 0x400F0100);
    stl_le_p(dram + 0x7C5D0, 0x400F0000);
    if (!s->console_rx) {
        s->console_rx = g_byte_array_new();
    }
    /* Feed the scripted input now that the boot has reached the monitor. */
    if (s->console_input && s->console_rx->len == 0) {
        gchar *data = NULL;
        gsize size = 0;
        GError *err = NULL;

        if (g_file_get_contents(s->console_input, &data, &size, &err)) {
            g_byte_array_append(s->console_rx, (const guint8 *)data, size);
            g_free(data);
        } else {
            g_clear_error(&err);
        }
    }
    memory_region_init_io(&s->console_regs, OBJECT(s),
                          &d850_console_reg_ops, s,
                          "nikon-d850.monitor-console", 0x20);
    memory_region_add_subregion_overlap(get_system_memory(), 0x800F0200,
                                        &s->console_regs, 1);
    s->monitor_console_done = true;
    info_report("nikon-d850: post-monitor console installed");
}

static void d850_m4_reset(void *opaque){
    NikonD850MachineState *s = opaque;
    CPUARMState *env;
    uint32_t sp, pc;

    if (!s->m4.cpu || s->mcore_size < 8) {
        return;
    }
    env = &s->m4.cpu->env;
    sp = ldl_be_p(s->mcore_image);
    pc = ldl_be_p(s->mcore_image + 4);
    env->regs[13] = sp & ~3u;
    env->regs[15] = pc & ~1u;
    env->thumb = 1;
    env->regs[14] = 0xffffffff;
    env->v7m.exception = 0;
    env->v7m.vecbase[M_REG_NS] = 0;
    env->v7m.control[M_REG_NS] = 0;
    env->uncached_cpsr |= CPSR_E;
    arm_rebuild_hflags(env);
}

static void d850_add_mcore(NikonD850MachineState *s)
{
    DeviceState *dev;
    GError *err = NULL;
    uint8_t *flash;
    unsigned i;

    if (!g_file_get_contents(s->mcore_path, (gchar **)&s->mcore_image,
                             &s->mcore_size, &err)) {
        error_report("nikon-d850: cannot read mcore image '%s': %s",
                     s->mcore_path, err->message);
        exit(1);
    }
    if (s->mcore_size < 8 || s->mcore_size > 1 * MiB) {
        error_report("nikon-d850: mcore image must be 8..1 MiB");
        exit(1);
    }

    memory_region_init(&s->m4board, OBJECT(s), "d850.m4board",
                       0x100000000ULL);
    memory_region_init_ram(&s->m4flash, NULL, "d850.m4flash",
                           1 * MiB, &error_fatal);
    memory_region_init_ram(&s->m4sram, NULL, "d850.m4sram",
                           256 * KiB, &error_fatal);
    flash = memory_region_get_ram_ptr(&s->m4flash);
    memcpy(flash, s->mcore_image, s->mcore_size);
    for (i = 0; i < 0x40 && i + 4 <= s->mcore_size; i += 4) {
        stl_le_p(flash + i, ldl_be_p(s->mcore_image + i));
    }
    memory_region_add_subregion(&s->m4board, 0, &s->m4flash);
    memory_region_add_subregion(&s->m4board, 0x20000000, &s->m4sram);
    memory_region_init_ram(&s->m4clk, NULL, "d850.m4clk", 0x1000,
                           &error_fatal);
    memory_region_init_ram(&s->m4cmd, NULL, "d850.m4cmd", 0x1000,
                           &error_fatal);
    memory_region_add_subregion(&s->m4board, 0x400F2000, &s->m4clk);
    memory_region_add_subregion(&s->m4board, 0x400F3000, &s->m4cmd);
    memory_region_init_io(&s->m4scb, OBJECT(s), &d850_m4_scb_ops, s,
                          "d850.m4scb", 0x100);
    memory_region_init_io(&s->m4probe, OBJECT(s), &d850_m4_probe_ops, s,
                          "d850.m4probe", 0x100000000ULL);
    memory_region_add_subregion_overlap(&s->m4board, 0, &s->m4probe, -1000);
    if (s->mbox_path) {
        memory_region_init_alias(&s->m4mbox, OBJECT(s), "d850.m4mbox",
                                 &s->mbox, 0, 0x1000);
        memory_region_add_subregion(&s->m4board, 0x30000000, &s->m4mbox);
    }

    object_initialize_child(OBJECT(s), "m4", &s->m4, TYPE_ARMV7M);
    dev = DEVICE(&s->m4);
    qdev_prop_set_string(dev, "cpu-type", ARM_CPU_TYPE_NAME("cortex-m4"));
    qdev_prop_set_uint32(dev, "num-irq", 96);
    qdev_prop_set_bit(dev, "enable-bitband", true);
    qdev_prop_set_bit(dev, "vfp", true);
    object_property_set_link(OBJECT(&s->m4), "memory",
                             OBJECT(&s->m4board), &error_fatal);
    {
        Clock *clk = clock_new(OBJECT(s), "d850.m4cpuclk");

        clock_set_hz(clk, 100000000);
        qdev_connect_clock_in(dev, "cpuclk", clk);
    }
    sysbus_realize(SYS_BUS_DEVICE(dev), &error_fatal);
    memory_region_add_subregion_overlap(&s->m4.container, 0xE000ED00,
                                        &s->m4scb, 1);
    qemu_register_reset(d850_m4_reset, s);
    info_report("nikon-d850: embedded M4 '%s' (%" PRIu64 " bytes)",
                s->mcore_path, (uint64_t)s->mcore_size);
}



