extern "C"
{
#include "src/nes/nes.h"
}

#include "hw_config.h"

#include <Arduino_GFX_Library.h>

/* M5Stack */
#if defined(ARDUINO_M5Stack_Core_ESP32) || defined(ARDUINO_M5STACK_FIRE)

#define TFT_BRIGHTNESS 255 /* 0 - 255 */
#define TFT_BL 32
Arduino_DataBus *bus = new Arduino_ESP32SPI(27 /* DC */, 14 /* CS */, SCK, MOSI, MISO);
Arduino_ILI9342 *gfx = new Arduino_ILI9342(bus, 33 /* RST */, 1 /* rotation */);

/* Odroid-Go */
#elif defined(ARDUINO_ODROID_ESP32)

#define TFT_BRIGHTNESS 191 /* 0 - 255 */
#define TFT_BL 14
Arduino_DataBus *bus = new Arduino_ESP32SPI(21 /* DC */, 5 /* CS */, SCK, MOSI, MISO);
Arduino_ILI9341 *gfx = new Arduino_ILI9341(bus, -1 /* RST */, 3 /* rotation */);

/* TTGO T-Watch */
#elif defined(ARDUINO_T) || defined(ARDUINO_TWATCH_BASE) || defined(ARDUINO_TWATCH_2020_V1) || defined(ARDUINO_TWATCH_2020_V2) // TTGO T-Watch

#define TFT_BRIGHTNESS 255 /* 0 - 255 */
#define TFT_BL 12
Arduino_DataBus *bus = new Arduino_ESP32SPI(27 /* DC */, 5 /* CS */, 18 /* SCK */, 19 /* MOSI */, -1 /* MISO */);
Arduino_ST7789 *gfx = new Arduino_ST7789(bus, -1 /* RST */, 1 /* rotation */, true /* IPS */, 240, 240, 0, 80);

/* ESP32-C3 + ST7789 240x240 custom hardware */
#else

/* ============================================================
 * 学而思小喵 掌机 ST7735 160x128 (SPI2/HSPI)
 *   SCK=GPIO18  MOSI=GPIO23  CS=GPIO5  DC=GPIO4  RES=GPIO19
 *   RES 与 SD 卡 MISO 复用 GPIO19：这是 SD 卡读取失败的根因。
 *   修复要点：
 *   1) 屏幕 bus 的 miso 设为 19(非 -1)，让 GFX 初始化 HSPI 时启用 usr_miso 采样，SD 可读取；
 *   2) 屏幕 RST 改为 -1(软件复位命令)，不再把 GPIO19 配置成 OUTPUT 并保持高电平——
 *      否则 GPIO19 被屏幕 RST 占用为输出，SD 卡无法驱动 MISO(读全 0xFF)。释放后 GPIO19 完全归 SD。
 *   横屏 rotation=1 -> 160(宽) x 128(高)，色序 BGR
 *   背光常亮（无独立背光控制脚），不使用 TFT_BL
 * ============================================================ */
#define HANDHELD_DOWNSCALE 1  /* NES 256x240 缩小到 160x128 */
#define HH_SCR_W 160
#define HH_SCR_H 128

// 注意：MISO 必须传 19（不是 -1）。ST7735 自身是只写屏，不需要回读 MISO；
// 但 ESP32 的 SPIClass::begin() 在 miso=-1 时不会把 GPIO19 设为 INPUT，
// 等 GFX 重新 begin() 之后 sdSpi.begin() 之前那次配的 INPUT 就丢了，
// SD 卡驱动回读不到 MISO（CMD0=255）。把 19 显式让 GFX 一起配置成 INPUT，
// 虽然 GFX 永远不读 MISO，但 pin 已就位，SD 卡之后 begin() 时不冲突。
// （GFX bus 内部对 -1 有"跳过 pinMode"的逻辑，置 19 才是把总线脚配齐的关键）
Arduino_DataBus *bus = new Arduino_ESP32SPI(4 /* DC */, 5 /* CS */, 18 /* SCK */, 23 /* MOSI */, 19 /* MISO 释放给 SD 卡 */, HSPI /* SPI2 */);
Arduino_ST7735 *gfx = new Arduino_ST7735(
    bus, -1 /* RST: 用软件复位命令, 释放 GPIO19 给 SD 卡作 MISO */, 3 /* rotation: 横屏(270°, 修正180°翻转) */, false /* IPS */,
    128 /* panel width */, 160 /* panel height */,
    0, 0, 0, 0, false /* RGB 色序 (修正变色) */);

#endif /* handheld / ESP32-C3 custom hardware */

static int16_t w, h, frame_x, frame_y, frame_x_offset, frame_width, frame_height, frame_line_pixels;
extern int16_t bg_color;
extern uint16_t myPalette[];

extern void display_begin()
{
#ifdef HANDHELD_DOWNSCALE
    gfx->begin(27000000); // ST7735 SPI 27MHz，稳定优先
#else
    gfx->begin();
#endif
    bg_color = gfx->color565(24, 28, 24); // DARK DARK GREY
    gfx->fillScreen(bg_color);

#ifdef TFT_BL
    // turn display backlight on
    ledcSetup(1, 12000, 8);       // 12 kHz PWM, 8-bit resolution
    ledcAttachPin(TFT_BL, 1);     // assign TFT_BL pin to channel 1
    ledcWrite(1, TFT_BRIGHTNESS); // brightness 0 - 255
#endif
}

#ifdef HANDHELD_DOWNSCALE
/* 缩放映射表：目标像素 -> 源像素（最近邻） */
static uint16_t xmap[HH_SCR_W];
static uint16_t ymap[HH_SCR_H];
static uint16_t linebuf[HH_SCR_W];

extern "C" void display_init()
{
    w = gfx->width();   // 160
    h = gfx->height();  // 128
    for (int16_t x = 0; x < HH_SCR_W; x++)
        xmap[x] = (uint16_t)((uint32_t)x * NES_SCREEN_WIDTH / HH_SCR_W);   // 0..255
    for (int16_t y = 0; y < HH_SCR_H; y++)
        ymap[y] = (uint16_t)((uint32_t)y * NES_SCREEN_HEIGHT / HH_SCR_H);  // 0..239
}

extern "C" void display_write_frame(const uint8_t *data[])
{
    gfx->startWrite();
    gfx->writeAddrWindow(0, 0, HH_SCR_W, HH_SCR_H);
    for (int16_t y = 0; y < HH_SCR_H; y++)
    {
        const uint8_t *srow = data[ymap[y]];
        uint16_t *lp = linebuf;
        for (int16_t x = 0; x < HH_SCR_W; x++)
            *lp++ = myPalette[srow[xmap[x]]];
        gfx->writePixels(linebuf, HH_SCR_W);
    }
    gfx->endWrite();
}

extern "C" void display_clear()
{
    gfx->fillScreen(bg_color);
}
#else

extern "C" void display_init()
{
    w = gfx->width();
    h = gfx->height();
    if (w < 480) // assume only 240x240 or 320x240
    {
        if (w > NES_SCREEN_WIDTH)
        {
            frame_x = (w - NES_SCREEN_WIDTH) / 2;
            frame_x_offset = 0;
            frame_width = NES_SCREEN_WIDTH;
            frame_height = NES_SCREEN_HEIGHT;
            frame_line_pixels = frame_width;
        }
        else
        {
            frame_x = 0;
            frame_x_offset = (NES_SCREEN_WIDTH - w) / 2;
            frame_width = w;
            frame_height = NES_SCREEN_HEIGHT;
            frame_line_pixels = frame_width;
        }
        frame_y = (gfx->height() - NES_SCREEN_HEIGHT) / 2;
    }
    else // assume 480x320
    {
        frame_x = 0;
        frame_y = 0;
        frame_x_offset = 8;
        frame_width = w;
        frame_height = h;
        frame_line_pixels = frame_width / 2;
    }
}

extern "C" void display_write_frame(const uint8_t *data[])
{
    gfx->startWrite();
    if (w < 480)
    {
        gfx->writeAddrWindow(frame_x, frame_y, frame_width, frame_height);
        for (int32_t i = 0; i < NES_SCREEN_HEIGHT; i++)
        {
            gfx->writeIndexedPixels((uint8_t *)(data[i] + frame_x_offset), myPalette, frame_line_pixels);
        }
    }
    else
    {
        /* ST7796 480 x 320 resolution */

        /* Option 1:
         * crop 256 x 240 to 240 x 214
         * then scale up width x 2 and scale up height x 1.5
         * repeat a line for every 2 lines
         */
        // gfx->writeAddrWindow(frame_x, frame_y, frame_width, frame_height);
        // for (int16_t i = 10; i < (10 + 214); i++)
        // {
        //     gfx->writeIndexedPixelsDouble((uint8_t *)(data[i] + 8), myPalette, frame_line_pixels);
        //     if ((i % 2) == 1)
        //     {
        //         gfx->writeIndexedPixelsDouble((uint8_t *)(data[i] + 8), myPalette, frame_line_pixels);
        //     }
        // }

        /* Option 2:
         * crop 256 x 240 to 240 x 214
         * then scale up width x 2 and scale up height x 1.5
         * simply blank a line for every 2 lines
         */
        int16_t y = 0;
        for (int16_t i = 10; i < (10 + 214); i++)
        {
            gfx->writeAddrWindow(frame_x, y++, frame_width, 1);
            gfx->writeIndexedPixelsDouble((uint8_t *)(data[i] + 8), myPalette, frame_line_pixels);
            if ((i % 2) == 1)
            {
                y++; // blank line
            }
        }

        /* Option 3:
         * crop 256 x 240 to 240 x 240
         * then scale up width x 2 and scale up height x 1.33
         * repeat a line for every 3 lines
         */
        // gfx->writeAddrWindow(frame_x, frame_y, frame_width, frame_height);
        // for (int16_t i = 0; i < 240; i++)
        // {
        //     gfx->writeIndexedPixelsDouble((uint8_t *)(data[i] + 8), myPalette, frame_line_pixels);
        //     if ((i % 3) == 1)
        //     {
        //         gfx->writeIndexedPixelsDouble((uint8_t *)(data[i] + 8), myPalette, frame_line_pixels);
        //     }
        // }

        /* Option 4:
         * crop 256 x 240 to 240 x 240
         * then scale up width x 2 and scale up height x 1.33
         * simply blank a line for every 3 lines
         */
        // int16_t y = 0;
        // for (int16_t i = 0; i < 240; i++)
        // {
        //     gfx->writeAddrWindow(frame_x, y++, frame_width, 1);
        //     gfx->writeIndexedPixelsDouble((uint8_t *)(data[i] + 8), myPalette, frame_line_pixels);
        //     if ((i % 3) == 1)
        //     {
        //         y++; // blank line
        //     }
        // }
    }
    gfx->endWrite();
}

extern "C" void display_clear()
{
    gfx->fillScreen(bg_color);
}
#endif /* HANDHELD_DOWNSCALE */
