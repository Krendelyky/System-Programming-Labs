# Аномалія: звернення до неіснуючої адреси (NACK)

| Параметр | Значення |
|---|---|
| Файл | `i2c_bad_addr_nack.sr` |
| Команда в консолі | `bad_addr` |
| Прошивка | коміт `4030e45`, гілка `lab2/captures` |
| Частота дискретизації | 2 МГц |
| Кількість відліків | 100 000 (50 мс) |
| Тригер | спад D0 (SCL), передтригер 10 % |
| Канали | D0 (SCL), D1 (SDA) |
| Аналізатор | 8-канальний аналізатор, сумісний з Saleae Logic (USB 0925:3881), драйвер sigrok fx2lafw |
| Дата | 2026-11-29 |

## Що відбувалося на шині

Запис на адресу 0x50, де пристрою немає: після байта адреси SDA лишається високим (NACK), майстер формує STOP.

## Виміряно

- транзакція 0.1 мс: START, 0x50+W, NACK, STOP
- HAL повертає HAL_ERROR, HAL_I2C_GetError() = 0x04 (HAL_I2C_ERROR_AF) — відповідає BUS_ERR_NACK у `docs/contracts.md`

## Вивід прошивки в UART під час запису

`CAP,i2c_bad_addr,NACK,addr=0x50,hal=1,i2c_err=0x04`

## Текстове декодування

[`i2c_bad_addr_nack.txt`](i2c_bad_addr_nack.txt), отримано командою `sigrok-cli -i i2c_bad_addr_nack.sr -P i2c:scl=D0:sda=D1`.

## Скріншот PulseView

![адреса 0x50 + W, після 8-го біта SDA лишається високим — NACK, далі STOP](../screenshots/lab2/captures/i2c_bad_addr_nack.png)

*адреса 0x50 + W, після 8-го біта SDA лишається високим — NACK, далі STOP.*
