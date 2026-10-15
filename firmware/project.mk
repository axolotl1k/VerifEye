# Власні файли проєкту
C_SOURCES += $(wildcard Platform/Src/*.c)
C_SOURCES += $(wildcard Devices/Src/*.c)
C_SOURCES += $(wildcard App/Src/*.c)

# Шляхи до власних заголовків
C_INCLUDES += \
-IPlatform/Inc \
-IDevices/Inc \
-IApp/Inc