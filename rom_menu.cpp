/*
 * rom_menu.cpp - SD 卡 ROM 选档菜单实现
 *
 * 屏幕 160x128 (ST7735) 上展示 ROM 列表，使用掌机按键选择。
 *  - UP/DOWN: 上下移动选择
 *  - A / START: 确认（返回当前选中下标）
 *  - SELECT: 取消（返回 -1）
 *  - 串口 (W/S/D) 同 UP/DOWN，(J/K) 同 A/START
 */
#include "rom_menu.h"

#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include "hw_config.h"
#include "sd_rom.h"

extern Arduino_TFT *gfx;
extern int16_t bg_color;
extern "C" uint32_t controller_read_input(void);

/* 视觉参数 */
#define TITLE_H   10          /* 标题栏高度 (px) */
#define FOOTER_H  10          /* 底部提示栏高度 */
#define LINE_H    12          /* 列表每行高度 (px) */
#define VISIBLE   8           /* 一屏显示行数 = (128 - 10 - 10) / 12 ≈ 9，留点边距用 8 */

static void draw_header(int sel, int total)
{
    gfx->fillRect(0, 0, 160, TITLE_H, 0x0000);  /* 黑底 */
    gfx->setTextColor(0xFFE0);                   /* 黄字 */
    gfx->setTextSize(1);
    gfx->setCursor(2, 1);
    gfx->printf("ROMs %d/%d", sel + 1, total);
}

static void draw_footer(void)
{
    gfx->fillRect(0, 128 - FOOTER_H, 160, FOOTER_H, 0x0000);
    gfx->setTextColor(0x7BEF);  /* 灰字 */
    gfx->setCursor(2, 128 - FOOTER_H + 1);
    gfx->printf("A:OK B:Esc");
}

static void draw_item(int y, const char *name, uint32_t size, bool selected)
{
    uint16_t fg = selected ? 0x0000 : 0xFFFF;
    uint16_t bg = selected ? 0xFFE0 : bg_color;  /* 选中：黑字黄底 */
    gfx->fillRect(0, y, 160, LINE_H, bg);
    gfx->setTextColor(fg);
    gfx->setCursor(2, y + 2);

    /* 截断文件名（8x6 字符一行约 26 个；LINE_H=12 留单行） */
    char buf[28];
    size_t n = strlen(name);
    if (n > 25) n = 25;
    memcpy(buf, name, n);
    buf[n] = 0;
    gfx->print(buf);

    /* 右侧显示大小（KB），右对齐 */
    gfx->setCursor(160 - 28, y + 2);
    if (size < 1024)
        gfx->printf("%uB", (unsigned)size);
    else
        gfx->printf("%uKB", (unsigned)(size / 1024));
}

static void render(int sel, int top, sd_rom_entry_t *roms, int count)
{
    draw_header(sel, count);
    int y = TITLE_H;
    for (int i = 0; i < VISIBLE && (top + i) < count; i++) {
        draw_item(y, roms[top + i].name, roms[top + i].size, (top + i) == sel);
        y += LINE_H;
    }
    draw_footer();
}

int rom_menu_show(sd_rom_entry_t *roms, int count, int start_idx)
{
    if (count <= 0 || !roms) return -1;
    if (start_idx < 0 || start_idx >= count) start_idx = 0;

    int sel = start_idx;
    int top = sel - VISIBLE / 2;
    if (top < 0) top = 0;
    if (top > count - VISIBLE) top = count - VISIBLE;
    if (top < 0) top = 0;

    render(sel, top, roms, count);

    uint32_t prev = 0xFFFFFFFF;
    for (;;) {
        uint32_t now = controller_read_input();
        uint32_t just = (~now) & prev;   /* 由 1 -> 0 的边沿 = 刚刚按下 */
        prev = now;

        if (just & (1u << 0)) {           /* UP */
            if (sel > 0) {
                sel--;
                if (sel < top) top = sel;
            }
        }
        if (just & (1u << 1)) {           /* DOWN */
            if (sel < count - 1) {
                sel++;
                if (sel >= top + VISIBLE) top = sel - VISIBLE + 1;
            }
        }
        if (just & (1u << 6)) {           /* A -> 确认 */
            return sel;
        }
        if (just & (1u << 7)) {           /* B -> 取消 */
            return -1;
        }

        /* 只在按键有变化时重绘，省 CPU */
        if (just) render(sel, top, roms, count);
        delay(15);
    }
}
