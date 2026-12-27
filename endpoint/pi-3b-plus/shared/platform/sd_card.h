#ifndef SD_CARD_H
#define SD_CARD_H

#include "ip_store.h"

typedef struct {
    unsigned phase, command, irq, kind;
} sd_card_diagnostics;

bool sd_card_init(void);
sd_card_diagnostics sd_card_status(void);
bool sd_card_read(uint32_t lba, uint8_t sector[IP_SECTOR_SIZE]);
bool sd_card_write(uint32_t lba, uint8_t sector[IP_SECTOR_SIZE]);

#endif
