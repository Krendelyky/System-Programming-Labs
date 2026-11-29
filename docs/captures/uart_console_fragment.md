# UART: фрагмент виводу прошивки

| Параметр | Значення |
|---|---|
| Файл | `uart_console_fragment.sr` |
| Команда в консолі | `uart` |
| Прошивка | коміт `4030e45`, гілка `lab2/captures` |
| Частота дискретизації | 1 МГц |
| Кількість відліків | 100 000 (100 мс) |
| Тригер | спад D6 (UART_TX), передтригер 10 % |
| Канали | D6 (USART2 TX, щуп на CN3 «RX») |
| Аналізатор | 8-канальний аналізатор, сумісний з Saleae Logic (USB 0925:3881), драйвер sigrok fx2lafw |
| Дата | 2026-11-29 |

## Що відбувалося на шині

Відлуння команди «uart» і рядок CAP,uart,OK,text=UART 0123456789 ABCDEF, 8N1.

## Виміряно

- 115200 бод: біт 8.68 мкс ≈ 9 відліків при 1 МГц
- фрагмент 4.6 мс

## Вивід прошивки в UART під час запису

`CAP,uart,OK,text=UART 0123456789 ABCDEF`

## Текстове декодування

[`uart_console_fragment.txt`](uart_console_fragment.txt), отримано командою `sigrok-cli -i uart_console_fragment.sr -P uart:rx=D6:baudrate=115200:format=ascii`.
