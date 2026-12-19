# Контракти між напрямами ЛР2

Цей документ фіксує домовленості, від яких залежать усі напрями.
Змінювати їх можна лише через PR, у якому погодилися обидві сторони контракту.

| Контракт | Хто постачає → хто використовує | Де в коді |
|---|---|---|
| Інтерфейс шини | Структура проєкту (5) → драйвери і тести (6) | `firmware/Platform/bus.h` |
| Знання про плату | Pinout (2) → платформений шар (5) | `firmware/Platform/board_config.h`, `board.h`, `docs/pinout.md` |
| Формат самоперевірки | Прошивка → тести, звіт (1), скрипти розбору | цей документ, розділ 4 |
| Записи аналізатора | Апаратура (3) → аналіз (4) → тести (6) | цей документ, розділ 5 |

## 1. Шари і правило залежностей

```
firmware/
├── Core/        ← CubeMX: main.c, MX_*_Init, IRQ. Свій код лише в USER CODE.
├── Drivers/     ← CMSIS + HAL від ST. Не редагуються.
├── Platform/    ← bus.h, board.h, os.h, board_config.h, реалізації шин над HAL, обгортка FreeRTOS
├── Devices/     ← драйвери: lsm303d, l3gd20, bmp180, w25q, ov7670
└── App/         ← самоперевірка, логіка продукту
tests/           ← хостові тести (gcc + Unity), fake/mock шин
```

| Шар | Може включати | Не може включати |
|---|---|---|
| `App/` | `Devices/*.h`, `Platform/board.h`, `Platform/bus.h`, `Platform/metrics.h`, `Platform/experiments.h`, `qpc.h`, libc | `stm32f4xx_hal*.h`, `main.h`, `board_config.h`, `Platform/os.h` (ЛР5), заголовки FreeRTOS (`FreeRTOS.h`, `task.h`, `queue.h`, `semphr.h`, …) |
| `Devices/` | `Platform/bus.h`, `Devices/common/*.h` (байтовий порядок, масштабування — без доступу до шини), libc | усе з HAL/CMSIS, `board.h`, `os.h`, заголовки FreeRTOS, `board_config.h`, `main.h`, інші драйвери |
| `Platform/` | HAL, `main.h`, `bus.h`, `board_config.h`, FreeRTOS | `Devices/`, `App/` |
| `Core/` | усе (тут лише ініціалізація і виклик `App`) | — |
| `tests/` | `Devices/`, `App/`, `Platform/bus.h`, `Platform/board.h`, `Platform/os.h` (з fake-реалізаціями `board_*()` і `os_*()`), fake-реалізації шин | HAL, `board_config.h`, FreeRTOS |

**ОС (ЛР4).** `App/` створює задачі, черги, м'ютекси і чекає на них лише через `Platform/os.h` —
тонку обгортку без жодного типу FreeRTOS. Ядро бачать тільки `Platform/` (`os_freertos.c`, хуки, старт)
і `Core/`. На хості ту саму `os.h` реалізує фейк `tests/fakes/fake_os.c`, тож логіка задач
тестується без ядра. `Devices/` не бачить навіть `os.h`: драйвер не знає, з якої задачі його викликають.

**ОС (ЛР5, крок 8).** `App/` більше не включає `os.h`: до ядра він доходить лише через API QP/C (`qpc.h`),
критичні секції — `QF_CRIT_STAT` / `QF_CRIT_ENTRY()` / `QF_CRIT_EXIT()`. Час ядра і процесорний час задач
`App/` бере з `board.h` (`board_kernel_clock()`, `board_task_cpu_us()`, `board_idle_us()`). Діагностика ядра
(`Platform/metrics.c`: `tasks`, `mem`, `trace`, `swcost`, `tickcost`) і експерименти ЛР4
(`Platform/experiments.c`) перенесені в `Platform/`, поруч з `os.h`; `App/` включає лише їхні заголовки,
а рядки консолі й маркер передає їм функціями.

Правило перевіряється автоматично (`make check-deps`, також у CI): текстова перевірка `#include` у `App/`, `Devices/`, `Platform/` і перевірка транзитивних залежностей компілятором (`gcc -MM`), див. `docs/architecture.md`.
Будь-який збіг із забороненим заголовком ламає збірку.

## 2. Інтерфейс шини (`Platform/bus.h`)

- Усі виклики блокувальні й повертають `bus_status_t`: `BUS_OK`, `BUS_ERR_NACK`, `BUS_ERR_TIMEOUT`, `BUS_ERR_BUSY`, `BUS_ERR_PARAM`, `BUS_ERR_IO`.
- Ще два коди повертають лише драйвери (`Devices/`), реалізація шини в `Platform/` їх ніколи не видає: `BUS_ERR_ID` — чип відповів, але ID-регістр має неочікуване значення; `BUS_ERR_DATA` — обмін успішний, але дані некоректні (наприклад, калібрувальні коефіцієнти BMP180 `0x0000` або `0xFFFF`).
- Адреси I²C 7-бітні (`0x1D`, `0x6B`, `0x77`, `0x21`); зсув на R/W робить реалізація.
- `i2c_bus_t`: `write`, `read`, `write_read` (повторний START). Хелпери: `i2c_read_regs`, `i2c_write_reg`.
- **SCCB (OV7670) не підтримує повторного START**: драйвер камери використовує `write()`, потім `read()`, і ніколи `write_read()`.
- `spi_dev_t::transaction(segs, n)` тримає CS низьким на всі сегменти. `tx == NULL` → передаються `0xFF`, `rx == NULL` → прийняте відкидається.
  Команда WREN (`0x06`) — окрема транзакція, щоб mock-тест міг перевірити послідовність WREN → PROGRAM → READ STATUS.
- `sys_clock_t`: `delay_ms`, `now_ms`. У тестах — fake-годинник без реального очікування.
- `bus_status_str()` реалізовано в HAL-вільному `Platform/bus.c` (не в `bus_hal.c`), щоб тести лінкували ту саму функцію, що й прошивка.
- `gpio_line_t`: `write(level)`, `read()` — RESET/PWDN камери, маркер для аналізатора (`board_debug_marker()`, PB0 = Arduino A3, `docs/pinout.md`).
- `board.h` також дає `board_spi_flash_set_clock_div(div)` (команди `spi_slow`/`spi_fast` для запису SPI аналізатором). Консоль ЛР5: `board_console_lines_to(ao, sig)` (ISR USART2 надсилає AO кожен набраний рядок як `board_line_evt_t`) і буфер передачі `board_console_tx_put()` / `board_console_tx_room()` / `board_console_tx_busy()` / `board_console_tx_wait()` / `board_console_tx_done_to(ao, sig)` для AO `Console`; `board_console_getc()` ЛР2–ЛР4 прибрано.

Відображення помилок HAL у реалізації `Platform/`:

| HAL | `bus_status_t` |
|---|---|
| `HAL_OK` | `BUS_OK` |
| `HAL_TIMEOUT` | `BUS_ERR_TIMEOUT` |
| `HAL_BUSY` | `BUS_ERR_BUSY` |
| `HAL_ERROR` + `HAL_I2C_GetError() & HAL_I2C_ERROR_AF` | `BUS_ERR_NACK` |
| `HAL_ERROR`, інше | `BUS_ERR_IO` |

## 3. Конвенція драйвера (`Devices/`)

```c
typedef struct {
    const i2c_bus_t *bus;
    uint8_t addr;
    /* калібрування, поточні налаштування */
} bmp180_t;

bus_status_t bmp180_init(bmp180_t *dev, const i2c_bus_t *bus, uint8_t addr7, const sys_clock_t *clk);
bus_status_t bmp180_read_id(bmp180_t *dev, uint8_t *id);

/* Чисті функції перетворення — без шини, тестуються напряму прикладами з datasheet */
int32_t bmp180_compensate_temp(const bmp180_calib_t *c, int32_t ut, int32_t *b5_out);
```

- Драйвер не знає адреси «за замовчуванням»: адресу передає `App/` з `BOARD_ADDR_*` (`board.h`).
- Очікувані ID — константи драйвера: LSM303D `0x49` (reg `0x0F`), L3GD20 `0xD4` (reg `0x0F`), BMP180 `0x55` (reg `0xD0`), OV7670 PID `0x76` / VER `0x73` (reg `0x0A`/`0x0B`), W25Q32 JEDEC `EF 40 16` (cmd `0x9F`).
- Неочікуваний ID — помилка ініціалізації (`BUS_ERR_ID`), а не попередження. Некоректна калібровка — `BUS_ERR_DATA`.

## Час для вимірювань (ЛР3)

`board_micros()` — мікросекунди від старту (лічильник тактів DWT, з ЛР4). Використовується лише для
вимірювань і рядків `STAT`, `LOAD`, `EVT`.

## 4. Формат самоперевірки (UART, 115200 8N1)

Кожен рядок — CSV без пробілів, закінчується `\r\n`:

```
SELFTEST,<device>,<status>[,<key>=<value>]...
```

- `<device>`: `lsm303d`, `l3gd20`, `bmp180`, `ov7670_pid`, `ov7670_ver`, `w25q32`, далі за потреби з тим самим префіксом.
- `<status>`: `OK` | `FAIL` | `SKIP`.
- `<key>`: `[a-z0-9_]+`. Фізичні величини мають одиницю в імені ключа: `t_c=23.4`, `p_pa=100812`, `acc_mg=1003`, `gyro_dps=0.4`.
- `<value>`: hex з префіксом `0x` або `0x`-без для JEDEC (`jedec=EF4016`), десяткові числа — з крапкою. Без пробілів і ком.
- При `FAIL` додається `err=<bus_status_str()>`: `NACK`, `TIMEOUT`, `BUSY`, `PARAM`, `IO`, `ID`, `DATA`.
- Завершальний рядок: `SELFTEST,summary,<OK|FAIL>,pass=<n>,fail=<m>`.

Регулярний вираз для розбору: `^SELFTEST,([a-z0-9_]+),(OK|FAIL|SKIP)((,[a-z0-9_]+=[^,\s]+)*)$`

Приклад (реальний вивід стенда, 2026-11-28):

```
SELFTEST,lsm303d,OK,id=0x49,exp=0x49
SELFTEST,l3gd20,OK,id=0xD4,exp=0xD4
SELFTEST,bmp180,OK,id=0x55,exp=0x55
SELFTEST,ov7670_pid,OK,id=0x76,exp=0x76
SELFTEST,ov7670_ver,OK,id=0x73,exp=0x73
SELFTEST,w25q32,OK,jedec=EF4016,exp=EF4016
```

## 5. Записи логічного аналізатора (`docs/captures/`)

- Ім'я: `<інтерфейс>_<пристрій>_<операція>.sr`, наприклад `i2c_lsm303d_whoami.sr`, `spi_w25q32_jedec.sr`, `sccb_ov7670_pid.sr`, `i2c_all_selftest.sr`.
- Поруч — `<те саме ім'я>.md`: частота дискретизації, тригер, призначення каналів (профіль A/B — `docs/pinout.md`, розд. 8), коміт прошивки, команда, що ініціює транзакцію.
- Декодовані байти (експорт `sigrok-cli`) — `<ім'я>.txt`; з них беруться тестові вектори для `tests/`.

## 6. Рядки вимірювань (ЛР3)

Звідси беруть числа скрипти аналізу (`tools/`) і таблиці `docs/metrics/`. Метрики, які з них
рахуються, — `docs/metrics/metrics.md`.

Загальні правила:

- Один рядок — один запис, кінець рядка `\r\n`. Поля — `ключ=значення` через пробіл
  (`EVT`, `STAT`, `LOAD`, `COUNT`) або через кому (`CAP`, `CFG`, `LOG`, як `SELFTEST`).
- Ключі й імена — `[a-z0-9_]+`, одиниця в імені ключа: `_us`, `_ms`, `_pct`, `_mg`.
- Час — мікросекунди від старту з `board_micros()` (64 біти, без переповнення за час роботи), лише
  десяткові цифри. Час прибуття рядка на ПК для вимірювань не використовується.
- Нові ключі додаються лише в кінець рядка: старі скрипти розбору мусять працювати далі.

### Події: `EVT`

```text
EVT t_us=<мкс> name=<подія> boot=<запуск> value=<ціле>
EVT t_us=<мкс> name=<мітка>
```

- `name` події: `shock`, `tilt`, `rotation`, `altitude`, `temperature`, `vibration`, `door`, `light`,
  `sensor_lost`, `sensor_back`, `button`.
- `value` (одиниця залежить від події): `shock` — мг, `rotation` — °/с, `tilt` — градуси, `altitude` —
  дм, `temperature` — 0,1 °C, `vibration` — мг RMS, `door` — мГс, `light` — яскравість відносно бази
  у відсотках, `sensor_lost`/`sensor_back` — адреса I²C (десяткова), `button` — мкс від натискання B1
  до обробки в циклі (затримка реакції).
- `button` — тестова подія, а не інцидент: не потрапляє в журнал і не робить знімка. `t_us` — момент
  натискання з переривання; поки чекає попереднє натискання, нові лише рахуються в `button_lost`.
- `boot` — номер запуску з журналу; разом з `t_us` дає мітку часу FR-13.
- Друга форма — мітка без значення для пари «початок → кінець»: `capture_done` (кадр знімка прочитано).
- Регулярний вираз: `^EVT t_us=(\d+) name=([a-z0-9_]+)(?: boot=(\d+) value=(-?\d+))?$`

### Задачі циклу: `STAT`, `LOAD`, `COUNT`

Команда `stats` виводить рядки від `stats_reset` (або від старту); `stats_reset` відповідає `STAT,reset`.

```text
STAT name=<задача> n=<запусків> min_us=.. avg_us=.. max_us=.. period_ms=<0: кожен прохід> jit_max_us=.. missed=..
LOAD pct=<останнє вікно 1 с> max_pct=<найгірше вікно>
COUNT <лічильник>=<значення> ...
```

- `n`, `min_us`, `avg_us`, `max_us` — лише запуски, у яких задача справді працювала (функція задачі
  повернула `true`); перевірка «ще рано» не рахується ні в час, ні в `LOAD`.
- ЛР4: час запуску — процесорний час задачі ОС, що його виконала (лічильники часу FreeRTOS на DWT),
  без часу, коли її витісняли інші задачі. `LOAD` — частка вікна 1 с, яку не отримала задача IDLE,
  тому він не перевищує 100 % (`sched_use_kernel_time`). Рядок `STAT name=loop` був лише в ЛР3:
  суперцикл прибрано в 3.15, тож у логах ЛР4 його немає.
- `jit_max_us` — найбільше `|інтервал між запусками − період|`; `missed` — періоди, що минули без
  запуску (вони не надолужуються).
- Лічильники `COUNT`: `sensor_errors`, `events_dropped`, `rx_lost`, `print_lost` (ЛР5), `journal_written`,
  `journal_dropped`, `journal_errors`, `journal_cmd_dropped` (ЛР5: команди флешу консолі, які `Journal` не
  зміг узяти), `snap_taken`, `snap_limited`, `snap_busy`, `snap_failed`,
  `button_presses`, `button_handled`, `button_lost`, `button_bounces`, `button_latency_max_us`.
  Для кнопки `button_presses = button_handled + button_lost` (+ 1, якщо натискання ще чекає).
- Регулярні вирази:
  `^STAT name=([a-z0-9_]+) n=(\d+) min_us=(\d+) avg_us=(\d+) max_us=(\d+)(?: period_ms=(\d+) jit_max_us=(\d+) missed=(\d+))?$`,
  `^LOAD pct=(\d+) max_pct=(\d+)$`, `^COUNT((?: [a-z0-9_]+=\d+)+)$`.

### Камера: `CAP,cam_snap`, `CAP,cam_exp`, `IMG`

```text
CAP,cam_snap,<OK|FAIL>,w=160,h=120,wait_us=..,frame_us=..,lines=..,bytes_min=..,bytes_max=..,vsync_glitch=..,err=<статус>
IMG,<w>,<h>
<h рядків по 2*w hex-символів: яскравість 0..255 зліва направо>
IMG_END
CAP,cam_exp,<OK|FAIL>,exposure=<рядків>,gain=0x<код>,gain_x16=<підсилення ×16>,product=<exposure × gain_x16>
```

- `wait_us` — від команди до початку кадру (VSYNC), `frame_us` — від початку кадру до останнього
  рядка; `lines` — рядків HREF (480), `bytes_min`/`bytes_max` — байтів у рядку (1280). `OK` лише тоді,
  коли всі 480 рядків мають по 1280 байтів.
- `IMG` виводиться лише після `OK`.
- `product` з `cam_exp` — та сама величина `darkness`, з якою працює детектор FR-08.

### Пам'ять: `MEM`

```text
MEM static=<байт> heap=<байт> stack_reserved=<байт> stack_used=<байт> stack_free=<байт>
```

- `static` — `.data` + `.bss`; `heap` — скільки купи видав `_sbrk` від старту; `stack_reserved` —
  `_Min_Stack_Size` лінкер-скрипта.
- `stack_used` — найглибший стек від старту: `board_init()` заповнює вільну RAM між купою і стеком
  шаблоном `0xC5C5C5C5`, команда шукає найнижче змінене слово. `stack_free` — скільки зафарбованої RAM
  стек так і не зачепив. Обидва 0, якщо фарбування не було.
- Регулярний вираз: `^MEM((?: [a-z0-9_]+=\d+)+)$`.
- З ЛР4 код працює в задачах FreeRTOS зі своїми стеками, а основний стек (MSP) лишається за
  перериваннями й кодом до старту ядра. Тож `stack_used` тепер показує стек переривань; стеки задач —
  рядки `STACK` команди `tasks`.

### Метрики ОС: `HEAP`, `TASKS`, `TASK`, `STACK`, `TRACE`, `SWITCH`, `TICK`

```text
HEAP total=<байт> free=<байт> min_ever_free=<байт>                                      # mem, після MEM
TASKS n=<задач> t_us=<мкс від старту>                                              # tasks
TASK name=<задача> num=<номер> prio=<пріоритет> state=<R|Y|B|S|D> cpu_us=.. cpu_pct=<x.y>
STACK name=<задача|total> size=<байт> used=<байт> free=<байт>
TRACE n=<записів> span_us=<мкс> switches=<усього від старту>                       # trace
TRACE t_us=<мкс від першого запису> task=<задача, що отримала процесор>
SWITCH n=<вимірів> min_cycles=.. avg_cycles=.. max_cycles=.. min_ns=.. avg_ns=.. max_ns=..   # swcost
TICK n=<тіків> min_cycles=.. avg_cycles=.. max_cycles=.. avg_ns=.. max_ns=.. cpu_ppm=..      # tickcost
```

- `min_ever_free` — найменший вільний обсяг heap ядра від старту (`xPortGetMinimumEverFreeHeapSize()`).
- `cpu_us` і `cpu_pct` рахуються від створення задачі, а не за прогін: частка за прогін —
  `(cpu_us₂ − cpu_us₁) / (t_us₂ − t_us₁)` двох виводів `tasks` (це робить `parse_log.py`).
  `prio` може бути успадкованим від того, хто чекає на м'ютекс. Поки `tasks` переглядає стеки,
  планувальник зупинений (оцінка — до 1 мс), тому під час виміру джитера його не викликають.
- `used` — найглибший стек задачі від її створення (high water mark), `free` — що ніколи не зачеплено.
  Задача `app` після старту видаляє себе, тож її тут немає, а в `TRACE` вона була б `gone`.
- `trace` записує наступні 256 перемикань (не довше 1 с, консоль увесь цей час спить) і лише потім друкує, тож власний вивід у запис
  не потрапляє. Повторний вибір тієї самої задачі перемиканням не вважається.
- `swcost` — 100 разів: консоль (пріоритет 3 у ЛР5, 2 у ЛР4) будить задачу `swprobe` (4 у ЛР5, 7 у ЛР4) і міряє такти DWT від
  `os_notify()` до її першої інструкції. `DBG_MARKER` високий саме на цей проміжок: ті самі імпульси
  видно на аналізаторі (трохи ширші на запис у пін). Усього 102 імпульси: перший і останній — власне
  тримання маркера консоллю. Якщо маркер тримає ще хтось (інцидент чекає на знімок), він лишається
  високим і імпульси пропадають. Максимум включає все, що витіснило пару посеред виміру (у ЛР5 це AO з
  пріоритетами 5…9, у ЛР4 `imu`, і переривання).
- `tickcost` — 1 с міряє такти DWT навколо обробника тіку: `xPortSysTickHandler()` разом із tick hook.
  Вхід і вихід з переривання та перемикання задачі, яке тік може замовити (його міряє `swcost`), сюди
  не входять. `cpu_ppm` — частка процесора в мільйонних; `n` за 1 с дорівнює частоті тіку. `max`
  включає переривання з вищим пріоритетом, що витіснили обробник.
- Регулярні вирази:
  `^TICK((?: [a-z0-9_]+=\d+)+)$`,
  `^HEAP((?: [a-z0-9_]+=\d+)+)$`, `^TASKS n=(\d+) t_us=(\d+)$`,
  `^TASK name=(.+?) num=(\d+) prio=(\d+) state=([RYBSD]) cpu_us=(\d+) cpu_pct=(\d+\.\d)$`,
  `^STACK name=(.+?) size=(\d+) used=(\d+) free=(\d+)$`,
  `^TRACE n=(\d+) span_us=(\d+) switches=(\d+)$`, `^TRACE t_us=(\d+) task=(.+)$`,
  `^SWITCH((?: [a-z0-9_]+=\d+)+)$`. Назви задач ядра містять пробіл (`Tmr Svc`).

### Заповненість черг QP: `QSTAT` (ЛР5)

```text
QSTAT kind=<queue|pool|defer> name=<ім'я> len=<місць> max_used=<найбільше зайнято> min_free=<найменше вільно>   # qstat
```

- `queue` — черга AO (`aos.c`); найбільше заповнення рахує `traceQUEUE_RECEIVE` у
  `Platform/os_freertos.c`, бо порт QP для FreeRTOS його не веде (`QActive_getQueueMin()` дає 0).
- `pool` — пул подій QF (`small` — 1, `large` — 2), `QF_getPoolMin()`.
- `defer` — черга відкладених подій (`console`, `journal`), `nMin` її `QEQueue`; `len` — кільце й
  передній елемент.
- Значення від старту, не скидаються; `min_free=0` — наступна подія була б втрачена або дійшла б до
  `Q_onError`.
- Регулярний вираз: `^QSTAT kind=(queue|pool|defer) name=(\S+) len=(\d+) max_used=(\d+) min_free=(\d+)$`.

### Старт ядра: `RTOS` (ЛР4)

```text
RTOS,OK,kernel=<версія>,tick_hz=<Гц>,heap=<байт>
```

- Перший рядок після старту, ще до банера: задача з циклом уже працює під планувальником.
- `kernel` — `tskKERNEL_VERSION_NUMBER`, `tick_hz` — `configTICK_RATE_HZ`, `heap` — `configTOTAL_HEAP_SIZE`.
- Регулярний вираз: `^RTOS,OK,kernel=(\S+),tick_hz=(\d+),heap=(\d+)$`.

### Збірка в лозі

Кожен лог прогону має починатися з git-хешу прошивки (методичка, розділ 6). Прошивка його поки не
друкує: до цього хеш записується в заголовок файлу логу на ПК (`tools/run_log.py`, рядки з `#`).

