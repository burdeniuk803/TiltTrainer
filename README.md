# TiltTrainer

ЛР5 переносить чотири частини тренажера на активні об’єкти QP/C v8.1.6 поверх FreeRTOS V11.1.0. Перед складанням виконайте `git submodule update --init firmware/Middlewares/qpc`. Підмодуль має ліцензію GPL-3.0-or-later або комерційну ліцензію Quantum Leaps. Параметри черг і стеків, передачу відліків та оновлення журналу описано в [архітектурі активних об’єктів](docs/qp-design.md).

У серії 29 листопада годинний S2 підтверджено для суперциклу й QP/C. FreeRTOS дала лише часткові записи S2 і S3. У QP/C виявлено порушення часових вимог і помилки збереження. [Порівняння трьох прошивок](docs/comparison.md) · [Виміри QP/C](docs/lab5-report.md) · [Попередні досліди](docs/lab5-results.md).

ЛР4: збірка FreeRTOS для C031C6 займає 28 200 Б Flash коду і 11 368 Б RAM. Для CRC-журналу виділено 4096 Б Flash. У S3 задача сенсора утримала найбільший інтервал MPU на рівні 22,189 мс. У серії 26 листопада S2 UART підтвердив понад годину тренування на кожному образі. Обидва запуски дали по 41 помилці запису, а VCD охопив початкові фрагменти до заповнення буфера. [Прошивка ЛР4](docs/lab4-report.md) · [Дизайн](docs/rtos-design.md) · [Порівняння](docs/comparison.md#архівна-пара-26-листопада)

Тренажер відхилення від користувацького еталона. Бурденюк Дмитро Сергійович, ІО-33. Форма B, Nucleo-C031C6; середовище Ubuntu 24.04, Docker, STM32 HAL, Wokwi.

ЛР 2 реалізує MPU6050/I²C, потенціометр/ADC, кнопку BASE/GPIO, числовий кут у UART і LED виходу за допуск. До калібрування кут невалідний. BASE збирає 50 нових стабільних samples; фільтр 5 векторів, допуск 5–45°, гістерезис 1°/100 мс. Motion та помилки приховують кут; після reinit потрібен новий еталон.

## ЛР3

ЛР3 продовжує ЛР2. Додано phase scheduler, UART-команди та CRC-журнал training summaries в internal flash. У відтвореній збірці ЛР3 ee667d006cd1618f часові мітки мають крок 1 мс; TIM3 polling і WORK не використовуються. В окремому S2 ЛР3 зафіксовано 61 STORE ERROR. Стійке зберігання не підтверджене. Початкові джерела та їх ідентичність наведено в [архіві ЛР3](baselines/lab3-original.tar.gz) і [маніфесті](baselines/lab3-identity.json). Повторні S1–S3 з вимірювальними мітками збережено в [серії 29 листопада](docs/metrics/lab5/comparison-20261129/lab3/).

Команди ЛР3 завершуються Enter: HELP, STATS, CLOCK, FLASH, SAVE, LAST, CHECK, DUMP, FAULT, RESET, PERIOD 1..100, WORK 0..50000, QUIET 0|1. WORK задає діагностичне CPU-навантаження у мкс, не flash timing. Статистика включена завжди.

## Відтворення

```sh
make build
make test
make test-linux
make coverage-linux
make sanitize
```

Штатний `wokwi.toml` завантажує QP/C з `firmware/build-product`. Команда `make build` використовує Docker. Для нативного ARM GCC 14.3.1 застосовано `make -C firmware all QP=1 RTOS=1 TICK_HZ=1000 STACK_CHECK=2 BUILD_DIR=build-product OPT="-Oz -flto"`. Суперцикл порівняння збережено в `baselines/lab3-comparison.tar.gz`. До розпакованого каталогу додайте файл `tools/build_id.py` з тегу `lab4` (SHA-256 `90c77027a65cb272edcd18d392aff6d8e901d4d4af9610490e3d2e8db2618a74`), потім використовуйте рецепт з його маніфесту. Оригінал ЛР3 збережено в `baselines/lab3-original.tar.gz` з описом ідентичності в `baselines/lab3-identity.json`. Рецепт і шляхи до образів FreeRTOS наведено в [описі ЛР4](docs/lab4-report.md).

У VS Code запустіть `Wokwi: Start Simulator` з чинною ліцензією. На старті очікуються BOOT, FIRST, SELFTEST, READY і WAIT_BASE/valid0/NA. Натисніть BASE і дочекайтеся CAL_OK. Для повільного нахилу задайте MPU accelX 0,5 g, accelY 0 g, accelZ 0,85 g та gyro 0. Після стабілізації очікується близько 30,5°, OUTSIDE при допуску 25° і LED HIGH. Потенціометр у максимальному положенні дає 45° і WITHIN.

Історичний інтерфейс ЛР2 приймав `i`, `d`, `n`, `f`, `r` із Enter. У поточній ЛР3 використовувати `HELP` і команди з розділу вище; aliases `f`/`r` збережено. Калібрування виконує GPIO BASE.

## Історичні докази й межі ЛР2

Вісім host groups PASS; GCC coverage переносимих модулів≥95.42%рядків/≥86.34%гілок. Власний 169 с Wokwi запис без помилок дав max MPU 20.034825 мс. Окремі записи підтверджують похилий еталон, ADC endpoints, motion, LED, NACK/recovery та reset. Пороги й точність host math не є виміряною точністю фізичного MPU. Board transport містить адаптацію моделі Wokwi; WOKWI=0 на платі не перевірено.

- [Вимоги](docs/PRD.md), [сценарії T01–T13](docs/test-plan.md), [підключення і розрахунки](docs/pinout.md).
- [Архітектура](docs/architecture.md), [тести та coverage](docs/testing.md), [залежності](docs/dependencies.md).
- [Повні записи, PulseView і аналіз](docs/captures/README.md), [журнал проблем](docs/problem-journal.md), [план і стан](docs/lab-plan.md).
- [Перевірки основи ЛР 1](docs/verification/README.md) збережені як історичні матеріали.

Звіт PDF зберігається у SP/Lab02/Reports цього студента поза репозиторієм. Зміни ЛР2 передаються через PR feature/lab-2→main. Початковий main ЛР 1 не змінювався.

Основа: Wokwi STM32 HAL example, адаптований у SP-Boilerplate. Ліцензії збережено в LICENSE та firmware/Drivers. Vendor ST sources не змінювалися.
