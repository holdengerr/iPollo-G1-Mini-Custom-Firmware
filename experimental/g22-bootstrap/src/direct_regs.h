#ifndef G1MINI_RECONSTRUCTION_DIRECT_REGS_H
#define G1MINI_RECONSTRUCTION_DIRECT_REGS_H

#include <stdint.h>

/* Literal MCU-visible MMIO addresses. Names describe observed firmware usage. */
#define G1_REG_ASIC_RESET_RMW              UINT32_C(0x400000a0)
#define G1_REG_ASIC_RESET_SEQUENCE         UINT32_C(0x400000a4)
#define G1_ASIC_RESET_MASK                 UINT32_C(0x00000040)
#define G1_REG_ASIC_CLOCK_PRIMARY_GATE     UINT32_C(0x40000100)
#define G1_REG_ASIC_CLOCK_PRIMARY_CTRL     UINT32_C(0x40000104)
#define G1_REG_ASIC_CLOCK_PRIMARY_SCALAR   UINT32_C(0x40000108)
#define G1_REG_ASIC_CLOCK_SECONDARY_GATE   UINT32_C(0x40000118)
#define G1_REG_ASIC_CLOCK_SECONDARY_CTRL   UINT32_C(0x4000011c)
#define G1_REG_ASIC_CLOCK_SECONDARY_SCALAR UINT32_C(0x40000120)

#define G1_REG_ASIC_BANK_SETUP UINT32_C(0x40010054)
#define G1_ASIC_BANK_COUNT     UINT32_C(16)
#define G1_ASIC_BANK_STRIDE    UINT32_C(0x10000)
#define G1_ASIC_BANK_A_BASE    UINT32_C(0x40100000)
#define G1_ASIC_BANK_B_BASE    UINT32_C(0x41108000)

/* Bank argument is 0..15 in the original initializer. Offsets are in bytes. */
static inline uint32_t g1_bank_a_addr(uint32_t bank, uint32_t offset)
{
    return G1_ASIC_BANK_A_BASE + bank * G1_ASIC_BANK_STRIDE + offset;
}

static inline uint32_t g1_bank_b_addr(uint32_t bank, uint32_t offset)
{
    return G1_ASIC_BANK_B_BASE + bank * G1_ASIC_BANK_STRIDE + offset;
}

#define G1_REG_CORE_START         UINT32_C(0x41000000)
#define G1_REG_CORE_MODE_0C       UINT32_C(0x4100000c)
#define G1_REG_CORE_MODE_10       UINT32_C(0x41000010)
#define G1_REG_CORE_MODE_14       UINT32_C(0x41000014)
#define G1_REG_CORE_MODE_18       UINT32_C(0x41000018)
#define G1_REG_CORE_MODE_1C       UINT32_C(0x4100001c)
#define G1_REG_CORE_MODE_20       UINT32_C(0x41000020)
#define G1_REG_CORE_JOB_META_28   UINT32_C(0x41000028)
#define G1_REG_CORE_JOB_META_2C   UINT32_C(0x4100002c)
#define G1_REG_CORE_PROGRESS      UINT32_C(0x41000030)
#define G1_REG_CORE_MODE_34       UINT32_C(0x41000034)
#define G1_REG_CORE_WORK_COUNT    UINT32_C(0x41000040)
#define G1_REG_CORE_RATE          UINT32_C(0x41000044)
#define G1_REG_CORE_MODE_80       UINT32_C(0x41000080)
#define G1_REG_CORE_READY         UINT32_C(0x41000084)
#define G1_CORE_READY_MASK        UINT32_C(1)
#define G1_REG_CORE_RESULT_88     UINT32_C(0x41000088)
#define G1_REG_CORE_RESULT_8C     UINT32_C(0x4100008c)
#define G1_REG_CORE_JOB_META_90   UINT32_C(0x41000090)
#define G1_REG_CORE_JOB_META_94   UINT32_C(0x41000094)
#define G1_REG_CORE_MODE_B0       UINT32_C(0x410000b0)

#define G1_REG_CORE_PROOF_BASE    UINT32_C(0x41000100)
#define G1_CORE_PROOF_WORDS       UINT32_C(42)
#define G1_REG_CORE_WORK_BASE     UINT32_C(0x41000200)
#define G1_REG_CORE_WORK_LAST     UINT32_C(0x410002e8)
#define G1_REG_CORE_WORK_FRAGMENT UINT32_C(0x410002ec)
#define G1_CORE_WORK_FULL_WORDS   UINT32_C(59)
#define G1_CORE_WORK_WORDS        UINT32_C(60)

/* Index is a zero-based position in the original word traversal. */
static inline uint32_t g1_core_proof_addr(uint32_t index)
{
    return G1_REG_CORE_PROOF_BASE + UINT32_C(4) * index;
}

static inline uint32_t g1_core_work_desc_addr(uint32_t index)
{
    return G1_REG_CORE_WORK_LAST - UINT32_C(4) * index;
}

/* Mode also configures the controller tag register, outside the ASIC windows. */
#define G1_REG_CONTROLLER_TAG UINT32_C(0x4f00000c)

#endif
