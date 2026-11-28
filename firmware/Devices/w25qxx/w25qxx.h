/* Winbond W25Q32 SPI NOR flash. */
#ifndef W25QXX_H
#define W25QXX_H

#include <stdbool.h>

#include "bus.h"

#define W25QXX_PAGE_SIZE   256U
#define W25QXX_SECTOR_SIZE 4096U
#define W25Q32_SIZE        (4UL * 1024UL * 1024UL)

typedef struct {
    uint8_t manufacturer, memory_type, capacity;
} w25qxx_id_t;

typedef struct {
    const spi_bus_t *spi;
    const delay_if_t *delay;
    w25qxx_id_t id;
} w25qxx_t;

/* Reads the JEDEC ID and accepts W25Q32 only. */
dev_status_t w25qxx_init(w25qxx_t *dev, const spi_bus_t *spi, const delay_if_t *delay);

dev_status_t w25qxx_read(const w25qxx_t *dev, uint32_t address, uint8_t *data, size_t len);

/* Programs erased bytes inside one page. Blocks until the chip is ready. */
dev_status_t w25qxx_page_program(const w25qxx_t *dev, uint32_t address, const uint8_t *data,
                                 size_t len);

/* Erases the 4 KiB sector starting at address. Blocks until the chip is ready. */
dev_status_t w25qxx_sector_erase(const w25qxx_t *dev, uint32_t address);

#endif /* W25QXX_H */
