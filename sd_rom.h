/*
 * sd_rom.h - C 可调用的 SD 卡 ROM 列表/选档工具
 * 供 ino 调用，底层用 Arduino SD.h（C++）。
 *
 * ROM 路径约定：
 *   - 默认 ROM 目录：/sd/nes/
 *   - 文件后缀：.nes（不区分大小写）
 *   - 列表文件（每行一个文件名，相对 /sd/nes/）：/sd/nes/romlist.txt（可选）
 *     若该文件存在则按其顺序+过滤 .nes 后缀展示；否则扫描目录。
 *   - 上次选择：/sd/nes/.lastidx（单字节 0..255），下次启动自动恢复高亮。
 */
#ifndef _SD_ROM_H_
#define _SD_ROM_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 最多展示的 ROM 数量（屏幕 160x128 一次能放约 7 行，留余量） */
#define SD_ROM_MAX 64

typedef struct {
    char name[64];   /* ROM 文件名（不含路径），例如 "SuperMario.nes" */
    uint32_t size;   /* 文件大小（字节） */
} sd_rom_entry_t;

/* 扫描 SD 卡，返回找到的 .nes 文件个数。失败返回 -1。
 * 优先读 /sd/nes/romlist.txt；否则扫描 /sd/nes/ 目录。
 * 输出按文件名升序。 */
int sd_rom_scan(sd_rom_entry_t *out, int max_out);

/* 读取 /sd/nes/.lastidx，无文件返回 -1。idx 范围 0..255。 */
int sd_rom_load_lastidx(void);

/* 写入 /sd/nes/.lastidx；失败返回 -1。 */
int sd_rom_save_lastidx(int idx);

/* 拼接完整路径："/sd/nes/" + name，结果写入 buf。
 * 例：sd_rom_fullpath(buf, "Chase.nes", 64) -> "/sd/nes/Chase.nes" */
void sd_rom_fullpath(char *buf, size_t n, const char *name);

/* 把任意 SD 上的子路径拼成 "/sd/" + 子路径，例 "nes/Chase.nes" -> "/sd/nes/Chase.nes" */
void sd_rom_make_sdpath(char *buf, size_t n, const char *subpath);

/* 读取整个 SD 文件到新分配的堆缓冲区。*out_buf 由调用者 NOFRENDO_FREE 释放。
 * 成功返回 0；失败返回 -1。 */
int sd_rom_read_all(const char *sd_path, uint8_t **out_buf, uint32_t *out_size);

#ifdef __cplusplus
}
#endif

#endif /* _SD_ROM_H_ */
