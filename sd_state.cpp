/*
 * sd_state.cpp - C 可调用的 SD 卡存档封装实现
 * 与 TFT 共用 HSPI(SPI2) 总线：SD 卡引脚 SCK=18 MOSI=23 MISO=19 CS=22。
 * 调用方（存档任务）已暂停 NES 定时器，避免与显示任务并发访问总线。
 * 存档文件放在 /save/ 目录下，名为 slot_<n>.sav。
 */
#include "sd_state.h"

#include <SD.h>
#include <SPI.h>

static int g_sd_mounted = 0;

void sd_state_set_mounted(int m)
{
	g_sd_mounted = m ? 1 : 0;
	/* 挂载时确保 /save 目录存在 */
	if (g_sd_mounted) {
		if (!SD.exists("/save")) {
			SD.mkdir("/save");
		}
	}
}

int sd_state_is_mounted(void)
{
	return g_sd_mounted;
}

static const char *slot_path(int slot, char *buf, size_t n)
{
	snprintf(buf, n, "/save/slot_%d.sav", slot);
	return buf;
}

int sd_state_write(const uint8_t *data, size_t len, int slot)
{
	if (!g_sd_mounted)
		return -1;

	/* 确保 /save 目录存在 */
	if (!SD.exists("/save")) {
		if (!SD.mkdir("/save")) {
			return -1;
		}
	}

	char path[40];
	slot_path(slot, path, sizeof(path));

	/* 先删除旧文件（SD 库的 FILE_WRITE 是追加模式，不覆盖旧内容） */
	if (SD.exists(path)) {
		SD.remove(path);
	}

	File f = SD.open(path, FILE_WRITE);
	if (!f) {
		return -1;
	}

	size_t w = f.write(data, len);
	f.close();
	return (w == len) ? 0 : -1;
}

int sd_state_read(uint8_t *data, size_t len, int slot)
{
	if (!g_sd_mounted)
		return -1;

	char path[40];
	slot_path(slot, path, sizeof(path));

	File f = SD.open(path, FILE_READ);
	if (!f) {
		return -1;
	}

	if ((size_t)f.size() != len) {
		f.close();
		return -1;
	}

	size_t r = f.read(data, len);
	f.close();
	return (r == len) ? 0 : -1;
}
