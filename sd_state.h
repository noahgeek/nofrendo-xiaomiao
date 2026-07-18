/*
 * sd_state.h - C 可调用的 SD 卡存档封装
 * 存档文件放在 /save/ 目录下，名为 <rom_name>.sav
 */
#ifndef _SD_STATE_H_
#define _SD_STATE_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void sd_state_set_mounted(int m);
int sd_state_is_mounted(void);

/* rom_name 为 ROM 文件名（不含路径），存档路径为 /save/<rom_name>.sav */
int sd_state_write(const uint8_t *data, size_t len, const char *rom_name);
int sd_state_read(uint8_t *data, size_t len, const char *rom_name);

#ifdef __cplusplus
}
#endif

#endif /* _SD_STATE_H_ */
