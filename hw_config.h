#ifndef _HW_CONFIG_H_
#define _HW_CONFIG_H_

#define FSROOT "/fs"

/* M5Stack */
#if defined(ARDUINO_M5Stack_Core_ESP32) || defined(ARDUINO_M5STACK_FIRE)

// Uncomment one of below, M5Stack support SPIFFS and SD
// #define FILESYSTEM_BEGIN SPIFFS.begin(true, FSROOT); FS filesystem = SPIFFS;
#define FILESYSTEM_BEGIN SD.begin(4, SPI, 40000000, FSROOT); FS filesystem = SD;

/* enable audio */
#define HW_AUDIO
#define HW_AUDIO_SAMPLERATE 22050

/* controller is I2C M5Stack CardKB */
#define HW_CONTROLLER_I2C_M5CARDKB

/* Odroid-Go */
#elif defined(ARDUINO_ODROID_ESP32)

// Uncomment one of below, ODROID support SPIFFS and SD
// #define FILESYSTEM_BEGIN SPIFFS.begin(false, FSROOT); FS filesystem = SPIFFS;
#define FILESYSTEM_BEGIN SD.begin(SS, SPI, 40000000, FSROOT); FS filesystem = SD;

/* enable audio */
#define HW_AUDIO
#define HW_AUDIO_SAMPLERATE 22050

/* controller is GPIO */
#define HW_CONTROLLER_GPIO
#define HW_CONTROLLER_GPIO_ANALOG_JOYSTICK
#define HW_CONTROLLER_GPIO_UP_DOWN 35
#define HW_CONTROLLER_GPIO_LEFT_RIGHT 34
#define HW_CONTROLLER_GPIO_SELECT 27
#define HW_CONTROLLER_GPIO_START 39
#define HW_CONTROLLER_GPIO_A 32
#define HW_CONTROLLER_GPIO_B 33
#define HW_CONTROLLER_GPIO_X 13
#define HW_CONTROLLER_GPIO_Y 0

/* TTGO T-Watch */
#elif defined(ARDUINO_T) || defined(ARDUINO_TWATCH_BASE) || defined(ARDUINO_TWATCH_2020_V1) || defined(ARDUINO_TWATCH_2020_V2) // TTGO T-Watch

// TTGO T-watch with game module only support SPIFFS
#define FILESYSTEM_BEGIN SPIFFS.begin(false, FSROOT); FS filesystem = SPIFFS;

/* buzzer audio */
#define HW_AUDIO_BUZZER
#define HW_AUDIO_BUZZER_PIN 4
#define HW_AUDIO_SAMPLERATE 22050 // nofrendo minimum sample rate

/* controller is GPIO */
#define HW_CONTROLLER_GPIO
#define HW_CONTROLLER_GPIO_ANALOG_JOYSTICK
#define HW_CONTROLLER_GPIO_UP_DOWN 34
#define HW_CONTROLLER_GPIO_LEFT_RIGHT 33
#define HW_CONTROLLER_GPIO_SELECT 15
#define HW_CONTROLLER_GPIO_START 36
#define HW_CONTROLLER_GPIO_A 13
#define HW_CONTROLLER_GPIO_B 25
#define HW_CONTROLLER_GPIO_X 14
#define HW_CONTROLLER_GPIO_Y 26

/* ESP32-C3 + ST7789 240x240 custom hardware */
#else

/* ============================================================
 * 学而思小喵 掌机 (ESP32-D0WD 双核 + ST7735 160x128)
 *  - ROM 走 spiffs 分区 mmap 加载（Default 4MB with spiffs）
 *  - 音频禁用
 *  - 输入：掌机 6 个 GPIO 物理按键 + 保留 NimBLE 蓝牙手柄 PG-9193
 * ============================================================ */

/* ROM 通过 spiffs 分区 + esp_partition_mmap 加载，不使用文件系统 */
#define FILESYSTEM_BEGIN /* no filesystem */

/* 蜂鸣器音频：无源蜂鸣器 GPIO14，LEDC PWM 驱动（沿用 TTGO T-Watch 的 HW_AUDIO_BUZZER 实现） */
#define HW_AUDIO_BUZZER
#define HW_AUDIO_BUZZER_PIN 14
#define HW_AUDIO_SAMPLERATE 22050 // nofrendo minimum sample rate
/* 蜂鸣器音量（sound.c 使用）：100kHz 载波 PWM-DAC，duty = 128 + s*GAIN（限幅 0..255）。
 * signed 样本居中到 50% 占空比(无直流偏置)；GAIN 放大摆幅=响度。【保留音高=正常音乐】。
 * 代价：100kHz 偏离无源蜂鸣器 ~2kHz 谐振点→偏小声(物理限制，可接受)。
 * GAIN=16 默认(有音高、小声、正常)；再大只是更早削波成满摆幅方波，蜂鸣器响应音频基频(偏离谐振)
 * →响度仍由谐振决定，增益到顶也难更响(实测 16/48/100 听感无差)。
 * 想更响且不计音高→2kHz 谐振载波方案(LEDC 载波=2000Hz + |样本| 包络调制)。 */
#define HW_AUDIO_BUZZER_GAIN 16

/* 掌机 6 键（active-low，按下为低电平） */
#define HW_CONTROLLER_HANDHELD
#define HH_BTN_UP    2
#define HH_BTN_DOWN  13
#define HH_BTN_LEFT  27
#define HH_BTN_RIGHT 35   /* input-only, 需外部上拉 */
#define HH_BTN_A     34   /* input-only, 需外部上拉 */
#define HH_BTN_B     12   /* boot strapping pin, 上拉读取 */
/* 组合键：上+下+B = SELECT，上+下+A = START */

/* 保留 NimBLE 蓝牙手柄 (PG-9193) */
#define HW_CONTROLLER_BLE

#endif /* handheld / ESP32-C3 custom hardware */

#endif /* _HW_CONFIG_H_ */
