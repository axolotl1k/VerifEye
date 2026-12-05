# VerifEye

VerifEye — навчальний проєкт системи оптичної інспекції та сортування на платі NUCLEO-F767ZI.

## Збірка і перевірка

```sh
git submodule update --init firmware/Middlewares/qpc
docker build -t stm32-build -f docker/Dockerfile .
make build
make flash
make monitor PORT=COM3
```

Для Windows утиліти можна встановити через `scripts/setup-windows.ps1`. Для команд у `make monitor` вкажи COM-порт FT232RL (USART2). Стартовий звіт і діагностику можна читати окремо через ST-LINK Virtual COM Port (USART3). Обидва порти працюють на 115200 бод, 8N1.

На Windows `make build` тримає проміжні файли в кеші Docker і збирає у 8 потоків. Кількість можна змінити через `make build BUILD_JOBS=4`. `make clean` очищає вихідну папку і кеш прошивки.

## FreeRTOS у ЛР4

На тегу `lab4` команда `make build` збирає прошивку з [FreeRTOS Kernel V11.2.0](firmware/Middlewares/FreeRTOS/README.md) і портом GCC для Cortex-M7. Код запуску задач лежить у `firmware/RTOS`. Задача `ADC` зчитує фоторезистор кожні 2 мс. Задача `VerifEye` приймає останню вибірку, виконує прикладну логіку й після кожного проходу блокується на один тік. Перший запуск задачі позначається рядком `RTOS READY` на USART3.

SysTick задає тік FreeRTOS на 1 кГц. `HAL_GetTick()` і тайм-аути драйверів використовують TIM6. Ці обробники підключені у вихідному коді через `FreeRTOSConfig.h` і `platform_hal_timebase.c`. Після регенерації з `firmware.ioc` збережи ручне підключення та перевір, що CubeMX не додав власні `SVC_Handler`, `PendSV_Handler` і `SysTick_Handler`.

`MEASURE MEMORY` показує стек MSP та heap бібліотеки C. Стеки задач і heap FreeRTOS потрібно виміряти окремо під час прогонів ЛР4. [Базова лінія ЛР3](docs/baseline-lab4.md).

## QP/C у ЛР5

`make build` збирає повну прошивку ЛР5 з QP/C v8.1.6 поверх FreeRTOS V11.2.0. QP/C поширюється за GPL-3.0-or-later або комерційною ліцензією Quantum Leaps. [Команди збірки та спільні події ЛР5](docs/qp-design.md).

## Консоль LittleFS

Запусти `make monitor PORT=COM3` або відкрий COM-порт FT232RL у PuTTY на 115200 бод, 8N1. У терміналі плати виконай `help` для списку команд. У `make monitor` стрілки ↑ і ↓ гортають історію поточного сеансу, Enter надсилає команду, а Ctrl+] закриває порт. Для монітора потрібен `pyserial`.

```text
ls
mkdir /notes
cd /notes
write sample.txt First line
append sample.txt Second line
cat sample.txt
```

`write` створює новий файл, `append` додає рядок. `mv` переміщує файл у вільний шлях. Для видалення потрібні `rm confirm <file>` або `rmdir confirm <empty-directory>`. Форматування запускається послідовністю `format`, `format confirm` і замінює весь вміст LittleFS.

## Документація

- [Вимоги до проєкту (PRD)](docs/PRD.md)
- [Специфікація компонентів](docs/hardware-components.md)
- [Звіт з лабораторної роботи №1](docs/Lab1_report.pdf)
- [Звіт з лабораторної роботи №2](docs/Lab2_report.pdf)
- [Звіт з лабораторної роботи №3](docs/Lab3_report.pdf)
- [Звіт з лабораторної роботи №4](docs/Lab4_report.pdf)
- [Звіт з лабораторної роботи №5](docs/Lab5_report.pdf)

Конфігурація STM32CubeMX зберігається у [`firmware/firmware.ioc`](firmware/firmware.ioc). Роботу зовнішніх модулів буде перевірено після їх підключення.
