# Скриншоти лабораторних робіт

## Лабораторна робота №1 — [`lab1/`](lab1/)

| Файл | Зміст |
|---|---|
| [`Screenshot_2026-11-12_15-00-59.png`](lab1/Screenshot_2026-11-12_15-00-59.png) | STM32CubeMX, Pinout view: USART2, I2C1, SPI1, MCO1, PB6 |
| [`Screenshot_2026-11-12_15-08-39.png`](lab1/Screenshot_2026-11-12_15-08-39.png) | STM32CubeMX, Clock Configuration: SYSCLK = 84 МГц від HSI через PLL |
| [`Screenshot_2026-11-14_18-30-38.png`](lab1/Screenshot_2026-11-14_18-30-38.png) | UART-термінал: привітання, сканування I²C1, JEDEC ID SPI-флешу |
| [`Screenshot_2026-11-14_19-06-36.png`](lab1/Screenshot_2026-11-14_19-06-36.png) | PulseView: оглядове захоплення I²C-обміну під час сканування |
| [`Screenshot_2026-11-14_19-08-02.png`](lab1/Screenshot_2026-11-14_19-08-02.png) | PulseView: збільшений фрагмент, декодування I²C-адрес 29, 2A, 2B |

## Лабораторна робота №2 — [`lab2/`](lab2/)

| Файл | Зміст |
|---|---|
| [`Screenshot_2026-11-28_18-53-20.png`](lab2/Screenshot_2026-11-28_18-53-20.png) | UART-термінал: I²C-скан (0x1D, 0x21, 0x6B, 0x77) і рядки `SELFTEST` з ID усіх пристроїв (усі OK) |
| [`Screenshot_2026-11-29_12-56-25.png`](lab2/Screenshot_2026-11-29_12-56-25.png) | STM32CubeMX, Pinout view: I2C1, SPI2 + FLASH_CS, піни OV7670 (D0–D7, VSYNC, HREF, PCLK, RESET, PWDN), MCO1, маркер DBG_MARKER (PB0) |
| [`Screenshot_2026-11-28_19-31-43.png`](lab2/Screenshot_2026-11-28_19-31-43.png) | STM32CubeMX, SPI2: Full-Duplex Master, mode 0, prescaler 4 → 10.5 Мбіт/с, NSS програмний |
| [`Screenshot_2026-11-28_19-33-23.png`](lab2/Screenshot_2026-11-28_19-33-23.png) | STM32CubeMX, GPIO: початкові рівні (FLASH_CS = High), входи камери без підтяжки |
| [`Screenshot_2026-11-28_19-34-13.png`](lab2/Screenshot_2026-11-28_19-34-13.png) | STM32CubeMX, Clock Configuration: MCO1 = HSI 16 МГц (XCLK камери) |
| [`Screenshot_2026-11-28_19-34-43.png`](lab2/Screenshot_2026-11-28_19-34-43.png) | STM32CubeMX, Clock Configuration: SYSCLK 84 МГц, APB1 42 МГц, APB2 84 МГц |
| [`Screenshot_2026-11-28_19-35-37.png`](lab2/Screenshot_2026-11-28_19-35-37.png) | STM32CubeMX, I2C1: Standard Mode, 100 кГц, 7-бітна адресація |
| [`selftest_driver_firmware.png`](lab2/selftest_driver_firmware.png) | Прошивка фінальної версії (`78a2dc4`, драйвери поверх `Platform/bus.h`): вивід UART після прошивки і reset — I²C-скан, ID усіх пристроїв, дані датчиків, `SELFTEST,summary,OK,pass=10,fail=0` |
| [`stand.svg`](lab2/stand.svg) | Схема підключення стенда: NUCLEO-F411RE, BB1, GY-89, W25Q32, OV7670, логічний аналізатор (46 дротів) |

## Лабораторна робота №3 — [`lab3/`](lab3/)

| Файл | Зміст |
|---|---|
| [`cam_snap_lab3.png`](lab3/cam_snap_lab3.png) | Знімок OV7670 160×120 у відтінках сірого зі стенда |
| [`cam_snap_lab3_view.png`](lab3/cam_snap_lab3_view.png) | Той самий знімок, збільшений до 640×480 для звіту |
| [`report/fig_loop.png`](lab3/report/fig_loop.png) | Структура головного циклу |
| [`report/fig_uart_flood.png`](lab3/report/fig_uart_flood.png) | Потік команд: консоль блокує опитування I²C |
| [`report/fig_sda_recovery.png`](lab3/report/fig_sda_recovery.png) | SDA на землі: втрата і повернення датчиків |
| [`report/fig_vsync.png`](lab3/report/fig_vsync.png) | VSYNC камери |

Записи логічного аналізатора ЛР3 і ЛР4 — у `docs/captures/lab3/` і `docs/captures/lab4/`.
