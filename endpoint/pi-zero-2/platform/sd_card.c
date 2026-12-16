#include "sd_card.h"

/* BCM283x Arasan SDHCI. GPIO 48–53 route the microSD slot to this host in ALT3. */
#define MMIO(address) (*(volatile uint32_t *)(uintptr_t)(address))
#define SD(offset) MMIO(0x3f300000u + (offset))
#define GPIO(offset) MMIO(0x3f200000u + (offset))
#define TIMER_US MMIO(0x3f003004u)

enum {
    BLKSIZECNT = 4, ARG1 = 8, CMDTM = 12, RESP0 = 16, DATA = 32, STATUS = 36,
    CONTROL0 = 40, CONTROL1 = 44, INTERRUPT = 48, IRPT_MASK = 52, IRPT_EN = 56,
    CONTROL2 = 60,
    CMD_INHIBIT = 1, DATA_INHIBIT = 2,
    CMD_DONE = 1, DATA_DONE = 2, WRITE_READY = 16, READ_READY = 32,
    IRQ_ERRORS = 0xffff8000u,
    CLOCK_INTERNAL = 1, CLOCK_STABLE = 2, CLOCK_SD = 4, RESET_HOST = 1 << 24,
    RESET_LINES = 3 << 25,
    RESP_NONE = 0, RESP_LONG = 1 << 16, RESP_SHORT = 2 << 16, RESP_BUSY = 3 << 16,
    CHECK_CRC = 1 << 19, CHECK_INDEX = 1 << 20, DATA_PRESENT = 1 << 21,
    READ_TRANSFER = 1 << 4, BLOCK_COUNT_ENABLE = 1 << 1,
    R1_ERRORS = 0xfdffe008u,
};
static bool high_capacity, ready;
static uint32_t card_rca;
static sd_card_diagnostics diagnostics;
static volatile uint32_t sd_message[8] __attribute__((aligned(64)));

sd_card_diagnostics sd_card_status(void)
{
    return diagnostics;
}

/* The web core starts using its own mailbox buffer only once the network
 * core is ready. This property call is restricted to early boot. */
static bool controller_property(uint32_t tag, uint32_t id, uint32_t *value, bool write)
{
    volatile uint32_t *mailbox = (volatile uint32_t *)(uintptr_t)0x3f00b880u;
    uint32_t start = TIMER_US;
    while (mailbox[14] & 0x80000000u)
        if ((uint32_t)(TIMER_US - start) >= 100000) return false;

    sd_message[0] = 32;
    sd_message[1] = 0;
    sd_message[2] = tag;
    sd_message[3] = 8;
    sd_message[4] = write ? 8 : 4;
    sd_message[5] = id;
    sd_message[6] = *value;
    sd_message[7] = 0;
    uint32_t token = (uint32_t)(uintptr_t)sd_message | 8u;
    __asm__ volatile("dc cvac, %0; dsb sy" :: "r"(sd_message) : "memory");
    mailbox[8] = token;
    start = TIMER_US;
    do {
        if (mailbox[6] & 0x40000000u) continue;
        if (mailbox[0] != token) continue;
        __asm__ volatile("dsb sy; dc ivac, %0; dsb sy" :: "r"(sd_message) : "memory");
        if (sd_message[1] != 0x80000000u || sd_message[4] != 0x80000008u ||
            sd_message[5] != id) return false;
        *value = sd_message[6];
        return true;
    } while ((uint32_t)(TIMER_US - start) < 100000);
    return false;
}

static void delay_us(uint32_t duration)
{
    uint32_t start = TIMER_US;
    while ((uint32_t)(TIMER_US - start) < duration) {}
}

static bool wait_register(unsigned reg, uint32_t mask, uint32_t value, uint32_t timeout)
{
    uint32_t start = TIMER_US;
    do {
        if ((SD(reg) & mask) == value) return true;
    } while ((uint32_t)(TIMER_US - start) < timeout);
    return false;
}

static bool wait_interrupt(uint32_t flags, uint32_t timeout)
{
    uint32_t start = TIMER_US;
    do {
        uint32_t pending = SD(INTERRUPT);
        if (pending & IRQ_ERRORS) {
            diagnostics.irq = pending;
            return false;
        }
        if ((pending & flags) == flags) {
            SD(INTERRUPT) = flags;
            return true;
        }
    } while ((uint32_t)(TIMER_US - start) < timeout);
    diagnostics.irq = SD(INTERRUPT);
    return false;
}

static bool command(unsigned index, uint32_t arg, uint32_t flags)
{
    diagnostics.command = index;
    diagnostics.irq = 0;
    unsigned inhibit = CMD_INHIBIT;
    if ((flags & DATA_PRESENT) || (flags & RESP_BUSY) == RESP_BUSY) inhibit |= DATA_INHIBIT;
    if (!wait_register(STATUS, inhibit, 0, 100000)) return false;
    SD(INTERRUPT) = UINT32_MAX;
    SD(ARG1) = arg;
    SD(CMDTM) = (uint32_t)index << 24 | flags;
    if (!wait_interrupt(CMD_DONE, 100000)) return false;
    return (flags & RESP_BUSY) != RESP_BUSY || wait_interrupt(DATA_DONE, 400000);
}

static bool command_r1(unsigned index, uint32_t arg, uint32_t mode)
{
    return command(index, arg, mode | CHECK_CRC | CHECK_INDEX) && !(SD(RESP0) & R1_ERRORS);
}

static void clock_off(void)
{
    SD(CONTROL1) &= ~CLOCK_SD;
}

static bool transfer_data(unsigned index, uint32_t arg, uint8_t *sector, bool write)
{
    SD(BLKSIZECNT) = (1u << 16) | IP_SECTOR_SIZE;
    uint32_t mode = RESP_SHORT | DATA_PRESENT | BLOCK_COUNT_ENABLE | (write ? 0 : READ_TRANSFER);
    if (!command_r1(index, arg, mode) || !wait_interrupt(write ? WRITE_READY : READ_READY, 250000))
        return false;
    for (unsigned i = 0; i < IP_SECTOR_SIZE; i += 4) {
        if (write) {
            SD(DATA) = (uint32_t)sector[i] | (uint32_t)sector[i + 1] << 8 |
                       (uint32_t)sector[i + 2] << 16 | (uint32_t)sector[i + 3] << 24;
        } else {
            uint32_t word = SD(DATA);
            for (unsigned byte = 0; byte < 4; byte++)
                sector[i + byte] = (uint8_t)(word >> (8 * byte));
        }
    }
    return wait_interrupt(DATA_DONE, 500000);
}

static bool identify_card(bool emmc, uint32_t *ocr)
{
    uint32_t start = TIMER_US;
    do {
        if (!emmc && !command_r1(55, 0, RESP_SHORT)) return false;
        if (!command(emmc ? 1 : 41, 0x40ff8000u, RESP_SHORT)) return false;
        *ocr = SD(RESP0);
        if (*ocr & (1u << 31)) return (*ocr & 0x00ff8000u) != 0;
        delay_us(10000);
    } while ((uint32_t)(TIMER_US - start) < 1500000);
    return false;
}

bool sd_card_init(void)
{
    ready = false;
    diagnostics.phase = 1;
    uint32_t power = 3, clock_hz = 0;
    if (!controller_property(0x00028001u, 0, &power, true) || (power & 3u) != 1)
        return false;
    diagnostics.phase = 2;
    if (!controller_property(0x00030002u, 1, &clock_hz, false) ||
        clock_hz < 1000000u || clock_hz > 400000000u) return false;

    GPIO(16) = (GPIO(16) & ~(63u << 24)) | (63u << 24);
    GPIO(20) = (GPIO(20) & ~4095u) | 4095u;
    GPIO(0x94) = 2;
    delay_us(5);
    GPIO(0x9c) = 0x3eu << 16;
    delay_us(5);
    GPIO(0x94) = 0;
    GPIO(0x9c) = 0;
    __asm__ volatile("dsb sy" ::: "memory");

    diagnostics.phase = 3;
    SD(CONTROL1) = RESET_HOST;
    if (!wait_register(CONTROL1, RESET_HOST, 0, 100000)) return false;
    SD(CONTROL0) = 0;
    SD(CONTROL2) = 0;
    SD(IRPT_EN) = 0;
    SD(IRPT_MASK) = 0xfffffeffu;
    diagnostics.phase = 4;
    /* In divided mode the counter uses half the effective divisor. */
    uint32_t divider = (clock_hz + 799999u) / 800000u;
    SD(CONTROL1) = 0x000e0000u | ((divider & 0xffu) << 8) |
                   ((divider & 0x300u) >> 2) | CLOCK_INTERNAL;
    if (!wait_register(CONTROL1, CLOCK_STABLE, CLOCK_STABLE, 100000)) return false;
    SD(CONTROL1) |= CLOCK_SD;
    delay_us(5000);

    diagnostics.phase = 5;
    if (!command(0, 0, RESP_NONE)) goto fail;
    bool emmc = !command(8, 0x1aa, RESP_SHORT | CHECK_CRC | CHECK_INDEX) ||
                (SD(RESP0) & 0xfffu) != 0x1aa;
    diagnostics.kind = emmc ? 2 : 1;
    if (emmc) {
        SD(CONTROL1) |= RESET_LINES;
        if (!wait_register(CONTROL1, RESET_LINES, 0, 100000) || !command(0, 0, RESP_NONE))
            goto fail;
    }

    diagnostics.phase = 6;
    uint32_t ocr;
    if (!identify_card(emmc, &ocr)) goto fail;
    high_capacity = (ocr & (1u << 30)) != 0;
    if (emmc && (ocr & (1u << 29))) goto fail;

    diagnostics.phase = 7;
    if (!command(2, 0, RESP_LONG | CHECK_CRC)) goto fail;
    if (emmc) {
        card_rca = 1u << 16;
        if (!command_r1(3, card_rca, RESP_SHORT)) goto fail;
    } else {
        if (!command(3, 0, RESP_SHORT | CHECK_CRC | CHECK_INDEX)) goto fail;
        uint32_t rca = SD(RESP0);
        if ((rca & 0xe000u) || !(card_rca = rca & 0xffff0000u)) goto fail;
    }

    diagnostics.phase = 8;
    if (!command_r1(7, card_rca, RESP_BUSY) ||
        (!high_capacity && !command_r1(16, IP_SECTOR_SIZE, RESP_SHORT))) goto fail;
    if (emmc) {
        uint8_t extended_csd[IP_SECTOR_SIZE];
        diagnostics.phase = 9;
        // Only use the main user area. Do not select or write boot partitions.
        if (!transfer_data(8, 0, extended_csd, false) || (extended_csd[179] & 7u))
            goto fail;
    }
    diagnostics.phase = 10;
    ready = true;
fail:
    clock_off();
    return ready;
}

static bool transfer_sector(uint32_t lba, uint8_t *sector, bool write)
{
    if (!ready || (!high_capacity && lba > UINT32_MAX / IP_SECTOR_SIZE)) return false;
    SD(CONTROL1) |= CLOCK_SD;
    delay_us(1000);
    diagnostics.phase = write ? 12 : 11;
    uint32_t arg = high_capacity ? lba : lba * IP_SECTOR_SIZE;
    bool ok = transfer_data(write ? 24 : 17, arg, sector, write);
    if (write && ok) {
        uint32_t start = TIMER_US;
        do {
            ok = command_r1(13, card_rca, RESP_SHORT);
            if (!ok) break;
            if ((SD(RESP0) & 0x1f00u) == 0x0900u) goto done;
            delay_us(2000);
        } while ((uint32_t)(TIMER_US - start) < 500000);
        ok = false;
    }
done:
    clock_off();
    if (!ok) ready = false;
    return ok;
}

bool sd_card_read(uint32_t lba, uint8_t sector[IP_SECTOR_SIZE])
{
    return transfer_sector(lba, sector, false);
}

bool sd_card_write(uint32_t lba, uint8_t sector[IP_SECTOR_SIZE])
{
    return transfer_sector(lba, sector, true);
}
