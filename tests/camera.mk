# Included by tests/Makefile.

CAMERA_SERVICE_OBJECTS := $(HOST_BUILD)/firmware/App/Src/camera_service.o \
    $(HOST_BUILD)/firmware/Devices/Src/ov5640.o \
    $(HOST_BUILD)/tests/test_camera_service.o \
    $(HOST_BUILD)/tests/support/camera_platform_fake.o \
    $(HOST_BUILD)/tests/support/camera_sensor_fake.o
CAMERA_SENSOR_OBJECTS := $(HOST_BUILD)/firmware/Devices/Src/ov5640.o \
    $(HOST_BUILD)/tests/test_ov5640_config.o \
    $(HOST_BUILD)/tests/support/camera_sensor_fake.o
CAMERA_PLATFORM_OBJECTS := $(HOST_BUILD)/firmware/Platform/Src/platform_camera.o \
    $(HOST_BUILD)/tests/test_platform_camera.o
CAMERA_TEST_BINS := $(HOST_BUILD)/test_camera_service $(HOST_BUILD)/test_ov5640_config $(HOST_BUILD)/test_platform_camera
$(CAMERA_SERVICE_OBJECTS) $(CAMERA_SENSOR_OBJECTS) $(CAMERA_PLATFORM_OBJECTS): tests/camera.mk
$(CAMERA_PLATFORM_OBJECTS): HOST_CPPFLAGS += -Itests/support/camera_hal

$(HOST_BUILD)/test_camera_service: $(CAMERA_SERVICE_OBJECTS) $(UNITY_OBJECT)
	$(HOST_CC) $^ $(HOST_LDFLAGS) -o $@
$(HOST_BUILD)/test_ov5640_config: $(CAMERA_SENSOR_OBJECTS) $(UNITY_OBJECT)
	$(HOST_CC) $^ $(HOST_LDFLAGS) -o $@
$(HOST_BUILD)/test_platform_camera: $(CAMERA_PLATFORM_OBJECTS) $(UNITY_OBJECT)
	$(HOST_CC) $^ $(HOST_LDFLAGS) -o $@

-include $(CAMERA_SERVICE_OBJECTS:.o=.d) $(CAMERA_SENSOR_OBJECTS:.o=.d) $(CAMERA_PLATFORM_OBJECTS:.o=.d)
