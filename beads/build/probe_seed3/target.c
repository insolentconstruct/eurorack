/* Boot, clock and result platform for the Seed3 probe: 480 MHz with caches
 * on, denormals flushed as beads/drivers/system.cc does, IWDG refreshed
 * between blocks, every fault rebooting into ROM DFU. Each result row is one
 * 256-bit flash word at 0x08010000 on, written as soon as it is measured. */
#include <stdint.h>

#define REG(a) (*(volatile uint32_t *)(a))
#define RCC(o) REG(0x58024400u + (o))
#define RCC_CR RCC(0x00u)
#define RCC_CFGR RCC(0x10u)
#define IWDG_KR REG(0x58004800u)
#define IWDG_PR REG(0x58004804u)
#define IWDG_RLR REG(0x58004808u)
#define IWDG_SR REG(0x5800480Cu)
#define FLASH_KEYR1 REG(0x52002004u)
#define FLASH_CR1 REG(0x5200200Cu)
#define FLASH_SR1 REG(0x52002010u)
#define DWT_CTRL REG(0xE0001000u)
#define DWT_CYCCNT REG(0xE0001004u)
#define RESULT_ADDR 0x08010000u
#define BOOT __attribute__((section(".boot"), noinline))

static uint32_t next_row;

BOOT static void delay(volatile uint32_t n) { while (n--) __asm__ volatile("nop"); }

/* PG3 drives BOOT0: a reset then samples it high and enters ROM DFU. */
static inline __attribute__((always_inline)) void assert_boot0(void) {
    RCC(0xE0u) |= (1u << 6);
    (void)RCC(0xE0u);
    REG(0x58021800u) = (REG(0x58021800u) & ~(3u << 6)) | (1u << 6);
    REG(0x58021804u) &= ~(1u << 3);
    REG(0x5802180Cu) &= ~(3u << 6);
    REG(0x58021818u) = (1u << 3);
}

BOOT void probe_kick(void) { IWDG_KR = 0xAAAAu; }

BOOT __attribute__((noreturn)) static void reboot_to_rom_dfu(void) {
    __asm__ volatile("cpsid i");
    RCC(0xD8u) &= ~((1u << 25) | (1u << 27));
    assert_boot0();
    delay(12000000);
    __asm__ volatile("dsb");
    REG(0xE000ED0Cu) = (0x5FAu << 16) | (1u << 2);
    for (;;) __asm__ volatile("nop");
}

/* Eight words into the next erased flash word. */
BOOT void probe_row(const uint32_t *w) {
    if (next_row >= 2000u) return;
    if (FLASH_CR1 & 1u) { FLASH_KEYR1 = 0x45670123u; FLASH_KEYR1 = 0xCDEF89ABu; }
    FLASH_CR1 |= (1u << 1);
    __asm__ volatile("dsb");
    volatile uint32_t *q = (volatile uint32_t *)(RESULT_ADDR + 32u * next_row++);
    for (uint32_t i = 0; i < 8u; ++i) q[i] = w[i];
    __asm__ volatile("dsb");
    while (FLASH_SR1 & (1u << 2)) { }
    FLASH_CR1 &= ~(1u << 1);
    probe_kick();
}

BOOT static int wait_bit(volatile uint32_t *reg, uint32_t mask, uint32_t want) {
    for (uint32_t n = 0; n < 20000000u; ++n) {
        if (((*reg & mask) != 0u) == (want != 0u)) return 1;
    }
    return 0;
}

BOOT static void enable_caches(void) {
    __asm__ volatile("dsb; isb");
    REG(0xE000EF50u) = 0;
    __asm__ volatile("dsb; isb");
    REG(0xE000ED14u) |= (1u << 17);
    __asm__ volatile("dsb; isb");
    REG(0xE000ED84u) = 0;
    __asm__ volatile("dsb");
    uint32_t ccsidr = REG(0xE000ED80u);
    uint32_t sets = (ccsidr >> 13) & 0x7FFFu;
    do {
        uint32_t ways = (ccsidr >> 3) & 0x3FFu;
        do {
            REG(0xE000EF60u) = (sets << 5) | (ways << 30);
        } while (ways-- != 0u);
    } while (sets-- != 0u);
    __asm__ volatile("dsb");
    REG(0xE000ED14u) |= (1u << 16);
    __asm__ volatile("dsb; isb");
}

/* TIM16 captures LSI edges: DWT cycles over 16 periods. */
BOOT static uint32_t cycles_per_16_lsi(void) {
    volatile uint32_t *sr = &REG(0x40014410u);
    *sr = 0;
    if (!wait_bit(sr, 2u, 1u)) return 0;
    uint32_t first = DWT_CYCCNT;
    for (uint32_t i = 0; i < 16u; ++i) {
        *sr = 0;
        if (!wait_bit(sr, 2u, 1u)) return 0;
    }
    return DWT_CYCCNT - first;
}

BOOT static int clock_480(void) {
    RCC(0xF4u) |= (1u << 1); (void)RCC(0xF4u);
    REG(0x5802480Cu) &= ~(1u << 2);
    REG(0x5800042Cu) &= ~1u;
    REG(0x58024818u) |= (3u << 14);
    if (!wait_bit(&REG(0x58024818u), 1u << 13, 1u)) return 0;
    RCC_CR |= (1u << 16);
    if (!wait_bit(&RCC_CR, 1u << 17, 1u)) return 0;
    RCC_CR &= ~(1u << 24);
    if (!wait_bit(&RCC_CR, 1u << 25, 0u)) return 0;
    RCC(0x28u) = (4u << 4) | 2u;
    RCC(0x2Cu) = (2u << 2) | (1u << 16);
    RCC(0x30u) = 239u | (1u << 9);
    RCC_CR |= (1u << 24);
    if (!wait_bit(&RCC_CR, 1u << 25, 1u)) return 0;
    RCC(0x18u) = 0x048u;
    RCC(0x1Cu) = 0x440u;
    RCC(0x20u) = 0x040u;
    RCC_CFGR = (RCC_CFGR & ~7u) | 3u;
    uint32_t n = 0;
    while (n < 20000000u && ((RCC_CFGR >> 3) & 7u) != 3u) ++n;
    if (n == 20000000u) return 0;
    enable_caches();
    REG(0x52002000u) = (REG(0x52002000u) & ~0xFu) | 2u;
    __asm__ volatile("dsb; isb");
    return 1;
}

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss;
void probe_run(void);

#define ROW_HEADER 0x48454144u  /* "HEAD" */
#define ROW_END    0x444F4E45u  /* "DONE" */

BOOT void Reset_Handler(void) {
    assert_boot0();
    IWDG_KR = 0xCCCCu; IWDG_KR = 0x5555u; IWDG_PR = 6u; IWDG_RLR = 1000u;
    for (uint32_t n = 0; n < 2000000u && (IWDG_SR & 3u); ++n) { }
    IWDG_KR = 0xAAAAu;
    /* CP10/CP11 before any VFP instruction, as preflight.py reads it. */
    volatile uint32_t *scs = (volatile uint32_t *)0xE000E000u;
    __asm__ volatile("" : "+r"(scs));
    scs[0xD88u / 4u] |= (0xFu << 20);
    __asm__ volatile("dsb; isb");

    RCC(0xDCu) |= (7u << 29);                 /* D2 SRAM1-3 */
    (void)RCC(0xDCu);
    for (volatile uint32_t *d = &_sdata, *s = &_sidata; d < &_edata; ) *d++ = *s++;
    for (volatile uint32_t *d = &_sbss; d < &_ebss; ) *d++ = 0u;
    /* ITCM ECC: every word written before any narrower access. */
    for (volatile uint64_t *d = (volatile uint64_t *)0x8u;
         d < (volatile uint64_t *)0x10000u; ) *d++ = 0u;

    REG(0xE000EDFCu) |= (1u << 24);
    DWT_CTRL &= ~1u;
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1u;
    next_row = 0;

    RCC(0x74u) |= 1u;                          /* LSI */
    if (!wait_bit(&RCC(0x74u), 2u, 1u)) reboot_to_rom_dfu();
    IWDG_KR = 0x5555u; IWDG_PR = 6u; IWDG_RLR = 1000u;
    wait_bit(&IWDG_SR, 3u, 0u);
    probe_kick();
    RCC(0xF0u) |= (1u << 17); (void)RCC(0xF0u);
    REG(0x40014468u) = 1u; REG(0x40014418u) = 1u; REG(0x40014420u) = 1u;
    REG(0x40014428u) = 0; REG(0x4001442Cu) = 0xFFFFu; REG(0x40014400u) |= 1u;
    uint32_t pre = cycles_per_16_lsi();
    if (!pre || !clock_480()) reboot_to_rom_dfu();
    uint32_t post = cycles_per_16_lsi();
    uint32_t fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr |= (1u << 24);
    __asm__ volatile("vmsr fpscr, %0" :: "r"(fpscr));
    uint32_t head[8] = {ROW_HEADER, post * 1000u / pre, RCC_CFGR,
                        REG(0xE000ED14u), REG(0x52002000u), REG(0x58024818u),
                        fpscr, REG(0x5C001000u)};
    probe_row(head);

    probe_run();

    uint32_t end[8] = {ROW_END, next_row, 0, 0, 0, 0, 0, ROW_END};
    probe_row(end);
    reboot_to_rom_dfu();
}

extern uint32_t _estack;
__attribute__((section(".isr_vector"), used))
void *const vectors[16] = {
    (void *)&_estack, (void *)Reset_Handler,
    (void *)reboot_to_rom_dfu, (void *)reboot_to_rom_dfu,
    (void *)reboot_to_rom_dfu, (void *)reboot_to_rom_dfu,
    (void *)reboot_to_rom_dfu, 0, 0, 0, 0,
    (void *)reboot_to_rom_dfu, (void *)reboot_to_rom_dfu, 0,
    (void *)reboot_to_rom_dfu, (void *)reboot_to_rom_dfu,
};
