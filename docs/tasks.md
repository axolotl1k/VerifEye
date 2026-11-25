# Задачі VerifEye у ЛР3

Головний цикл викликає `app_process(HAL_GetTick())` при кожній ітерації. ISR фіксують апаратні події. Рішення, команди виходів і робота зі сховищем виконуються у foreground.

| Задача | FR | Джерело запуску | Дедлайн або параметр | Реалізація |
|---|---|---|---|---|
| Самодіагностика і банер | FR-01 | Reset або подача живлення | ≤500 мс за PRD | [app_init](../firmware/App/Src/app.c) |
| Фонові повідомлення і діагностика | FR-01, FR-04 | Кожна ітерація | Окремого дедлайну немає | [App](../firmware/App/Src/app.c) |
| Вибірка ADC і перевірка променя | FR-02 | Період 2 мс за SysTick | ≤5 мс від перекриття до реакції за PRD | [App](../firmware/App/Src/app.c), [аналоговий адаптер](../firmware/Platform/Src/platform_adc.c) |
| Trigger і Mode | FR-10 | EXTI13/14, обробка щоітерації | 30 мс debounce. STOP обробляється перед іншими переходами FSM | [Кнопки](../firmware/Platform/Src/platform_buttons.c), [FSM](../firmware/App/Src/inspection.c) |
| Підсвічування | FR-03 | Тригер інспекції, відновлення після захоплення | 100 мс стабілізації. 50–100% у фазі зйомки AUTO | [App](../firmware/App/Src/app.c), [PWM](../firmware/Platform/Src/platform_backlight.c) |
| Захоплення QVGA | FR-04 | Готовність світла й положення об’єкта, VSYNC, DMA2 | VSYNC → DMA ≤100 мс за PRD. Очікування захоплення в FSM до 250 мс | [Сервіс камери](../firmware/App/Src/camera_service.c), [DCMI/DMA](../firmware/Platform/Src/platform_camera.c) |
| Модель | FR-05 | Валідний кадр 320 × 240 RGB565 | Підготовка і Invoke ≤200 мс | [Адаптер інференсу](../firmware/Platform/Src/platform_inference.c), [модель і тензори](../firmware/AI/backend.cc) |
| Шибер і двигун | FR-06 | Рішення після інференсу, стан променя | 300 мс на позиціонування за PRD. Типові 90°/45°/90°, утримання 300 мс. Двигун має 100 мс підготовки і 300 мс випуску | [FSM](../firmware/App/Src/inspection.c), [двигун](../firmware/Platform/Src/platform_motor.c) |
| Збереження результату | FR-07 | Після команди шибера, також при помилці | Поріг BUSY 500 мс. Синхронний виклик може тривати довше | [Журнал](../firmware/App/Src/storage.c), [LittleFS](../firmware/Platform/Src/platform_storage.c) |
| Текстовий CLI | FR-08 | Готовий рядок з USART2, крок щоітерації | 115200 бод, відгук вимірюється від готового рядка до передавання відповіді | [Консоль](../firmware/App/Src/console.c), [UART](../firmware/Platform/Src/platform_uart.c) |
| Захист від застрягання | FR-09 | Перекритий промінь після команди шибера | Поріг >2,5 с, перевірка у FSM | [FSM](../firmware/App/Src/inspection.c) |
| Відновлення | FR-04, FR-07 | Однорідний кадр або відмова монтування під час роботи | Один повтор на випадок. У FAULT двигун вимкнений | [FSM](../firmware/App/Src/inspection.c), [App](../firmware/App/Src/app.c) |

Виміряні інтервали наведено у [зведенні S1–S3](metrics/README.md).
