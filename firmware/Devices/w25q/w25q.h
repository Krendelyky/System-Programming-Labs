/* Winbond W25Q32 SPI NOR flash (mode 0, software CS). */
#ifndef W25Q_H
#define W25Q_H

#include <stdbool.h>

#include "bus.h"

#define W25Q_PAGE_SIZE   256U
#define W25Q_SECTOR_SIZE 4096U
#define W25Q32_SIZE      (4UL * 1024UL * 1024UL)

/* Expected JEDEC ID: manufacturer, memory type, capacity. */
#define W25Q32_JEDEC_MANUFACTURER 0xEFU
#define W25Q32_JEDEC_TYPE         0x40U
#define W25Q32_JEDEC_CAPACITY     0x16U

typedef struct {
    uint8_t manufacturer, memory_type, capacity;
} w25q_id_t;

typedef struct {
    const spi_dev_t *spi;
    const sys_clock_t *clk;
    w25q_id_t id; /* value read during init, also kept on BUS_ERR_ID */
} w25q_t;

/* Reads the JEDEC ID and accepts W25Q32 (EF 40 16) only. */
bus_status_t w25q_init(w25q_t *dev, const spi_dev_t *spi, const sys_clock_t *clk);

/* JEDEC ID (0x9F) only. Needs dev->spi. */
bus_status_t w25q_read_id(w25q_t *dev, w25q_id_t *id);

bus_status_t w25q_read(const w25q_t *dev, uint32_t address, uint8_t *data, size_t len);

/* Programs erased bytes inside one page. Blocks until the chip is ready. */
bus_status_t w25q_page_program(const w25q_t *dev, uint32_t address, const uint8_t *data,
                               size_t len);

/* Erases the 4 KiB sector starting at address. Blocks until the chip is ready. */
bus_status_t w25q_sector_erase(const w25q_t *dev, uint32_t address);

/*
 * Non-blocking variants for the super loop: they only start the operation.
 * The chip then stays busy (page program: up to 3 ms, sector erase: up to
 * 400 ms) and the caller polls w25q_busy(). Starting while it is busy returns
 * BUS_ERR_BUSY and sends nothing but the status read.
 */
bus_status_t w25q_busy(const w25q_t *dev, bool *busy);
bus_status_t w25q_start_page_program(const w25q_t *dev, uint32_t address, const uint8_t *data,
                                     size_t len);
bus_status_t w25q_start_sector_erase(const w25q_t *dev, uint32_t address);

#endif /* W25Q_H */
