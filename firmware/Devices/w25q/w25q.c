#include "w25q.h"

#define CMD_PAGE_PROGRAM 0x02U
#define CMD_READ_DATA    0x03U
#define CMD_READ_STATUS1 0x05U
#define CMD_WRITE_ENABLE 0x06U
#define CMD_SECTOR_ERASE 0x20U
#define CMD_JEDEC_ID     0x9FU

#define STATUS_BUSY 0x01U
#define STATUS_WEL  0x02U

/* Datasheet maxima are 3 ms and 400 ms; the limits leave a margin. */
#define PROGRAM_TIMEOUT_MS 10U
#define ERASE_TIMEOUT_MS   500U

/*
 * One chip-select frame: command bytes, then an optional data phase that
 * either writes (tx) or reads (rx). CS stays low for the whole frame.
 */
static bus_status_t frame(const spi_dev_t *spi, const uint8_t *cmd, size_t cmd_len,
                          const uint8_t *tx, uint8_t *rx, size_t data_len)
{
    const spi_seg_t segs[2] = {
        { .tx = cmd, .rx = NULL, .len = cmd_len },
        { .tx = tx, .rx = rx, .len = data_len },
    };
    return spi->transaction(spi->ctx, segs, data_len > 0U ? 2U : 1U);
}

static void put_address(uint8_t *cmd, uint8_t opcode, uint32_t address)
{
    cmd[0] = opcode;
    cmd[1] = (uint8_t)(address >> 16);
    cmd[2] = (uint8_t)(address >> 8);
    cmd[3] = (uint8_t)address;
}

static bus_status_t read_status(const w25q_t *dev, uint8_t *status)
{
    const uint8_t cmd = CMD_READ_STATUS1;
    return frame(dev->spi, &cmd, 1, NULL, status, 1);
}

static bus_status_t wait_ready(const w25q_t *dev, uint32_t timeout_ms)
{
    for (uint32_t waited = 0;; waited++) {
        uint8_t status = 0;
        bus_status_t st = read_status(dev, &status);
        if (st != BUS_OK) {
            return st;
        }
        if ((status & STATUS_BUSY) == 0U) {
            return BUS_OK;
        }
        if (waited >= timeout_ms) {
            return BUS_ERR_TIMEOUT;
        }
        dev->clk->delay_ms(dev->clk->ctx, 1);
    }
}

/* WREN is its own transaction before every program or erase; WEL confirms it. */
static bus_status_t write_enable(const w25q_t *dev)
{
    const uint8_t cmd = CMD_WRITE_ENABLE;
    bus_status_t st = frame(dev->spi, &cmd, 1, NULL, NULL, 0);
    if (st != BUS_OK) {
        return st;
    }
    uint8_t status = 0;
    st = read_status(dev, &status);
    if (st != BUS_OK) {
        return st;
    }
    return (status & STATUS_WEL) != 0U ? BUS_OK : BUS_ERR_IO;
}

bus_status_t w25q_read_id(w25q_t *dev, w25q_id_t *id)
{
    if (dev == NULL || dev->spi == NULL || id == NULL) {
        return BUS_ERR_PARAM;
    }
    const uint8_t cmd = CMD_JEDEC_ID;
    uint8_t raw[3] = { 0 };
    bus_status_t st = frame(dev->spi, &cmd, 1, NULL, raw, sizeof raw);
    if (st == BUS_OK) {
        *id = (w25q_id_t){ raw[0], raw[1], raw[2] };
    }
    return st;
}

bus_status_t w25q_init(w25q_t *dev, const spi_dev_t *spi, const sys_clock_t *clk)
{
    if (dev == NULL || spi == NULL || clk == NULL) {
        return BUS_ERR_PARAM;
    }
    dev->spi = spi;
    dev->clk = clk;
    dev->id = (w25q_id_t){ 0 };

    bus_status_t st = w25q_read_id(dev, &dev->id);
    if (st != BUS_OK) {
        return st;
    }
    if (dev->id.manufacturer != W25Q32_JEDEC_MANUFACTURER ||
        dev->id.memory_type != W25Q32_JEDEC_TYPE || dev->id.capacity != W25Q32_JEDEC_CAPACITY) {
        return BUS_ERR_ID;
    }
    return BUS_OK;
}

bus_status_t w25q_read(const w25q_t *dev, uint32_t address, uint8_t *data, size_t len)
{
    if (dev == NULL || data == NULL || len == 0U || address >= W25Q32_SIZE ||
        len > W25Q32_SIZE - address) {
        return BUS_ERR_PARAM;
    }
    uint8_t cmd[4];
    put_address(cmd, CMD_READ_DATA, address);
    return frame(dev->spi, cmd, sizeof cmd, NULL, data, len);
}

static bool program_range_ok(const w25q_t *dev, uint32_t address, const uint8_t *data,
                             size_t len)
{
    /* Crossing a page boundary would wrap around and overwrite its start. */
    return dev != NULL && data != NULL && len != 0U && address < W25Q32_SIZE &&
           len <= W25Q_PAGE_SIZE - (address % W25Q_PAGE_SIZE);
}

static bool sector_ok(const w25q_t *dev, uint32_t address)
{
    return dev != NULL && address < W25Q32_SIZE && (address % W25Q_SECTOR_SIZE) == 0U;
}

/* WREN, then the command with its address and data. The chip must be ready. */
static bus_status_t issue(const w25q_t *dev, uint8_t opcode, uint32_t address,
                          const uint8_t *data, size_t len)
{
    bus_status_t st = write_enable(dev);
    if (st != BUS_OK) {
        return st;
    }
    uint8_t cmd[4];
    put_address(cmd, opcode, address);
    return frame(dev->spi, cmd, sizeof cmd, data, NULL, len);
}

bus_status_t w25q_busy(const w25q_t *dev, bool *busy)
{
    if (dev == NULL || busy == NULL) {
        return BUS_ERR_PARAM;
    }
    uint8_t status = 0;
    bus_status_t st = read_status(dev, &status);
    if (st == BUS_OK) {
        *busy = (status & STATUS_BUSY) != 0U;
    }
    return st;
}

static bus_status_t start_if_ready(const w25q_t *dev, uint8_t opcode, uint32_t address,
                                   const uint8_t *data, size_t len)
{
    bool busy = false;
    bus_status_t st = w25q_busy(dev, &busy);
    if (st != BUS_OK) {
        return st;
    }
    return busy ? BUS_ERR_BUSY : issue(dev, opcode, address, data, len);
}

bus_status_t w25q_start_page_program(const w25q_t *dev, uint32_t address, const uint8_t *data,
                                     size_t len)
{
    if (!program_range_ok(dev, address, data, len)) {
        return BUS_ERR_PARAM;
    }
    return start_if_ready(dev, CMD_PAGE_PROGRAM, address, data, len);
}

bus_status_t w25q_start_sector_erase(const w25q_t *dev, uint32_t address)
{
    if (!sector_ok(dev, address)) {
        return BUS_ERR_PARAM;
    }
    return start_if_ready(dev, CMD_SECTOR_ERASE, address, NULL, 0);
}

/* The blocking operation: wait until ready, start, wait until done. */
static bus_status_t run(const w25q_t *dev, uint8_t opcode, uint32_t address, const uint8_t *data,
                        size_t len, uint32_t timeout_ms)
{
    bus_status_t st = wait_ready(dev, ERASE_TIMEOUT_MS);
    if (st == BUS_OK) {
        st = issue(dev, opcode, address, data, len);
    }
    if (st == BUS_OK) {
        st = wait_ready(dev, timeout_ms);
    }
    return st;
}

bus_status_t w25q_page_program(const w25q_t *dev, uint32_t address, const uint8_t *data,
                               size_t len)
{
    if (!program_range_ok(dev, address, data, len)) {
        return BUS_ERR_PARAM;
    }
    return run(dev, CMD_PAGE_PROGRAM, address, data, len, PROGRAM_TIMEOUT_MS);
}

bus_status_t w25q_sector_erase(const w25q_t *dev, uint32_t address)
{
    if (!sector_ok(dev, address)) {
        return BUS_ERR_PARAM;
    }
    return run(dev, CMD_SECTOR_ERASE, address, NULL, 0, ERASE_TIMEOUT_MS);
}
