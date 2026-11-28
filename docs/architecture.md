# Архітектура прошивки (чернетка, ЛР2)

## Шари

| Каталог | Вміст | Може включати |
|---|---|---|
| `firmware/Drivers/` | CMSIS і STM32F4 HAL 1.8.5 від ST, не редагуються | лише себе |
| `firmware/Core/` | Код STM32CubeMX: тактування, ініціалізація периферії, IRQ, `main` | `Drivers`, `Platform`, `App`, `Devices` |
| `firmware/Platform/` | Знання про плату (`board.h`) і реалізація шин поверх HAL | `Drivers`, `Core/Inc`, `Devices` |
| `firmware/Devices/` | Інтерфейс шини (`bus/`) і драйвери пристроїв | лише `Devices` і бібліотеку C |
| `firmware/App/` | Прикладна логіка (зараз самоперевірка) | `App`, `Devices`, бібліотеку C |
| `tests/` | Хостові тести, fake і mock шин, Unity | `App`, `Devices` |

`Middlewares/` немає, бо сторонні бібліотеки в прошивці поки не використовуються.

## Component diagram

```mermaid
flowchart TB
    subgraph core["Core (CubeMX)"]
        main["main.c: composition root"]
    end
    subgraph app["App"]
        selftest["selftest"]
    end
    subgraph devices["Devices"]
        bmp180["bmp180"]
        lsm303d["lsm303d"]
        l3gd20h["l3gd20h"]
        w25qxx["w25qxx"]
        ov7670["ov7670"]
        bus(["bus.h: i2c_bus_t, spi_bus_t, delay_if_t"])
    end
    subgraph platform["Platform"]
        pbus["platform_bus.c"]
        retarget["retarget.c"]
        board["board.h"]
    end
    subgraph vendor["Drivers (ST)"]
        hal["STM32F4 HAL + CMSIS"]
    end
    subgraph host["tests (host)"]
        fakes["fake_i2c, fake_spi, mock_spi, fake_delay"]
    end

    main --> selftest
    main --> pbus
    main --> hal
    selftest --> bmp180 & lsm303d & l3gd20h & w25qxx & ov7670
    bmp180 & lsm303d & l3gd20h & w25qxx & ov7670 --> bus
    pbus -. implements .-> bus
    fakes -. implements .-> bus
    pbus --> board
    retarget --> board
    board --> hal
```

Суцільна стрілка означає залежність під час компіляції, пунктирна — реалізацію інтерфейсу.

## Доступ драйвера до шини

Драйвер отримує вказівник на структуру з функціями (`i2c_bus_t` або `spi_bus_t`) і непрозорим
контекстом `ctx`. У прошивці структуру заповнює `Platform/platform_bus.c`, у тестах — fake або
mock. Тому той самий `.c`-файл драйвера збирається і `arm-none-eabi-gcc`, і хостовим `gcc`.

- I²C: `write`, `read`, `read_reg` (з repeated START). Адреси 7-бітні. OV7670 (SCCB) не підтримує
  repeated START, тому його драйвер використовує лише `write` і `read`.
- SPI: `select`, `deselect`, `write`, `read`; CS керується програмно.
- Помилки зводяться до `dev_status_t`: NACK, timeout, інша помилка шини, неочікуваний ID,
  хибний аргумент, неможливі дані.

`main.c` — єдине місце, де реалізації з `Platform` передаються в `App`.

## Пристрої

| Пристрій | Шина | Адреса / CS | Ідентифікація | Налаштування |
|---|---|---|---|---|
| BMP180 (GY-89) | I2C1 | `0x77` | `0xD0` = `0x55` | oss = 0 |
| LSM303D (GY-89) | I2C1 | `0x1D` | `0x0F` = `0x49` | ±2 g (0,061 mg/LSB), ±2 гаус (0,080 мГс/LSB) |
| L3GD20H (GY-89) | I2C1 | `0x6B` | `0x0F` = `0xD7` (`0xD4` для L3GD20) | ±245 dps (8,75 mdps/LSB) |
| W25Q32 | SPI1 | CS = PB6 | JEDEC `EF 40 16` або `EF 70 16` | — |
| OV7670 | SCCB на I2C1 | `0x21` | `0x0A` = `0x76` | XCLK з MCO1 (PA8); лише ідентифікація |

Адреси, піни та шини треба звірити з `docs/pinout.md` і реальним стендом.

## Модулі HAL

Увімкнені в `Core/Inc/stm32f4xx_hal_conf.h`, причина вказана біля кожного. Збираються лише
`hal`, `cortex`, `dma`, `gpio`, `i2c`, `rcc`, `rcc_ex`, `spi`, `uart` (`HAL_MODULES` у
`firmware/Makefile`). `FLASH` і `PWR` увімкнені тільки заради заголовків із макросами.
`EXTI` вимкнено. ADC не підключено: фоторезистора в продукті немає.

Щоб додати модуль: увімкнути макрос у `hal_conf.h` (або периферію в CubeMX) і дописати назву в
`HAL_MODULES`.

## Перевірка правил залежностей

`make check-deps` запускає `tools/check_deps.sh`:

1. текстова перевірка: у `App/` і `Devices/` немає `#include` заголовків `stm32*`, HAL, CMSIS,
   `Core/`, `Platform/`, зокрема всередині `#if`;
2. перевірка компілятором (`gcc -MM`): усі транзитивні залежності лежать у дозволених шарах.

Перед цим `tools/test_check_deps.sh` перевіряє сам скрипт на навмисних порушеннях. Крім того,
`firmware/Makefile` не передає шляхи HAL під час компіляції `App/` і `Devices/`.

## Попередження компілятора

Власний код (`Platform`, `Devices`, `App`, `main.c`, `stm32f4xx_it.c`, `stm32f4xx_hal_msp.c`)
збирається з `-Wall -Wextra`; CI додає `-Werror` (`WERROR=1`). HAL і файли ST у `Core/Src`
(`system_stm32f4xx.c`, `syscalls.c`, `sysmem.c`) збираються з `-w`, а заголовки ST підключені
через `-isystem`.

## Тестування

`make test` збирає тести хостовим `gcc` з AddressSanitizer та UBSan. Unity `v2.6.1` лежить у
`tests/vendor/unity/` (версію записано у `VERSION.md`).

- **fake** (`fake_i2c`, `fake_spi`) моделює пристрій: регістри, відповіді, журнал транзакцій,
  впровадження помилок.
- **mock** (`mock_spi`) задає точну очікувану послідовність операцій. Ним перевіряється, що WREN
  передує program та erase, а після невдалого WREN запис не надсилається.

`make coverage` рахує покриття рядків `Devices/` і `App/` через gcov/lcov. Поріг — 90 %: ці шари
не залежать від заліза, тому непокритими мають лишатися тільки захисні гілки. `Core/` і
`Platform/` хостовими тестами не покриваються: це тонкі обгортки HAL, які перевіряються на стенді.

## Регенерація з CubeMX

- Власний код у `Core/` має бути лише в секціях `USER CODE`.
- CubeMX перезаписує `firmware/Makefile`: після генерації відновити його з git.
- CubeMX може знову ввімкнути `HAL_EXTI_MODULE_ENABLED` і прибрати коментарі в `hal_conf.h`:
  переглянути `git diff`.

## Ще не зроблено

- Тестові вектори з реальних записів логічного аналізатора (після появи `docs/captures/`).
- Читання та запис даних flash у самоперевірці (зараз лише JEDEC ID).
- Налаштування камери й захоплення кадрів.
