/*
 * rom_menu.h - SD 卡 ROM 选档菜单
 * 在 160x128 屏幕显示 ROM 列表，使用掌机按键 + 串口控制选择。
 */
#ifndef _ROM_MENU_H_
#define _ROM_MENU_H_

#include "sd_rom.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 显示选档菜单；start_idx 是默认高亮索引（通常来自 .lastidx）。
 * 返回选中项下标（0..count-1）；count<=0 或用户取消返回 -1。 */
int rom_menu_show(sd_rom_entry_t *roms, int count, int start_idx);

#ifdef __cplusplus
}
#endif

#endif /* _ROM_MENU_H_ */
