# VerifEye

VerifEye — навчальний проєкт системи оптичної інспекції та сортування на платі NUCLEO-F767ZI. У лабораторній роботі №1 налаштовано збірку прошивки, UART-логи та конфігурацію периферії STM32CubeMX.

## Збірка і перевірка

```sh
docker build -t stm32-build -f docker/Dockerfile .
make build
make flash
make monitor PORT=COM6
```

Для Windows утиліти можна встановити через `scripts/setup-windows.ps1`. Порт у команді `make monitor` потрібно замінити на порт своєї плати.

## Документація

- [Вимоги до проєкту (PRD)](docs/PRD.md)
- [Специфікація компонентів](docs/hardware-components.md)
- [Звіт з лабораторної роботи №1](docs/Lab1_report.pdf)

Конфігурація STM32CubeMX зберігається у [`firmware/firmware.ioc`](firmware/firmware.ioc). Роботу зовнішніх модулів буде перевірено після їх підключення.