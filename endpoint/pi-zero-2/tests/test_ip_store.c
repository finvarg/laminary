#include "ip_store.h"
#include "config.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t sectors[3][IP_SECTOR_SIZE];
static bool write_fails;
static unsigned writes;

static bool read_sector(uint32_t lba, uint8_t *sector)
{
    assert(lba == 0 || lba == 64 || lba == 65);
    memcpy(sector,sectors[lba ? lba - 63 : 0],IP_SECTOR_SIZE);
    return true;
}

static bool write_sector(uint32_t lba, uint8_t *sector)
{
    assert(lba == 64 || lba == 65);
    writes++;
    if (write_fails) {
        memcpy(sectors[lba - 63],sector,128);
        return false;
    }
    memcpy(sectors[lba - 63],sector,IP_SECTOR_SIZE);
    return true;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *disk = fopen(argv[1],"rb");
    assert(disk);
    assert(fread(sectors[0],1,IP_SECTOR_SIZE,disk) == IP_SECTOR_SIZE);
    assert(fseek(disk,64 * IP_SECTOR_SIZE,SEEK_SET) == 0);
    assert(fread(sectors[1],1,2 * IP_SECTOR_SIZE,disk) == 2 * IP_SECTOR_SIZE);
    fclose(disk);

    ip_store store = {0}, reboot = {0};
    uint32_t first = IPV4(10,12,34,56), second = IPV4(192,168,0,31);
    assert(ip_store_open(&store,read_sector,write_sector) && store.address == 0);
    assert(!ip_store_save(&store,IPV4(10,4,0,255)) && writes == 0);
    assert(ip_store_save(&store,first) && writes == 1);
    assert(ip_store_save(&store,first) && writes == 1);
    assert(ip_store_open(&reboot,read_sector,write_sector) && reboot.address == first);

    write_fails = true;
    assert(!ip_store_save(&reboot,second));
    assert(ip_store_open(&store,read_sector,write_sector) && store.address == first);
    write_fails = false;
    assert(ip_store_save(&store,second));
    assert(ip_store_open(&reboot,read_sector,write_sector) && reboot.address == second);
    sectors[reboot.slot + 1][23] ^= 0x80;
    assert(ip_store_open(&store,read_sector,write_sector) && store.address == first);

    sectors[0][384] = 0;
    assert(!ip_store_open(&store,read_sector,write_sector));
    unsigned before = writes;
    assert(!ip_store_save(&store,second) && writes == before);
    puts("PASS persistent IP: factory image, reboot, failed write, recovery, foreign card");
}
