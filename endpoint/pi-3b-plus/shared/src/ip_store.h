#ifndef IP_STORE_H
#define IP_STORE_H

#include <stdbool.h>
#include <stdint.h>

enum { IP_SECTOR_SIZE = 512 };
enum ip_store_error {
    IP_STORE_OK, IP_STORE_OFFLINE, IP_STORE_READ_FAILED, IP_STORE_WRONG_IMAGE,
    IP_STORE_NO_RECORD, IP_STORE_WRITE_FAILED, IP_STORE_VERIFY_FAILED,
};
typedef bool (*ip_sector_io)(uint32_t lba, uint8_t sector[IP_SECTOR_SIZE]);

typedef struct {
    ip_sector_io read;
    ip_sector_io write;
    uint32_t generation;
    uint32_t address;
    unsigned slot;
    enum ip_store_error error;
    bool available;
} ip_store;

bool ip_store_open(ip_store *store, ip_sector_io read, ip_sector_io write);
bool ip_store_save(ip_store *store, uint32_t address);

#endif
