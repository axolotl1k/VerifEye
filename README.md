# VerifEye

VerifEye — навчальний проєкт системи оптичної інспекції та сортування на платі NUCLEO-F767ZI.

## Збірка і перевірка

```sh
docker build -t stm32-build -f docker/Dockerfile .
make build
make flash
make monitor PORT=COM3
```

Для Windows утиліти можна встановити через `scripts/setup-windows.ps1`. Для команд у `make monitor` вкажи COM-порт FT232RL (USART2). Стартовий звіт і діагностику можна читати окремо через ST-LINK Virtual COM Port (USART3). Обидва порти працюють на 115200 бод, 8N1.

## Консоль LittleFS

Запусти `make monitor PORT=COM3` або відкрий COM-порт FT232RL у PuTTY на 115200 бод, 8N1. У терміналі плати виконай `help` для списку команд.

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

Конфігурація STM32CubeMX зберігається у [`firmware/firmware.ioc`](firmware/firmware.ioc). Роботу зовнішніх модулів буде перевірено після їх підключення.