# Архітектура TiltTrainer

```mermaid
flowchart TD
  Core["Core: clock, ADC/I2C/UART init, main, IRQ"] --> Board["Board/runtime.c + i2c_bus.c: HAL adapter, deadlines, journal"]
  Board --> HAL["Drivers: ST HAL / CMSIS"]
  Board --> IMU["Sensors/mpu6050: identification, units, status"]
  Board --> Trainer["Trainer/trainer: calibration, vectors, states"]
  Board --> Timing["Trainer/timing: 30 ms button, periodic deadlines"]
  Trainer --> Contract["Sensors/mpu6050.h: sample and error types"]
  IMU --> Bus["tt_imu: context, read/write callbacks"]
  Board --> Bus
  Host["tests: fake register bus and synthetic vectors"] --> IMU
  Host --> Trainer
  Host --> Timing
```

Board з'єднує переносимі модулі та HAL, зберігає knowledge of pinout. Sensors читає через callbacks із 7-bit адресою, не включає HAL. Trainer отримує фізичні одиниці, статус читання та explicit tick; не читає hardware. Калібрування і тренування обробляються одним state machine. Timing відокремлює контактну кнопку від політики калібрування та працює при uint32 wrap. Без RTOS, динамічного allocation і періодичних секундних затримок.

`tools/check_project.py` дозволяє переносимим модулям лише конкретні portable headers, забороняє HAL symbols, звіряє `.ioc` та wiring. Host compilation не потребує HAL. Core лишається місцем CubeMX init; main викликає Board у USER CODE. Перед регенерацією CubeMX зберігати власні каталоги й звіряти Makefile, `.ioc`, ADC init та USART2 IRQ.

Періоди MPU/ADC/телеметрії 20/100/200 мс. UART queue 2048 bytes і HAL interrupt TX не блокують main. Кожна I2C фаза має deadline 10 мс, ADC poll 2 мс. Fault-команди можуть додавати jitter; 60-секундний критерій FR-12 перевіряється без bus faults. Self-test має лише одноразове power-on settling 100 мс. Кнопка завжди опитується, її запити в CALIBRATING/SENSOR_ERROR не приймаються.

Кут обчислюється через `acosf` нормованого scalar product і clamp [-1,1]. Вікно п'яти векторів очищається на калібрування й невалідних читаннях. Cal mean/M2 використовує Welford; population variance кожної осі має бути не більшою 0.0004 g². GPIO LED залежить від TRAINING, валідності і OUTSIDE. UART `NA` показує відсутність актуального кута; темний LED не доводить WITHIN.

MPU transport використовує HAL_Master_Transmit_IT/Receive_IT та polling HAL event/error handlers. I2C NVIC не ввімкнено. Під WOKWI=1 адаптер очищає sticky START і витримує 10 мкс для оновлення TXIS/RXNE; інші IRQ не блокуються. Це виправлення перевірено на цифровому записі. Шлях WOKWI=0 прибирає ці дві адаптації та потребує перевірки на фізичній платі. Vendor HAL не змінено.

## Розширення ЛР3

![Super loop](diagrams/lab3/superloop.png)

Board/runtime є єдиним owner Trainer, session, journal та command parser. Переносимі Trainer/session,profile,wire,receiver не включають HAL. Board/measure конфігурує TIM3; Board/flash_store викликає справжні HAL_FLASH_Program/HAL_FLASHEx_Erase і перевіряє read-back. Жодної штучної flash HAL_Delay немає.

Фаза release і skip/late відокремлені від старого tt_due, який лишено для сумісності host tests ЛР2. Main використовує новий profile planner. Product tick береться з TIM3 через tt_millis, щоб один40ms flash stall не втрачав SysTick milliseconds. Перший clock pilot e1f4 має FAIL. Кандидат читає16-bit CNT без overflow IRQ; фактичний sample gap має бути<60мс. За повного пропущеного оберту65.536мс можливий невиявлений alias. Новий метод ще не підтверджено MCU-перевіркою.

Журнал обмежено40-byte canonical records,2 pages,commit last. Виділення4KiB забороняє linker code зайняти0x08007000..0x08007fff. Сканування startup/CHECK читає102 slots. Збереження віддає main після кожного doubleword; page erase залишається blocking. UART TX передає contiguous segments із2048-byte ring. RX IRQ заповнює127-byte SPSC ізtimestamps, main читає≤16bytes/iteration та≤1command/iteration.

Нова probe map і межі measurement у pinout-lab3.md/captures/lab3/README.md. Схема є статичним описом реалізації, не записом симулятора.

## Порівняльна конфігурація ЛР4

Опис TIM3 вище стосується історичного кандидата ЛР3. Новий baseline `build-lab3-compare` і джерела RTOS-конфігурації використовують атомарний HAL tick із роздільністю 1 мс; незалежний VCD дає точніші відносні інтервали. Вони мають окремі manifests та ELF identities і не успадковують вимірювання старого кандидата.

Організація FreeRTOS і спільних ресурсів наведена в [rtos-design.md](rtos-design.md). Періоди сенсорів і правила прийняття еталона збережено. Кут і перевірки стабільності обчислюються з фіксованою точкою, а запуск і синхронізацію виконує шар Board. Збірка займає 28 200 Б Flash коду з доступних 28 672 Б. Затримки, розміри та результат контрольного читання Flash наведено в [comparison.md](comparison.md).
