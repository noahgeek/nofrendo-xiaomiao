/* Arduino Nofrendo - ESP32-C3 + ST7789 240x240
 * Please check hw_config.h and display.cpp for configuration details
 */
#include <esp_task_wdt.h>

#include <Arduino_GFX_Library.h>

#include <SPI.h>
#include <SD.h>

#include "driver/gpio.h"
#include "hw_config.h"
#include "sd_state.h"
#include "sd_rom.h"
#include "rom_menu.h"

extern "C"
{
#include "src/nofrendo.h"
}

// BLE 测试模式：定义此宏后只测试 BLE，不进游戏
// #define BLE_TEST_ONLY

extern "C" void controller_init();
extern "C" uint32_t controller_read_input();
extern "C" void controller_ble_preinit();

int16_t bg_color;
extern Arduino_TFT *gfx;
extern void display_begin();

/* SD 卡：与 TFT 共用 HSPI(SPI2) 总线，引脚 SCK=18 MOSI=23 MISO=19 CS=22。
 * 与 TFT 共享同一 SPI 主机，靠存档任务暂停 NES 定时器避免总线并发访问。 */
static SPIClass sdSpi(HSPI);
static bool gSdOk = false;

/* ROM 选档 argv 缓存（栈变量在 nofrendo_main 后续路径中会被读写；放文件作用域静态更稳） */
static char g_rom_argv0[96] = "@spiffs";
/* ROM 选单表（从栈挪到 BSS）—— 64 项 × 68B ≈ 4.4KB，
 * 留在 loopTask 栈上会触发 Stack canary watchpoint，挪到全局避免溢出。 */
static sd_rom_entry_t g_roms[SD_ROM_MAX];

/* 在屏幕上打印单行（不滚屏） */
static void show_line(int y, const char *fmt, ...)
{
    char buf[80];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    gfx->setTextColor(0xFFFF);
    gfx->setTextSize(1);
    gfx->setCursor(0, y);
    gfx->print(buf);
}

void setup()
{
    Serial.begin(9600);
    delay(500);

    // UART0 RX (GPIO3) 内部上拉：抑制 PC→设备方向的浮空噪声。
    // 否则 '[' 等字节会被误收为 0xC0（甚至被吞掉），导致存档指令不可靠触发。
#if defined(ARDUINO_ARCH_ESP32)
    gpio_pullup_en(GPIO_NUM_3);
#endif

    // disable task watchdog (双核 ESP32，displayTask 会在 NES 定时器暂停时卡住 IDLE)
    esp_task_wdt_deinit();
    disableCore0WDT();
    disableCore1WDT();

    Serial.printf("\n=== Boot, free_heap=%d ===\n", esp_get_free_heap_size());

#ifdef BLE_TEST_ONLY
    // 仅测试 BLE 连接，不进游戏
    Serial.println("=== BLE TEST MODE ===");
    Serial.println("Press Z in serial monitor to start BLE scan");
    controller_init();
    return; // 不启动游戏
#endif

    display_begin();
    // [修复] GFX 全局 bus 的 begin() 会重设 HSPI pin matrix。
    // 之前 display.cpp 把 MISO 写 -1 时这一步就会把 GPIO19 的 MISO 路由清掉，
    // 导致 SD 卡读 0xFF。现已把 GFX bus MISO 改成 19，这里仍再调一次 sdSpi.begin()
    // 兜底，确保 SPI 路由 / GPIO19 方向都正确后再 SD.begin。
    sdSpi.begin(18 /* SCK */, 19 /* MISO */, 23 /* MOSI */, 22 /* CS */);
    pinMode(22, OUTPUT); digitalWrite(22, HIGH);
    gSdOk = SD.begin(22, sdSpi, 4000000, "/sd");
    sd_state_set_mounted(gSdOk ? 1 : 0);
    if (gSdOk)
    {
        uint8_t ct = SD.cardType();
        Serial.printf("SD mounted OK (/sd), type=%d, size=%llu MB\n",
                      ct, (unsigned long long)SD.cardSize() / (1024 * 1024));
    }
    else
    {
        Serial.println("SD mount FAILED (save will fall back to partition)");
        Serial.println("  -> 请确认已插入 FAT32 格式的 MicroSD 卡，且接触良好");
    }

    /* === 选档：SD 卡优先 ===
     * 1) SD 挂载成功 + /sd/nes/ 里有 .nes → 显示选档菜单
     * 2) 否则回退到 spiffs 分区（@spiffs） */
    const char *rom_argv0 = "@spiffs";
    char sd_argv0_buf[96] = {0};

    /* controller_init 必须早于 menu（menu 用 controller_read_input 取键）。
     * 该函数幂等：内部用 if (!gSaveLoadTask) 守卫重复创建；BLE 重复扫描会被忽略。 */
    controller_init();

    if (gSdOk) {
        int n = sd_rom_scan(g_roms, SD_ROM_MAX);
        Serial.printf("SD ROM scan: %d ROM(s) found in /sd/nes/\n", n);
        if (n > 0) {
            int last = sd_rom_load_lastidx();
            int start = (last >= 0 && last < n) ? last : 0;
            gfx->fillScreen(bg_color);
            show_line(20, "SD: %d ROM(s) found", n);
            show_line(34, "A/START: select");
            delay(800);

            int sel = rom_menu_show(g_roms, n, start);
            if (sel < 0) {
                Serial.println("ROM menu cancelled, fallback to spiffs");
                show_line(50, "Cancelled -> spiffs");
                delay(600);
            } else {
                sd_rom_save_lastidx(sel);
                char path[80];
                sd_rom_fullpath(path, sizeof(path), g_roms[sel].name);
                /* argv0 形如 "@sd:/sd/nes/Chase.nes" */
                snprintf(sd_argv0_buf, sizeof(sd_argv0_buf), "@sd:%s", path);
                rom_argv0 = sd_argv0_buf;
                Serial.printf("ROM selected: %s (argv0=%s)\n", g_roms[sel].name, rom_argv0);
            }
        } else {
            Serial.println("No ROM in /sd/nes/, fallback to spiffs");
            show_line(20, "No ROM on SD");
            show_line(34, "fallback -> spiffs");
            delay(800);
        }
    } else {
        Serial.println("SD not mounted, fallback to spiffs");
        show_line(20, "SD mount FAIL");
        show_line(34, "fallback -> spiffs");
        delay(800);
    }

    char *argv[1];
    strncpy(g_rom_argv0, rom_argv0, sizeof(g_rom_argv0) - 1);
    g_rom_argv0[sizeof(g_rom_argv0) - 1] = 0;
    argv[0] = g_rom_argv0;

    Serial.printf("NoFrendo start (argv0=%s)!\n", argv[0]);
    /* 选档结束后开启 BLE 扫描（menu 期间不需要） */
    controller_ble_preinit();
    nofrendo_main(1, argv);
    Serial.println("NoFrendo end!\n");
}

void loop()
{
#ifdef BLE_TEST_ONLY
    // BLE 测试模式：在 loop 中读取串口字符触发扫描
    controller_read_input();
    delay(20);
#endif
}
