#include "unity.h"
void reset_servo_tests(void);
void reset_backlight_tests(void);
void reset_photoresistor_tests(void);
void reset_camera_tests(void);
void reset_flash_tests(void);
void run_servo_tests(void);
void run_backlight_tests(void);
void run_photoresistor_tests(void);
void run_button_tests(void);
void run_camera_tests(void);
void run_flash_tests(void);

void setUp(void)
{
    reset_servo_tests();
    reset_backlight_tests();
    reset_photoresistor_tests();
    reset_camera_tests();
    reset_flash_tests();
}

void tearDown(void)
{
}

int main(void)
{
    UNITY_BEGIN();
    run_servo_tests();
    run_backlight_tests();
    run_photoresistor_tests();
    run_button_tests();
    run_camera_tests();
    run_flash_tests();
    return UNITY_END();
}
