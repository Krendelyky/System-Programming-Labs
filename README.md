# System-Programming-Labs

Лабораторні роботи з дисципліни «Системне програмування».

**Платформа:** STM32F411RET6 / NUCLEO-F411RE  
**Група:** ІО-34

**Проєкт:** Incident Recorder (Cargo + Site) — **[PRD](docs/PRD.md)**

## Лабораторна робота №1 — налаштування середовища та bring-up STM32

Результат роботи — технічна основа для наступних лабораторних: збірка прошивки в Docker, проєкт STM32CubeMX, тестова прошивка з виводом у UART, скануванням I²C1 і зчитуванням JEDEC ID SPI-флешу.

**[Звіт](docs/report.md)** · **[Скриншоти](docs/screenshots/README.md)**

## Лабораторна робота №2 — інтеграція сенсорної підсистеми

Стенд з усіма пристроями з PRD (GY-89, W25Q32, OV7670), pinout з обґрунтуванням, записи логічного аналізатора, шарова структура прошивки, хостові тести і CI.

**[Звіт](docs/lab2-report.md)** · **[Апаратні компоненти](docs/hardware-components.md)** · **[Pinout](docs/pinout.md)** · **[Аналіз записів](docs/captures/analysis.md)** · **[Архітектура](docs/architecture.md)** · **[Контракти](docs/contracts.md)**

## Структура репозиторію

| Шлях | Призначення |
|---|---|
| `Docker/Dockerfile` | Образ `ubuntu:22.04` з `gcc-arm-none-eabi`, newlib, srecord, `gcc`, lcov і sigrok-cli |
| `Makefile` | Кореневий Makefile: збірка в контейнері, прошивання, UART-монітор |
| `firmware/` | Проєкт, згенерований STM32CubeMX (`firmware.ioc`, `Core/`, `Drivers/`, `firmware/Makefile`, лінкер-скрипт) та шари `Platform/`, `Devices/`, `App/` |
| `tests/` | Хостові тести (Unity), fake і mock шин |
| `tools/` | Перевірка залежностей між шарами; скрипти ЛР3: запис прогону (`run_log.py`), таблиці з логів (`parse_log.py`), знімок камери (`cam_snap.py`), звіт про пам'ять (`mem_report.sh`) |
| `docs/` | PRD, апаратні компоненти, pinout, контракти між напрямами, архітектура, записи аналізатора з аналізом, звіти і скриншоти |
| `docx-result/` | Звіт у форматі DOCX |

Опис шарів і правил залежностей: **[docs/architecture.md](docs/architecture.md)**.

## Збірка та прошивання

Образ збирається один раз (і повторно після зміни `Docker/Dockerfile`):

```bash
docker build -t stm32-build Docker/
```

Цілі кореневого Makefile:

| Команда | Дія |
|---|---|
| `make build` | Збирає `firmware/build/firmware.bin` у контейнері |
| `make memory` | Збірка і звіт про пам'ять: секції, найбільші символи, найбільші кадри стека |
| `make test` | Запускає хостові тести в контейнері |
| `make coverage` | Тести з покриттям, звіт у `tests/build/coverage/html` |
| `make check-deps` | Перевіряє, що `App/` і `Devices/` не включають HAL |
| `make clean` | Очищає артефакти збірки в контейнері |
| `make probe` | Перевіряє, чи видно плату (`st-info --probe`) |
| `make flash` | Збирає та прошиває плату (`st-flash`, адреса `0x08000000`) |
| `make monitor` | Відкриває UART-монітор (`picocom`, 115200 бод) |

Змінні `IMAGE`, `BIN_PATH`, `SERIAL_PORT` (за замовчуванням `/dev/ttyACM0`) і `BAUD` можна перевизначити:

```bash
make monitor SERIAL_PORT=/dev/ttyACM1
```

Для `flash`, `probe` і `monitor` потрібні `stlink-tools` та `picocom`.

## Конфігурація периферії

| Периферія | Піни | Параметри |
|---|---|---|
| USART2 | PA2 (TX), PA3 (RX) | 115200, 8N1; `printf` через `_write()` |
| I2C1 | PB8 (SCL), PB9 (SDA) | 100 кГц, 7-бітна адресація |
| SPI2 | PB13 (SCK), PB14 (MISO), PB15 (MOSI) | Master, mode 0, 8 біт, 10,5 МГц, програмний NSS |
| GPIO | PB12 | CS SPI-флешу (`FLASH_CS`) |
| GPIO | PC0–PC7, PC8, PC10, PA10, PC11, PC12 | OV7670: D0–D7, VSYNC, HREF, PCLK, RESET, PWDN |
| GPIO | PB0 | Маркер для логічного аналізатора (`DBG_MARKER`) |
| MCO1 | PA8 | XCLK камери (HSI 16 МГц) |

Повна таблиця з обґрунтуванням: **[docs/pinout.md](docs/pinout.md)**.

Тактування: HSI 16 МГц → PLL (M = 8, N = 84, P = 2) → SYSCLK = 84 МГц.

## Команда

| Учасник | ЛР1 | ЛР2 |
|---|---|---|
| Колєснік В. | Репозиторій, Docker, build-система | Архітектура, драйвери, тести, CI |
| Токарюк С. | CubeMX, прошивка bring-up, flash/monitor | Розкладка пінів, монтаж, CubeMX, записи аналізатора, контракти |
| Рибачок М. | Організація роботи, планування, звіт, README | PRD, апаратні компоненти, аналіз записів, звіт |
