/*
 * sd_state.h - C 可调用的 SD 卡存档封装
 * 供 nesstate.c（C 文件）调用，底层用 Arduino SD.h（C++）。
 * 文件按槽位存放在 /sd/nes_state_<slot>.sav，二进制写入整个 state_blob_t。
 */
#ifndef _SD_STATE_H_
#define _SD_STATE_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 设置 SD 是否已挂载（由 ino 的 setup() 在 SD.begin 后调用） */
void sd_state_set_mounted(int m);

/* SD 是否已挂载 */
int sd_state_is_mounted(void);

/* 写入 len 字节到指定槽位的存档文件；成功返回 0，失败返回 -1 */
int sd_state_write(const uint8_t *data, size_t len, int slot);

/* 从指定槽位读取 len 字节；成功返回 0，失败（含文件不存在/长度不符）返回 -1 */
int sd_state_read(uint8_t *data, size_t len, int slot);

#ifdef __cplusplus
}
#endif

#endif /* _SD_STATE_H_ */
