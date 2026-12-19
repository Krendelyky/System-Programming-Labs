# Діаграми станів AO (ЛР5)

PlantUML, по одній на AO; імена станів і сигналів ті самі, що в коді (`App/<ao>.c`) і в
[docs/qp-design.md](../qp-design.md). Події без переходу записано всередині стану (`подія [умова] / дія`).

| AO | Діаграма | Код |
|---|---|---|
| `Heartbeat` | [heartbeat.puml](heartbeat.puml) | `App/heartbeat.c` |
| `I2cBus` | [i2c_bus.puml](i2c_bus.puml) | `App/i2c_bus.c` |
| `Imu` | [imu.puml](imu.puml) | `App/imu.c` |
| `Env` | [env.puml](env.puml) | `App/env.c` |
| `Controller` | [controller.puml](controller.puml) | `App/controller.c` |
| `Journal` | [journal.puml](journal.puml) | `App/journal_ao.c` |
| `Camera` | [camera.puml](camera.puml) | `App/camera.c` |
| `Console` | [console.puml](console.puml) | `App/console.c` |

Взаємодія AO (хто кому які події надсилає, суцільна лінія — `QACTIVE_POST`, пунктир — публікація):
[interaction.puml](interaction.puml).
