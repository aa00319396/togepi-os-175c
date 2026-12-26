#pragma once
/**
 * Waveshare ESP32-S3-Touch-AMOLED-1.75C Hardware Abstraction Header
 * Reference BSP:
 *   - https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C
 *   - https://github.com/78/xiaozhi-esp32 (boards/waveshare-s3-touch-amoled-1.75c)
 *
 * IMPORTANT: Before flashing a real board, verify each GPIO macro below against
 * the latest Waveshare 1.75C schematic revision (rev C) in their official BSP.
 */

#include <stdint.h>
#include <stdbool.h>

// 1.75" Round AMOLED Display (CO5300 QSPI, 466x466)
#define BSP_LCD_H_RES         466
#define BSP_LCD_V_RES         466
#define BSP_LCD_QSPI_HOST     SPI2_HOST
#define BSP_LCD_PIN_CS        12
#define BSP_LCD_PIN_PCLK      38
#define BSP_LCD_PIN_DATA0     4
#define BSP_LCD_PIN_DATA1     5
#define BSP_LCD_PIN_DATA2     6
#define BSP_LCD_PIN_DATA3     7
#define BSP_LCD_PIN_RST       39

// Shared I2C Bus (CST9217 Touch, QMI8658 IMU, AXP2101 PMU, PCF85063 RTC, ES8311, ES7210, TCA9554 IO Expander)
#define BSP_I2C_NUM           0
#define BSP_I2C_SDA           15
#define BSP_I2C_SCL           14
#define BSP_I2C_FREQ_HZ       400000

// Capacitive Touch (CST9217)
#define BSP_TOUCH_INT         11
#define BSP_TOUCH_RST         40

// Audio I2S Bus (ES8311 DAC Speaker + ES7210 Dual-Mic AEC ADC)
#define BSP_I2S_MCLK          42
#define BSP_I2S_BCLK          9
#define BSP_I2S_LRCK          45
#define BSP_I2S_DOUT          8
#define BSP_I2S_DIN           10
#define BSP_PA_ENABLE_GPIO    46

// Physical Side Buttons (ONLY 2 external buttons on the CNC aluminum housing!)
#define BSP_BTN_BOOT_GPIO     0     // Short: Pet Arc Dock | Long: Rotom Gemini AI | Double: HM05 Flash
#define BSP_BTN_PWR_EXIO_BIT  4     // EXIO4 via IO Expander — Short: Home/Watch | Double: 8-App Launcher

typedef enum {
  BTN_EVENT_NONE = 0,
  BTN_EVENT_PWR_SHORT,
  BTN_EVENT_PWR_DOUBLE,
  BTN_EVENT_BOOT_SHORT,
  BTN_EVENT_BOOT_DOUBLE,
  BTN_EVENT_BOOT_LONG
} togepi_btn_event_t;
