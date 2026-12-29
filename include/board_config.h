#pragma once

// Verified hardware mapping for Waveshare ESP32-S3-Touch-AMOLED-2.06
// Reference: waveshareteam/ESP32-S3-Touch-AMOLED-2.06

// QSPI AMOLED Display (CO5300, 410 x 502)
#define LCD_SDIO0       4
#define LCD_SDIO1       5
#define LCD_SDIO2       6
#define LCD_SDIO3       7
#define LCD_SCLK        11
#define LCD_CS          12
#define LCD_RESET       8
#define LCD_WIDTH       410
#define LCD_HEIGHT      502
#define LCD_COL_OFFSET1 22
#define LCD_ROW_OFFSET1 0
#define LCD_COL_OFFSET2 0
#define LCD_ROW_OFFSET2 0

// Shared I2C Bus (Touch FT3168, PMU AXP2101, Audio ES8311, IMU QMI8658, RTC PCF85063)
#define IIC_SDA         15
#define IIC_SCL         14
#define I2C_PORT_NUM    0

// Capacitive Touch Controller (FT3168)
#define TP_I2C_ADDR     0x38
#define TP_INT          38
#define TP_RESET        9

// Power Management IC (AXP2101)
#define AXP2101_I2C_ADDR 0x34

// Audio Codec (ES8311) + Full-Duplex I2S + Speaker Power Amp
#define I2S_BCLK_PIN    41
#define I2S_WS_PIN      45
#define I2S_DOUT_PIN    40
#define I2S_DIN_PIN     42
#define I2S_MCLK_PIN    16
#define AUDIO_PA_PIN    46

// Side Buttons
#define BTN_BOOT_PIN    0   // Active LOW; physical Push-to-Talk / Tap-to-Talk button

// Audio Streaming Parameters
// I2S + ES8311 runs natively at 24 kHz (matches Gemini Live 24 kHz output with zero resampling).
// Microphone input is downsampled 3:2 (24 kHz -> 16 kHz) for Gemini Live input.
#define AUDIO_I2S_RATE_HZ       24000
#define AUDIO_GEMINI_IN_RATE_HZ 16000
#define AUDIO_GEMINI_OUT_RATE_HZ 24000
#define AUDIO_DEFAULT_VOLUME    80    // 0 - 100
#define AUDIO_DEFAULT_MIC_GAIN  3     // ES8311 gain step 0 - 7 (3 = 18 dB)
