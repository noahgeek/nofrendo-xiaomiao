/*
 * Controller: Serial + Handheld 6 keys (ESP32)
 * 串口始终可用；掌机 6 个 GPIO 物理按键。
 *
 * 菜单式存读档（内存中转方案）：
 *   组合键触发菜单 → sdTask 暂停 NES 定时器 → 显示 2 槽位菜单（含存档时间）
 *   → 用户选择槽位 → 恢复 NES 定时器 → 在 NES 回调内调 state_save/state_request_load
 *   → sdTask 异步处理 SD 卡读写（暂停定时器）→ 读档就绪后在 NES 回调内调 state_load
 *
 *   存档文件：/save/<rom_name>.sa1 或 .sa2
 *   优点：游戏暂停后单键操作，避免同时按 3 键造成后台混淆死机；
 *         NES 状态读写都在 NES 回调内同步完成（状态稳定），SD 卡操作在独立任务异步完成。
 */
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <time.h>
#include "hw_config.h"
#include "web_server.h"

extern "C" void handheld_sound_toggle();
extern "C" void nofrendo_pause_timer();
extern "C" void nofrendo_resume_timer();
extern "C" int  state_save(int slot);
extern "C" int  state_load(int slot);
extern "C" void state_request_load(int slot);
extern "C" int  state_is_load_ready(void);
extern "C" int  state_has_pending(void);
extern "C" void state_sd_task(void);
extern "C" unsigned long state_get_slot_time(int slot);

/* ESP32 ROM 直接写 UART0，调试必现 */
extern "C" int ets_printf(const char *fmt, ...);

extern Arduino_TFT *gfx;
extern int16_t bg_color;

/* gMenuMode：0=无, 1=请求存档菜单, 2=请求读档菜单
 * 由 handheldReadInput 设置，sdTask 检测并处理 */
static volatile int gMenuMode = 0;

/* g_pending_save/g_pending_load：菜单选完后设置，
 * 由 controller_read_input（NES 回调内）检测并调 state_save/state_request_load。
 * -1=无, 0/1=槽位 */
static volatile int g_pending_save = -1;
static volatile int g_pending_load = -1;
/* 读档请求的槽位，state_load 时传入（仅用于提示消息） */
static volatile int g_load_slot_pending = -1;

// ========== 存读档菜单 UI ==========
#define MENU_TITLE_H   14
#define MENU_SLOT_H    32
#define MENU_FOOT_H    14
#define MENU_SLOT_Y1   (MENU_TITLE_H + 4)
#define MENU_SLOT_Y2   (MENU_SLOT_Y1 + MENU_SLOT_H + 2)
#define MENU_FOOT_Y    (128 - MENU_FOOT_H)

/* 把 time_t 格式化为 "YYYY-MM-DD HH:MM" 显示在 buf 中 */
static void format_time(char *buf, size_t n, unsigned long t)
{
    if (t == 0) {
        snprintf(buf, n, "  -- no save --");
        return;
    }
    time_t tt = (time_t)t;
    struct tm *lt = localtime(&tt);
    if (!lt) {
        snprintf(buf, n, "  %lu", t);
        return;
    }
    snprintf(buf, n, "  %04d-%02d-%02d %02d:%02d",
             lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday,
             lt->tm_hour, lt->tm_min);
}

static void draw_menu_title(int mode)
{
    uint16_t bg = (mode == 1) ? 0xF800 : 0x001F;  /* 存档=红，读档=蓝 */
    gfx->fillRect(0, 0, 160, MENU_TITLE_H, bg);
    gfx->setTextColor(0xFFFF);
    gfx->setTextSize(2);
    gfx->setCursor(20, 1);
    gfx->printf("%s", mode == 1 ? "SAVE" : "LOAD");
    gfx->setTextSize(1);
    gfx->setCursor(80, 4);
    gfx->print("A:OK B:ESC");
}

static void draw_slot(int slot, unsigned long t, bool selected)
{
    int y = (slot == 0) ? MENU_SLOT_Y1 : MENU_SLOT_Y2;
    uint16_t bg = selected ? 0xFFE0 : 0x0000;  /* 选中=黄底 */
    uint16_t fg = selected ? 0x0000 : 0xFFFF;

    gfx->fillRect(0, y, 160, MENU_SLOT_H, bg);

    /* 槽位标题 */
    gfx->setTextColor(fg);
    gfx->setTextSize(2);
    gfx->setCursor(4, y + 2);
    gfx->printf("Slot %d", slot + 1);

    /* 存档时间 */
    gfx->setTextSize(1);
    gfx->setCursor(4, y + 22);
    char tbuf[24];
    format_time(tbuf, sizeof(tbuf), t);
    gfx->print(tbuf);
}

static void draw_menu_footer(const char *msg)
{
    gfx->fillRect(0, MENU_FOOT_Y, 160, MENU_FOOT_H, 0x0000);
    gfx->setTextColor(0x7BEF);
    gfx->setTextSize(1);
    gfx->setCursor(2, MENU_FOOT_Y + 3);
    gfx->print(msg);
}

/* 显示存档/读档菜单，返回选中的 slot (0 或 1)，取消返回 -1
 * 调用前必须暂停 NES 定时器（SPI2 空闲），因为 state_get_slot_time 要读 SD 卡 */
static int show_save_load_menu(int mode)
{
    /* 获取两个槽位的存档时间（SD 只读操作） */
    unsigned long t1 = state_get_slot_time(0);
    unsigned long t2 = state_get_slot_time(1);

    int sel = 0;

    /* 清屏并绘制菜单 */
    gfx->fillScreen(0x0000);
    draw_menu_title(mode);
    draw_slot(0, t1, sel == 0);
    draw_slot(1, t2, sel == 1);
    draw_menu_footer("UP/DOWN: select");

    /* 等待组合键释放，避免立刻触发确认 */
    while (digitalRead(HH_BTN_LEFT)  == 0 ||
           digitalRead(HH_BTN_RIGHT) == 0 ||
           digitalRead(HH_BTN_A)     == 0 ||
           digitalRead(HH_BTN_B)     == 0) {
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    /* 输入循环：边沿检测 */
    bool prevUp = false, prevDown = false, prevA = false, prevB = false;
    for (;;) {
        bool up    = (digitalRead(HH_BTN_UP)    == 0);
        bool down  = (digitalRead(HH_BTN_DOWN)  == 0);
        bool a     = (digitalRead(HH_BTN_A)     == 0);
        bool b     = (digitalRead(HH_BTN_B)     == 0);

        if (up && !prevUp) {
            sel = 0;
            draw_slot(0, t1, true);
            draw_slot(1, t2, false);
        }
        if (down && !prevDown) {
            sel = 1;
            draw_slot(0, t1, false);
            draw_slot(1, t2, true);
        }
        if (a && !prevA) {
            /* 等待 A 键释放 */
            while (digitalRead(HH_BTN_A) == 0) vTaskDelay(pdMS_TO_TICKS(15));
            return sel;
        }
        if (b && !prevB) {
            while (digitalRead(HH_BTN_B) == 0) vTaskDelay(pdMS_TO_TICKS(15));
            return -1;
        }

        prevUp = up; prevDown = down; prevA = a; prevB = b;

        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

// ===== sdTask：处理菜单请求 + 异步 SD 卡读写 =====
static TaskHandle_t gSdTask = NULL;

static void sdTask(void *arg)
{
    for (;;) {
        /* 1. 处理菜单请求 */
        if (gMenuMode != 0) {
            int mode = gMenuMode;
            ets_printf("[sd] menu mode=%d enter\n", mode);

            /* 暂停 NES 定时器 + 挂起 nes_emulate 主循环 → displayTask 阻塞 → SPI2 空闲
             * state_get_slot_time 需要读 SD 卡获取存档时间，show_save_load_menu 用 gfx 绘制菜单 */
            nofrendo_pause_timer();
            /* 50ms 足够 nes_emulate 跑到循环顶部检测到挂起标志并 vTaskDelay(2)，
             * 也足够 displayTask 把 vidQueue 残留帧消费完进入阻塞（SPI2 空闲）。 */
            vTaskDelay(pdMS_TO_TICKS(50));

            ets_printf("[sd] menu show\n");
            /* 显示菜单并等待用户选择 */
            int slot = show_save_load_menu(mode);
            ets_printf("[sd] menu slot=%d\n", slot);

            /* 恢复 NES 定时器，让 NES 回调处理 state_save/state_request_load */
            nofrendo_resume_timer();
            vTaskDelay(pdMS_TO_TICKS(30));

            gMenuMode = 0;

            if (slot >= 0) {
                if (mode == 1) {
                    g_pending_save = slot;
                    ets_printf("[sd] pending_save=%d\n", slot);
                } else {
                    g_pending_load = slot;
                    ets_printf("[sd] pending_load=%d\n", slot);
                }
            }

            /* 等待所有按键释放，避免再次触发组合键 */
            while (digitalRead(HH_BTN_LEFT)  == 0 ||
                   digitalRead(HH_BTN_RIGHT) == 0 ||
                   digitalRead(HH_BTN_A)     == 0 ||
                   digitalRead(HH_BTN_B)     == 0 ||
                   digitalRead(HH_BTN_UP)    == 0 ||
                   digitalRead(HH_BTN_DOWN)  == 0) {
                vTaskDelay(pdMS_TO_TICKS(20));
            }
        }

        /* 2. 处理 SD 卡待处理操作（存档写 / 读档读）
         * NES 回调会设置 g_save_pending/g_load_pending（通过 state_save/state_request_load） */
        if (state_has_pending()) {
            ets_printf("[sd] sd_task enter\n");
            nofrendo_pause_timer();
            vTaskDelay(pdMS_TO_TICKS(50));
            state_sd_task();
            vTaskDelay(pdMS_TO_TICKS(10));
            nofrendo_resume_timer();
            ets_printf("[sd] sd_task done\n");
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// ========== 串口控制 ==========
static uint32_t serialReadInput() {
  static uint32_t state = 0xFFFFFFFF;
  static int holdFrames = 0;

  while (Serial.available()) {
    char c = Serial.read();
    uint32_t mask = 0;
    switch (c) {
      case 'w': case 'W': mask = 1 << 0; break;
      case 's': case 'S': mask = 1 << 1; break;
      case 'a': case 'A': mask = 1 << 2; break;
      case 'd': case 'D': mask = 1 << 3; break;
      case 'v': case 'V': mask = 1 << 4; break;
      case 'b': case 'B': mask = 1 << 5; break;
      case 'k': case 'K': mask = 1 << 6; break;
      case 'j': case 'J': mask = 1 << 7; break;
      case '[':
        if (gMenuMode == 0) {
          gMenuMode = 1;
          Serial.println("== SAVE MENU (serial) ==");
        }
        break;
      case ']':
        if (gMenuMode == 0) {
          gMenuMode = 2;
          Serial.println("== LOAD MENU (serial) ==");
        }
        break;
      case '\\':
        handheld_sound_toggle();
        Serial.println("== SOUND TOGGLE (serial) ==");
        break;
    }
    if (mask) {
      state &= ~mask;
      holdFrames = 10;
    }
  }

  if (holdFrames > 0) {
    holdFrames--;
    if (holdFrames == 0) state = 0xFFFFFFFF;
  }
  return state;
}

// ========== 掌机 GPIO 6 键 ==========
#if defined(HW_CONTROLLER_HANDHELD)
static void handheldInitPins() {
  pinMode(HH_BTN_UP, INPUT_PULLUP);
  pinMode(HH_BTN_DOWN, INPUT_PULLUP);
  pinMode(HH_BTN_LEFT, INPUT_PULLUP);
  pinMode(HH_BTN_B, INPUT_PULLUP);
  pinMode(HH_BTN_A, INPUT);
  pinMode(HH_BTN_RIGHT, INPUT);
}

static uint32_t handheldReadInput() {
  bool up    = (digitalRead(HH_BTN_UP)    == 0);
  bool down  = (digitalRead(HH_BTN_DOWN)  == 0);
  bool left  = (digitalRead(HH_BTN_LEFT)  == 0);
  bool right = (digitalRead(HH_BTN_RIGHT) == 0);
  bool a     = (digitalRead(HH_BTN_A)     == 0);
  bool b     = (digitalRead(HH_BTN_B)     == 0);

  uint32_t state = 0xFFFFFFFF;

  /* 菜单激活时屏蔽所有按键输入给游戏 */
  if (gMenuMode != 0) return state;

  bool select = up && down && b;
  bool start  = up && down && a;
  if (select) { state &= ~(1u << 4); up = down = b = false; }
  if (start)  { state &= ~(1u << 5); up = down = a = false; }

  /* 组合键（边沿触发）：左+右+B=存档菜单，左+右+A=读档菜单 */
  static bool prevSave = false, prevLoad = false, prevSound = false;
  bool saveCombo  = left && right && b && !up && !down;
  bool loadCombo  = left && right && a && !up && !down;
  bool soundCombo = left && up && right && a && !down;
  if (saveCombo && !prevSave) {
    gMenuMode = 1;
    Serial.println("== SAVE MENU ==");
  }
  if (loadCombo && !prevLoad) {
    gMenuMode = 2;
    Serial.println("== LOAD MENU ==");
  }
  if (soundCombo && !prevSound) { handheld_sound_toggle(); Serial.println("== SOUND TOGGLE =="); }
  prevSave = saveCombo; prevLoad = loadCombo; prevSound = soundCombo;

  /* 屏蔽组合键的按键输出 */
  if (saveCombo)  { left = right = b = false; }
  if (loadCombo)  { left = right = a = false; }
  if (soundCombo) { left = up = right = a = false; }

  if (up)    state &= ~(1u << 0);
  if (down)  state &= ~(1u << 1);
  if (left)  state &= ~(1u << 2);
  if (right) state &= ~(1u << 3);
  if (a)     state &= ~(1u << 6);
  if (b)     state &= ~(1u << 7);
  return state;
}
#endif

// ========== 对外接口 ==========
extern "C" void controller_init() {
  Serial.println("Serial: W/A/S/D=方向 V=SELECT B=START K=A J=B  [=SAVE ]=LOAD  \\=声音");
  Serial.println("Handheld: 上2/下13/左27/右35/A34/B12  上+下+B=SELECT 上+下+A=START");
  Serial.println("存档菜单: 左+右+B   读档菜单: 左+右+A   声音开关: 左+上+右+A");

  if (!gSdTask) {
    xTaskCreate(sdTask, "sdTask", 8192, NULL, 1, &gSdTask);
  }

#if defined(HW_CONTROLLER_HANDHELD)
  handheldInitPins();
#endif
}

extern "C" uint32_t controller_read_input() {
  uint32_t state = serialReadInput();

#if defined(HW_CONTROLLER_HANDHELD)
  state &= handheldReadInput();
#endif

  /* 在 NES 定时器回调内处理待存档/读档（NES 状态稳定，绝对安全） */
  if (g_pending_save >= 0) {
    state_save(g_pending_save);
    g_pending_save = -1;
  }

  if (g_pending_load >= 0) {
    state_request_load(g_pending_load);
    g_load_slot_pending = g_pending_load;
    g_pending_load = -1;
  }

  /* 读档数据就绪时，在 NES 回调内同步恢复 NES 状态 */
  if (g_load_slot_pending >= 0 && state_is_load_ready()) {
    state_load(g_load_slot_pending);
    g_load_slot_pending = -1;
  }

  return state;
}
