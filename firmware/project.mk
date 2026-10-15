# Власні файли проєкту
C_SOURCES += \
Platform/Src/platform_servo.c \
Devices/Src/servo.c \
App/Src/app.c

# Шляхи до власних заголовків
C_INCLUDES += \
-IPlatform/Inc \
-IDevices/Inc \
-IApp/Inc