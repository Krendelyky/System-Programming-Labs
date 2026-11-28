#include "w25qxx.h"

#define CMD_PAGE_PROGRAM 0x02U
#define CMD_READ_DATA    0x03U
#define CMD_READ_STATUS1 0x05U
#define CMD_WRITE_ENABLE 0x06U
#define CMD_SECTOR_ERASE 0x20U
#define CMD_JEDEC_ID     0x9FU

#define STATUS_BUSY 0x01U
#define STATUS_WEL  0x02U

#define MANUFACTURER_WINBOND 0xEFU
#define TYPE_STANDARD        0x40U /* W25Q32 FV/JV-IQ */
#define TYPE_DTR             0x70U /* W25Q32 JV-IM */
#define CAPACITY_32MBIT      0x16U

/* Datasheet maxima are 3 ms and 400 ms; the limits leave a margin. */
#define PROGRAM_TIMEOUT_MS 10U
#define ERASE_TIMEOUT_MS   500U

/* One chip-select frame: command bytes, then optional write or read data. */
static dev_status_t frame(const spi_bus_t *spi, const uint8_t *cmd, size_t cmd_len,
                          const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len)
{
    spi->select(spi->ctx);
    dev_status_t st = spi->write(spi->ctx, cmd, cmd_len);
    if (st == DEV_OK && tx_len > 0U) {
        st = spi->write(spi->ctx, tx, tx_len);
    }
    if (st == DEV_OK && rx_len > 0U) {
        st = spi->read(spi->ctx, rx, rx_len);
    }
    spi->deselect(spi->ctx);
    return st;
}

static void put_address(uint8_t *cmd, uint8_t opcode, uint32_t address)
{
    cmd[0] = opcode;
    cmd[1] = (uint8_t)(address >> 16);
    cmd[2] = (uint8_t)(address >> 8);
    cmd[3] = (uint8_t)address;
}

static dev_status_t read_status(const w25qxx_t *dev, uint8_t *status)
{
    const uint8_t cmd = CMD_READ_STATUS1;
    return frame(dev->spi, &cmd, 1, NULL, 0, status, 1);
}

static dev_status_t wait_ready(const w25qxx_t *dev, uint32_t timeout_ms)
{
    for (uint32_t waited = 0;; waited++) {
        uint8_t status = 0;
        dev_status_t st = read_status(dev, &status);
        if (st != DEV_OK) {
            return st;
        }
        if ((status & STATUS_BUSY) == 0U) {
            return DEV_OK;
        }
        if (waited >= timeout_ms) {
            return DEV_ERR_TIMEOUT;
        }
        dev->delay->delay_ms(dev->delay->ctx, 1);
    }
}

/* WREN must precede every program or erase; WEL confirms the chip took it. */
static dev_status_t write_enable(const w25qxx_t *dev)
{
    const uint8_t cmd = CMD_WRITE_ENABLE;
    dev_status_t st = frame(dev->spi, &cmd, 1, NULL, 0, NULL, 0);
    if (st != DEV_OK) {
        return st;
    }
    uint8_t status = 0;
    st = read_status(dev, &status);
    if (st != DEV_OK) {
        return st;
    }
    return (status & STATUS_WEL) != 0U ? DEV_OK : DEV_ERR_IO;
}

dev_status_t w25qxx_init(w25qxx_t *dev, const spi_bus_t *spi, const delay_if_t *delay)
{
    if (dev == NULL || spi == NULL || delay == NULL) {
        return DEV_ERR_ARG;
    }
    dev->spi = spi;
    dev->delay = delay;
    dev->id = (w25qxx_id_t){ 0 };

    const uint8_t cmd = CMD_JEDEC_ID;
    uint8_t raw[3] = { 0 };
    dev_status_t st = frame(spi, &cmd, 1, NULL, 0, raw, sizeof raw);
    if (st != DEV_OK) {
        return st;
    }
    dev->id = (w25qxx_id_t){ raw[0], raw[1], raw[2] };

    if (raw[0] != MANUFACTURER_WINBOND || (raw[1] != TYPE_STANDARD && raw[1] != TYPE_DTR) ||
        raw[2] != CAPACITY_32MBIT) {
        return DEV_ERR_ID;
    }
    return DEV_OK;
}

dev_status_t w25qxx_read(const w25qxx_t *dev, uint32_t address, uint8_t *data, size_t len)
{
    if (dev == NULL || data == NULL || len == 0U || address >= W25Q32_SIZE ||
        len > W25Q32_SIZE - address) {
        return DEV_ERR_ARG;
    }
    uint8_t cmd[4];
    put_address(cmd, CMD_READ_DATA, address);
    return frame(dev->spi, cmd, sizeof cmd, NULL, 0, data, len);
}

dev_status_t w25qxx_page_program(const w25qxx_t *dev, uint32_t address, const uint8_t *data,
                                 size_t len)
{
    /* Crossing a page boundary would wrap around and overwrite its start. */
    if (dev == NULL || data == NULL || len == 0U || address >= W25Q32_SIZE ||
        len > W25QXX_PAGE_SIZE - (address % W25QXX_PAGE_SIZE)) {
        return DEV_ERR_ARG;
    }
    dev_status_t st = wait_ready(dev, ERASE_TIMEOUT_MS);
    if (st != DEV_OK) {
        return st;
    }
    st = write_enable(dev);
    if (st != DEV_OK) {
        return st;
    }
    uint8_t cmd[4];
    put_address(cmd, CMD_PAGE_PROGRAM, address);
    st = frame(dev->spi, cmd, sizeof cmd, data, len, NULL, 0);
    if (st != DEV_OK) {
        return st;
    }
    return wait_ready(dev, PROGRAM_TIMEOUT_MS);
}

dev_status_t w25qxx_sector_erase(const w25qxx_t *dev, uint32_t address)
{
    if (dev == NULL || address >= W25Q32_SIZE || (address % W25QXX_SECTOR_SIZE) != 0U) {
        return DEV_ERR_ARG;
    }
    dev_status_t st = wait_ready(dev, ERASE_TIMEOUT_MS);
    if (st != DEV_OK) {
        return st;
    }
    st = write_enable(dev);
    if (st != DEV_OK) {
        return st;
    }
    uint8_t cmd[4];
    put_address(cmd, CMD_SECTOR_ERASE, address);
    st = frame(dev->spi, cmd, sizeof cmd, NULL, 0, NULL, 0);
    if (st != DEV_OK) {
        return st;
    }
    return wait_ready(dev, ERASE_TIMEOUT_MS);
}
