#include "ip_store.h"
#include "config.h"

enum { MARK_OFFSET = 384, FIRST_SLOT = 64, PARTITION_START = 2048 };
static const char marker[] = "LAMINARY-NET-IP1";

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t value)
{
    for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(value >> (8 * i));
}

static bool marked(const uint8_t *p)
{
    for (unsigned i = 0; i < sizeof marker - 1; i++)
        if (p[i] != (uint8_t)marker[i]) return false;
    return true;
}

static uint32_t checksum(const uint8_t *sector)
{
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < IP_SECTOR_SIZE - 4; i++) {
        crc ^= sector[i];
        for (unsigned bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}

static bool decode(const uint8_t *sector, uint32_t *generation, uint32_t *address)
{
    if (!marked(sector) || checksum(sector) != get32(sector + IP_SECTOR_SIZE - 4)) return false;
    *generation = get32(sector + 16);
    *address = get32(sector + 20);
    return !*address || config_valid_ip(*address);
}

bool ip_store_open(ip_store *store, ip_sector_io read, ip_sector_io write)
{
    uint8_t sector[IP_SECTOR_SIZE];
    store->available = false;
    store->address = 0;
    store->read = read;
    store->write = write;
    store->error = IP_STORE_READ_FAILED;
    if (!read(0, sector)) return false;
    store->error = IP_STORE_WRONG_IMAGE;
    if (!marked(sector + MARK_OFFSET) ||
        sector[510] != 0x55 || sector[511] != 0xaa ||
        sector[450] != 0x0c || get32(sector + 454) != PARTITION_START ||
        get32(sector + 458) < 65536) return false;
    for (unsigned i = 462; i < 510; i++)
        if (sector[i]) return false;

    bool valid[2];
    uint32_t generation[2], address[2];
    for (unsigned slot = 0; slot < 2; slot++)
        valid[slot] = read(FIRST_SLOT + slot, sector) && decode(sector, &generation[slot], &address[slot]);
    if (!valid[0] && !valid[1]) {
        store->error = IP_STORE_NO_RECORD;
        return false;
    }
    unsigned slot = !valid[0] || (valid[1] && (int32_t)(generation[1] - generation[0]) > 0) ? 1 : 0;
    store->generation = generation[slot];
    store->address = address[slot];
    store->slot = slot;
    store->available = true;
    store->error = IP_STORE_OK;
    return true;
}

bool ip_store_save(ip_store *store, uint32_t address)
{
    if (!store->available || !config_valid_ip(address)) return false;
    store->error = IP_STORE_OK;
    if (address == store->address) return true;

    uint8_t sector[IP_SECTOR_SIZE];
    for (unsigned i = 0; i < sizeof sector; i++) sector[i] = 0;
    for (unsigned i = 0; i < sizeof marker - 1; i++) sector[i] = (uint8_t)marker[i];
    uint32_t generation = store->generation + 1;
    put32(sector + 16, generation);
    put32(sector + 20, address);
    put32(sector + IP_SECTOR_SIZE - 4, checksum(sector));

    unsigned slot = store->slot ^ 1;
    uint32_t saved_generation, saved_address;
    if (!store->write(FIRST_SLOT + slot, sector)) {
        store->error = IP_STORE_WRITE_FAILED;
        return false;
    }
    store->error = IP_STORE_VERIFY_FAILED;
    if (!store->read(FIRST_SLOT + slot, sector) ||
        !decode(sector, &saved_generation, &saved_address) ||
        saved_generation != generation || saved_address != address) return false;

    store->generation = generation;
    store->address = address;
    store->slot = slot;
    store->error = IP_STORE_OK;
    return true;
}
