# Архітектура прошивки (ЛР2)

Контракти, на яких тримається ця структура (шари, інтерфейс шини, формат самоперевірки), зафіксовано в
[docs/contracts.md](contracts.md); піни — у [docs/pinout.md](pinout.md). Тут описано, як вони реалізовані.

## Шари

| Каталог | Вміст | Може включати |
|---|---|---|
| `firmware/Drivers/` | CMSIS і STM32F4 HAL 1.8.5 від ST, не редагуються | лише себе |
| `firmware/Core/` | Код STM32CubeMX: тактування, `MX_*_Init`, IRQ, `main` | усе |
| `firmware/Platform/` | Контракт шини `bus.h`, HAL-вільний `board.h`, знання про плату `board_config.h`, реалізація над HAL | HAL, `main.h`, власні заголовки |
| `firmware/Devices/` | Драйвери пристроїв і спільні хелпери `common/` | `Platform/bus.h`, `Devices/common/`, свій каталог, libc |
| `firmware/App/` | Прикладна логіка: самоперевірка, сканер I²C, цикл `app_run()` | `App/`, `Devices/`, `Platform/bus.h`, `Platform/board.h`, libc |
| `tests/` | Хостові тести (Unity), fake і mock шин, fake-реалізація `board.h` | `App/`, `Devices/`, `Platform/bus.h`, `Platform/board.h` |

`Middlewares/` немає: сторонніх бібліотек у прошивці поки немає.

### Platform/

| Файл | Що містить | HAL |
|---|---|---|
| `bus.h` | `bus_status_t`, `i2c_bus_t`, `spi_dev_t`, `sys_clock_t`, `gpio_line_t` | ні |
| `bus.c` | `bus_status_str()` — імена статусів для `err=` у самоперевірці | ні |
| `board.h` | Гетери шин і ліній, `BOARD_ADDR_*`, `board_console_write()` | ні |
| `board_config.h` | Єдине місце з хендлами (`hi2c1`, `hspi2`, `huart2`) і пінами через мітки CubeMX (`FLASH_CS`, `CAM_*`, `DBG_MARKER`) | так |
| `bus_hal.h/.c` | Реалізація контракту шини над HAL: I²C, SPI-транзакції з програмним CS, GPIO, годинник, відображення помилок HAL | так |
| `board.c` | `board_init()`, гетери, консоль UART; бере все з `board_config.h` | так |

`bus_status_str()` винесено з `bus_hal.c` в окремий `bus.c`, бо він не залежить від HAL: тести лінкують
той самий файл, що й прошивка, і формат `err=<...>` перевіряється без копії функції.

## Component diagram

```mermaid
flowchart TB
    subgraph core["Core (CubeMX)"]
        main["main.c: MX_*_Init, board_init(), app_run()"]
    end
    subgraph app["App"]
        appc["app.c: банер, скидання камери, цикл"]
        selftest["selftest.c: сканер I²C, SELFTEST,..."]
    end
    subgraph devices["Devices"]
        bmp180["bmp180"]
        lsm303d["lsm303d"]
        l3gd20["l3gd20"]
        w25q["w25q"]
        ov7670["ov7670"]
        common["common/vec3.h"]
    end
    subgraph platform["Platform"]
        bus(["bus.h: i2c_bus_t, spi_dev_t, sys_clock_t, gpio_line_t"])
        boardh(["board.h"])
        busc["bus.c"]
        board["board.c"]
        bushal["bus_hal.c"]
        cfg["board_config.h"]
    end
    subgraph vendor["Drivers (ST)"]
        hal["STM32F4 HAL + CMSIS"]
    end
    subgraph host["tests (host)"]
        fakes["fake_i2c, fake_spi, mock_spi, fake_clock"]
        fboard["fake_board.c"]
    end

    main --> board
    main --> appc
    appc --> selftest
    appc --> boardh
    selftest --> bmp180 & lsm303d & l3gd20 & w25q & ov7670
    selftest --> boardh
    bmp180 & lsm303d & l3gd20 & w25q & ov7670 --> bus
    lsm303d & l3gd20 & bmp180 --> common
    boardh --> bus
    busc -. implements .-> bus
    bushal -. implements .-> bus
    board -. implements .-> boardh
    board --> bushal
    board --> cfg
    bushal --> hal
    cfg --> hal
    fakes -. implements .-> bus
    fboard -. implements .-> boardh
```

Суцільна стрілка — залежність під час компіляції, пунктирна — реалізація інтерфейсу.

## Доступ драйвера до шини

Драйвер отримує вказівник на структуру з функціями і непрозорим контекстом `ctx`
(`docs/contracts.md`, розд. 2). У прошивці структури заповнює `Platform/board.c` через `bus_hal.c`,
у тестах — fake або mock. Тому той самий `.c`-файл драйвера збирається і `arm-none-eabi-gcc`, і хостовим `gcc`.

- I²C: `write`, `read`, `write_read` (повторний START) і хелпери `i2c_read_regs` / `i2c_write_reg`.
  `write_read` реалізовано через `HAL_I2C_Mem_Read` (адреса регістру 1 або 2 байти).
  OV7670 (SCCB) не підтримує повторного START, тому його драйвер використовує лише `write` + `read`.
- SPI: одна `transaction(segs, n)` = один кадр CS. `bus_hal.c` опускає CS, передає всі сегменти й піднімає
  CS на будь-якому шляху, зокрема після помилки. Сегмент без `tx` передає `0xFF`, без `rx` — відкидає прийняте.
- Помилки HAL відображаються за таблицею контракту: `HAL_TIMEOUT` → `TIMEOUT`, `HAL_BUSY` → `BUSY`,
  `HAL_ERROR` + `AF` → `NACK`, інше → `IO`. `ID` і `DATA` повертають лише драйвери.

Конвенція драйвера: `<dev>_init(dev, bus, addr7[, clk])` перевіряє ID і налаштовує чип;
`<dev>_read_id(dev, &id)` лише читає ID (потрібні тільки `dev->bus` і `dev->addr`). Адресу передає
`App/` з `BOARD_ADDR_*`; драйвер адрес за замовчуванням не знає.

## Пристрої

| Пристрій | Шина | Адреса / CS | Ідентифікація | Налаштування |
|---|---|---|---|---|
| LSM303D (GY-89) | I2C1 | `0x1D` | `0x0F` = `0x49` | ±2 g (0,061 mg/LSB), ±2 гаус (0,080 мГс/LSB) |
| L3GD20 (GY-89) | I2C1 | `0x6B` | `0x0F` = `0xD4` | ±250 dps (8,75 mdps/LSB) |
| BMP180 (GY-89) | I2C1 | `0x77` | `0xD0` = `0x55` | oss = 0 |
| OV7670 | SCCB на I2C1 | `0x21` | `0x0A` = `0x76`, `0x0B` = `0x73` | XCLK з MCO1 (PA8); RESET PC11, PWDN PC12 |
| W25Q32 | SPI2, mode 0, 10,5 МГц | CS = PB12 | JEDEC `EF 40 16` | — |

## Самоперевірка

`App/selftest.c`, формат — `docs/contracts.md`, розд. 4. Дві фази:

1. **Ідентифікація** — лише читання ID-регістрів у тому самому порядку й тими самими кадрами на шині,
   що й bring-up-прошивка ЛР2 (`lsm303d`, `l3gd20`, `bmp180`, `ov7670_pid`, `ov7670_ver`, `w25q32`).
   Перші шість рядків побайтно збігаються з реальним виводом стенда (тест `test_identification_lines_match_the_stand`),
   а кадри на шині — з тими, що записує аналізатор (`test_identification_traffic_is_unchanged`).
2. **Дані** — для кожного ідентифікованого сенсора: ініціалізація й перевірка правдоподібності
   (`lsm303d_acc`: |a| = 1 g ± 10 %; `bmp180_data`: −40…85 °C, 300…1100 гПа; `lsm303d_mag`, `l3gd20_gyro` —
   успішне читання). Якщо ID не пройшов, рядок даних — `SKIP`.

Рядок `summary` рахує `OK` і `FAIL`; `SKIP` не рахується.

## Модулі HAL

Увімкнені в `Core/Inc/stm32f4xx_hal_conf.h`, причина вказана біля кожного. Збираються лише
`hal`, `cortex`, `dma`, `gpio`, `i2c`, `rcc`, `rcc_ex`, `spi`, `uart` (`HAL_MODULES` у
`firmware/Makefile`). `FLASH` і `PWR` увімкнені тільки заради заголовків із макросами.
`EXTI` вимкнено. ADC не підключено: фоторезистора в продукті немає.

Щоб додати модуль: увімкнути макрос у `hal_conf.h` (або периферію в CubeMX) і дописати назву в
`HAL_MODULES`.

## Перевірка правил залежностей

`make check-deps` запускає `tools/check_deps.sh`:

1. текстова перевірка: у `App/` і `Devices/` немає `#include` заголовків `stm32*`, HAL, CMSIS, `main.h`,
   `board_config.h`, `bus_hal.h`, шляхів `Core/`, `Platform/`, `../`, зокрема всередині `#if`;
   у `Devices/` додатково заборонено `board.h`; у `Platform/` — будь-який заголовок `Devices/` чи `App/`;
2. перевірка компілятором (`gcc -MM`): усі транзитивні залежності файлу лежать у дозволених місцях —
   для драйвера це його каталог, `Devices/common/` і `Platform/bus.h` (отже, драйвер не може включити інший драйвер);
   для `App/` — `App/`, `Devices/`, `Platform/bus.h`, `Platform/board.h`.

Перед цим `tools/test_check_deps.sh` перевіряє сам скрипт на навмисних порушеннях. Крім того,
`firmware/Makefile` не передає шляхи HAL під час компіляції `App/` і `Devices/`: якщо хтось включить
`board_config.h`, файл просто не скомпілюється.

## Попередження компілятора

Власний код (`Platform`, `Devices`, `App`, `main.c`, `stm32f4xx_it.c`, `stm32f4xx_hal_msp.c`)
збирається з `-Wall -Wextra`; CI додає `-Werror` (`WERROR=1`). HAL і файли ST у `Core/Src`
(`system_stm32f4xx.c`, `syscalls.c`, `sysmem.c`) збираються з `-w`, а заголовки ST підключені
через `-isystem`.

## Тестування

`make test` збирає тести хостовим `gcc` з AddressSanitizer та UBSan. Unity `v2.6.1` лежить у
`tests/vendor/unity/` (версію записано у `VERSION.md`).

- **fake** (`fake_i2c`, `fake_spi`, `fake_clock`) моделює пристрій: регістри, відповіді, журнал
  транзакцій, впровадження помилок. `fake_spi` журналює цілі кадри CS із сегментами.
- **mock** (`mock_spi`) задає точну очікувану послідовність кадрів. Ним перевіряється, що WREN
  (окремий кадр) передує program та erase, а після невдалого WREN запис не надсилається.
- **fake board** (`fake_board.c`) реалізує `board.h` на fake-шинах, тож `App/app.c` тестується без змін.

Знайдені тестами дефекти:

- порядок обчислення аргументів у `check_id(read_id(&id), id, ...)` не визначений стандартом C —
  самоперевірка звіряла ID до читання; виправлено розділенням на два оператори;
- UBSan: переповнення `int32` у компенсації BMP180 при пошкоджених калібрувальних даних з шини —
  проміжні значення переведено на `int64_t`, неможливі результати повертають `BUS_ERR_DATA`.

`make coverage` рахує покриття рядків `Devices/` і `App/` через gcov/lcov. Поріг — **90 %**
(зараз 98,7 %): ці шари не залежать від заліза, тому непокритими мають лишатися тільки захисні гілки
(`NULL`-аргументи всередині вже перевірених викликів). Нижчий поріг пропускав би цілі нетестовані
сценарії помилок шини, вищий змушував би писати тести заради рядків. `app_run()` виключено
(`LCOV_EXCL`): нескінченний цикл, тест викликає `app_start()` і `app_tick()` окремо.
`Core/` і `Platform/` (крім `bus.c`) хостовими тестами не покриваються: це тонкі обгортки HAL,
які перевіряються на стенді й записами аналізатора.

## Регенерація з CubeMX

- Власний код у `Core/` має бути лише в секціях `USER CODE`.
- CubeMX перезаписує `firmware/Makefile`: після генерації відновити його з git.
- CubeMX може знову ввімкнути `HAL_EXTI_MODULE_ENABLED` і прибрати коментарі в `hal_conf.h`:
  переглянути `git diff`.
- Піни в `board_config.h` беруться з міток CubeMX (`main.h`), тому перейменування мітки в `.ioc`
  ламає збірку `Platform/`, а не тихо змінює пін.

## Ще не зроблено

- `main.c` ще містить bring-up-код ЛР2: перенесення в `board_init(); app_run();` чекає на UART-команди
  для записів аналізатора (вони переїдуть в `App/cli.c`).
- Тестові вектори з реальних записів логічного аналізатора (після появи `docs/captures/*.txt`).
- Читання та запис даних flash у самоперевірці (зараз лише JEDEC ID; запис — через команду CLI).
- Налаштування камери й захоплення кадрів.
