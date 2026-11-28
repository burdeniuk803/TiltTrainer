# TiltTrainer: організація виконання на FreeRTOS

STM32C031C6, 48 МГц, STM32 HAL, Wokwi 4.1.0. Прошивку зібрано в Docker. FreeRTOS-Kernel V11.1.0 із портом GCC/ARM_CM0. Версія і SHA архіву зафіксовані у `firmware/Middlewares/FreeRTOS/VERSION.txt`.

| Задача | Пріоритет | Запуск | Стек, байтів | Власність |
|---|---:|---|---:|---|
| base | 4 | DelayUntil, 1 тік | 768 | debounce, запит еталона, LED |
| sensor | 3 | DelayUntil 1 tick; власні releases 20/100/1000 ms | 1024 | I2C, ADC, retry |
| console | 2 | DelayUntil 1 tick | 1280 | RX parser, TX service, telemetry, stats |
| journal | 1 | Один крок і delay 1 tick | 768 | flash writer, діагностичний WORK |
| IDLE | 0 | Ядро | 384 | вільний ресурс |

Для швидкого опитування кнопки base має найвищий пріоритет. Наступний за пріоритетом sensor обслуговує MPU з періодом 20 мс, ADC зі 100 мс і повторну ініціалізацію раз на секунду. Консоль має ціль ACK 100 мс за номінального навантаження. Журнал і WORK поступаються задачам з коротшими періодами.

М’ютекси захищають trainer/session, джерела TX та journal. У TASKS видно поточний пріоритет. Консоль із базовим пріоритетом 2 під час утримання м’ютекса може успадкувати пріоритет 4. Шиною I²C користується sensor. Writer копіює підсумок сеансу перед захопленням м’ютекса журналу й звільняє стан до операції Flash. EXTI зберігає час спадного фронту, а base опитує рівень PB0 у своєму періоді. USART/EXTI мають пріоритет 3. Критичні ділянки порту Cortex-M0+ захищено через PRIMASK.

Об'єкти продукту статичні, RTOS heap відсутній. Діагностика використовує heap_4, включно з навмисним дефіцитом heap. Контроль stack overflow=2, assert і fatal hooks увімкнені. Кожен експериментальний варіант має окремий build directory й manifest з DIAG/tick/heap/check.

HAL і kernel використовують SysTick. До scheduler він додає1 ms; після старту kernel — 1000/tick_hz ms. На100 Hz крок10 ms обмежує timeout та release; це окрема оцінювана конфігурація, не гарантія5-ms deadline. Внутрішній runtime counter HAL1ms є квантованим і включає IRQ. Fine timing надходить із незалежного VCD.

GPIO PB3/PB4/PB5 кодують task id (0 idle,1 base,2 sensor,3 console,4 journal). Для baseline це id лише ділянки корисної роботи; порожні polling checks виключені. PB6 — kernel xTaskIncrementTick envelope. PB7 — IRQ envelope baseline/product; у спеціальній inversion diagnostic — medium busy. PA8/PA9 — початок notify/реакція, PA10 — WORK. Стару карту PB0/PB1/PA4/PA5/PA6/PA7 збережено.

Повна 1-кГц конфігурація займає 28 200 Б Flash коду та 11 368 Б RAM. Дві сторінки журналу займають решту 4096 Б Flash. Запас стеків за TASKS після S3 становив 264 Б для base, 448 Б для sensor, 452 Б для console, 172 Б для journal і 300 Б для IDLE. Порівняння обох прошивок наведено в [comparison.md](comparison.md).
