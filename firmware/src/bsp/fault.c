/*
 * fault.c - see fault.h
 */
#include "fault.h"
#include "stm32g4xx.h"

#include <stddef.h>

#define FAULT_MAGIC   0xFA017EADu
#define RAM_START_ADDR 0x20000000u
#define RAM_END_ADDR   0x20020000u      /* 128 KB contiguous SRAM (stm32g474re_flash.ld) */
#define EXC_FRAME_BYTES (8u * sizeof(uint32_t))

/* Survives a software reset: .noinit is neither copied nor zeroed at start-up.
 * After power-on it holds random bits, which magic + checksum guard against. */
static fault_record_t s_saved __attribute__((section(".noinit")));

static fault_record_t s_last;
static bool           s_have_last;
static const char    *s_reset_cause = "?";

static uint32_t record_checksum(const fault_record_t *r)
{
    return r->magic ^ r->pc ^ r->lr ^ r->xpsr
         ^ r->cfsr ^ r->hfsr ^ r->bfar ^ r->mmfar ^ 0xA5A55A5Au;
}

static bool frame_in_ram(const uint32_t *frame)
{
    uintptr_t addr = (uintptr_t)frame;
    return (addr >= RAM_START_ADDR)
        && (addr <= (RAM_END_ADDR - EXC_FRAME_BYTES))
        && ((addr & 3u) == 0u);
}

/* Called from the naked handler below with a pointer to the exception frame
 * the hardware pushed: r0, r1, r2, r3, r12, lr, pc, xpsr.
 * Guard the dereference: if the fault was a wild/overflowed SP outside RAM,
 * reading frame[] would double-fault into Cortex-M4 LOCKUP instead of resetting. */
__attribute__((used, noreturn))
void fault_save_and_reset(const uint32_t *frame)
{
    if (frame_in_ram(frame)) {
        s_saved.pc   = frame[6];
        s_saved.lr   = frame[5];
        s_saved.xpsr = frame[7];
    } else {
        s_saved.pc   = 0u;
        s_saved.lr   = 0u;
        s_saved.xpsr = 0u;
    }
    s_saved.cfsr     = SCB->CFSR;
    s_saved.hfsr     = SCB->HFSR;
    s_saved.bfar     = SCB->BFAR;
    s_saved.mmfar    = SCB->MMFAR;
    s_saved.magic    = FAULT_MAGIC;
    s_saved.checksum = record_checksum(&s_saved);
    __DSB();                         /* the record is in RAM before the reset */
    NVIC_SystemReset();
}

/* Naked: no prologue, so the stack pointer still points at the exception frame.
 * Bit 2 of EXC_RETURN (in LR) says which stack the frame was pushed on. After
 * capturing that pointer in r0, reset SP to _estack so fault_save_and_reset()
 * has a valid stack even when MSP itself overflowed. */
__attribute__((naked))
void HardFault_Handler(void)
{
    __asm volatile(
        "tst   lr, #4              \n"
        "ite   eq                  \n"
        "mrseq r0, msp             \n"
        "mrsne r0, psp             \n"
        "ldr   sp, =_estack        \n"
        "b     fault_save_and_reset\n");
}

void fault_boot_check(void)
{
    if (s_saved.magic == FAULT_MAGIC && s_saved.checksum == record_checksum(&s_saved)) {
        s_last      = s_saved;
        s_have_last = true;
    }
    s_saved.magic    = 0u;
    s_saved.checksum = 0u;

    /* Reset cause: several flags can be set at once; report the most specific. */
    uint32_t csr = RCC->CSR;
    if      (csr & RCC_CSR_LPWRRSTF) { s_reset_cause = "low-power"; }
    else if (csr & RCC_CSR_WWDGRSTF) { s_reset_cause = "window watchdog"; }
    else if (csr & RCC_CSR_IWDGRSTF) { s_reset_cause = "watchdog"; }
    else if (csr & RCC_CSR_SFTRSTF)  { s_reset_cause = s_have_last ? "hard fault" : "software"; }
    else if (csr & RCC_CSR_BORRSTF)  { s_reset_cause = "power-on"; }
    else if (csr & RCC_CSR_OBLRSTF)  { s_reset_cause = "option bytes"; }
    else if (csr & RCC_CSR_PINRSTF)  { s_reset_cause = "pin"; }
    RCC->CSR |= RCC_CSR_RMVF;        /* clear the flags for next time */
}

const fault_record_t *fault_last(void)
{
    return s_have_last ? &s_last : NULL;
}

const char *fault_reset_cause(void)
{
    return s_reset_cause;
}
