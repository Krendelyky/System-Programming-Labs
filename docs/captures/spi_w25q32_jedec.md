# SPI: JEDEC ID флешу W25Q32 з утриманим CS

| Параметр | Значення |
|---|---|
| Файл | `spi_w25q32_jedec.sr` |
| Команда в консолі | `spi_slow, потім spi_id` |
| Прошивка | коміт `4030e45`, гілка `lab2/captures` |
| Частота дискретизації | 12 МГц |
| Кількість відліків | 120 000 (10 мс) |
| Тригер | спад D5 (FLASH_CS), передтригер 10 % |
| Канали | D2 (SCK), D3 (MOSI), D4 (MISO), D5 (CS) |
| Аналізатор | 8-канальний аналізатор, сумісний з Saleae Logic (USB 0925:3881), драйвер sigrok fx2lafw |
| Дата | 2026-11-29 |

## Що відбувалося на шині

Одна транзакція з CS низьким: MOSI 9F 00 00 00, MISO FF EF 40 16 (Winbond, W25Q32 — W25Q32JV DS розд. 8.1).

## Виміряно

- SCK ≈ 1.31–1.33 МГц на spi_slow (розрахунок 42 МГц / 32 = 1.3125 МГц; роздільність 83 нс)
- SPI mode 0: дані стабільні на зростаючому фронті SCK, SCK у спокої низький
- транзакція ≈ 30 мкс

## Вивід прошивки в UART під час запису

`CAP,spi2_speed,OK,prescaler=32; CAP,w25q32_jedec,OK,jedec=EF4016`

## Текстове декодування

[`spi_w25q32_jedec.txt`](spi_w25q32_jedec.txt), отримано командою `sigrok-cli -i spi_w25q32_jedec.sr -P spi:clk=D2:mosi=D3:miso=D4:cs=D5`.

## Скріншот PulseView

![MOSI 9F 00 00 00, MISO FF EF 40 16; CS низький на всю транзакцію](../screenshots/lab2/captures/spi_w25q32_jedec.png)

*MOSI 9F 00 00 00, MISO FF EF 40 16; CS низький на всю транзакцію.*
