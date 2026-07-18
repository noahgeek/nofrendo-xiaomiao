/*
 * sd_rom.cpp - SD 卡 ROM 列表/选档工具实现
 *
 * 注意：本文件包含 C++ 代码，被 .ino 直接 #include 即可。
 * 调用方需保证此时 SD.begin 已经成功（用 sd_state_is_mounted() 检查）。
 */
#include "sd_rom.h"

#include <SD.h>
#include <string.h>
#include <ctype.h>

#include <esp_heap_caps.h>

#define ROM_DIR_CANDIDATES  { "/nes", "/rom", "/sd/nes", "/sd/rom" }
#define LAST_FILE_FALLBACK   "/.nes_lastidx"

/* 启动时自动查找存在的 ROM 目录，缓存结果 */
static const char *g_rom_dir = NULL;

static const char *find_rom_dir(void)
{
    if (g_rom_dir) return g_rom_dir;
    const char *cands[] = ROM_DIR_CANDIDATES;
    for (int i = 0; i < (int)(sizeof(cands)/sizeof(cands[0])); i++) {
        File d = SD.open(cands[i]);
        if (d) {
            d.close();
            g_rom_dir = cands[i];
            return g_rom_dir;
        }
    }
    g_rom_dir = cands[0];  /* 默认回退到 /nes */
    return g_rom_dir;
}

/* 把字符转成小写（ASCII），用于后缀比较 */
static inline char lc(char c) { return (char)((c >= 'A' && c <= 'Z') ? c + 32 : c); }

static bool has_nes_ext(const char *name)
{
    size_t n = strlen(name);
    if (n < 4) return false;
    return lc(name[n - 4]) == '.' && lc(name[n - 3]) == 'n' &&
           lc(name[n - 2]) == 'e' && lc(name[n - 1]) == 's';
}

/* 按文件名升序插入（简单插入排序；列表数量受 SD_ROM_MAX 限制） */
static int insert_sorted(sd_rom_entry_t *arr, int n, const sd_rom_entry_t *e)
{
    if (n >= SD_ROM_MAX) return n;
    int i = n - 1;
    while (i >= 0 && strcasecmp(arr[i].name, e->name) > 0) {
        arr[i + 1] = arr[i];
        i--;
    }
    arr[i + 1] = *e;
    return n + 1;
}

void sd_rom_fullpath(char *buf, size_t n, const char *name)
{
    /* 用实际找到的 ROM 目录拼接 */
    snprintf(buf, n, "%s/%s", find_rom_dir(), name);
}

void sd_rom_make_sdpath(char *buf, size_t n, const char *subpath)
{
    /* 强制以 "/sd/" 开头；若用户已带此前缀则不重复加。 */
    if (subpath && subpath[0] == '/' && subpath[1] == 's' && subpath[2] == 'd' && subpath[3] == '/')
        snprintf(buf, n, "%s", subpath);
    else
        snprintf(buf, n, "/sd/%s", subpath ? subpath : "");
}

int sd_rom_read_all(const char *sd_path, uint8_t **out_buf, uint32_t *out_size)
{
    if (!out_buf || !out_size) return -1;
    *out_buf = NULL;
    *out_size = 0;

    File f = SD.open(sd_path, FILE_READ);
    if (!f) return -1;

    uint32_t sz = (uint32_t)f.size();
    if (sz < 16) { f.close(); return -1; }  /* 至少要装下 ines header */

    /* ROM 一般 16KB ~ 1MB 多；优先用 PSRAM（设备有 SPIRAM），回退内部 RAM */
    uint8_t *buf = (uint8_t *)heap_caps_malloc(sz, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
    if (!buf) buf = (uint8_t *)heap_caps_malloc(sz, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
    if (!buf) { f.close(); return -1; }

    uint32_t got = 0;
    while (got < sz) {
        int r = f.read(buf + got, sz - got);
        if (r <= 0) break;
        got += (uint32_t)r;
    }
    f.close();
    if (got != sz) {
        heap_caps_free(buf);
        return -1;
    }
    *out_buf = buf;
    *out_size = sz;
    return 0;
}

int sd_rom_scan(sd_rom_entry_t *out, int max_out)
{
    if (!out || max_out <= 0) return -1;
    memset(out, 0, sizeof(sd_rom_entry_t) * (size_t)max_out);

    const char *rom_dir = find_rom_dir();

    /* 优先读 romlist.txt（用户可指定顺序） */
    char list_path[48];
    snprintf(list_path, sizeof(list_path), "%s/romlist.txt", rom_dir);
    File lf = SD.open(list_path, FILE_READ);
    if (lf) {
        int n = 0;
        char line[80];
        while (lf.available() && n < max_out) {
            size_t got = lf.readBytesUntil('\n', line, sizeof(line) - 1);
            if (got == 0) continue;
            line[got] = 0;
            /* 去掉行尾 \r / 空白 */
            while (got > 0 && (line[got - 1] == '\r' || line[got - 1] == ' ' || line[got - 1] == '\t'))
                line[--got] = 0;
            /* 跳过空行 / 注释行 */
            if (got == 0 || line[0] == '#') continue;
            /* 列表文件只写文件名（不含路径）；允许省略 .nes */
            if (!has_nes_ext(line)) {
                if (got + 4 >= sizeof(line)) continue;
                strcat(line, ".nes");
            }
            if (strlen(line) >= sizeof(out[0].name)) continue;

            char full[80];
            sd_rom_fullpath(full, sizeof(full), line);
            File rf = SD.open(full, FILE_READ);
            if (!rf) continue;
            uint32_t sz = (uint32_t)rf.size();
            rf.close();

            sd_rom_entry_t e;
            memset(&e, 0, sizeof(e));
            strncpy(e.name, line, sizeof(e.name) - 1);
            e.size = sz;
            /* 用有序插入保证 romlist.txt 内用户顺序的同时，整体仍有序 */
            n = insert_sorted(out, n, &e);
        }
        lf.close();
        if (n > 0) return n;
        /* 文件存在但解析出 0 个，回退到目录扫描 */
    }

    /* 目录扫描 */
    File dir = SD.open(rom_dir);
    if (!dir) return 0;  /* 目录不存在视为无 ROM */

    int n = 0;
    File f = dir.openNextFile();
    while (f && n < max_out) {
        if (!f.isDirectory() && has_nes_ext(f.name())) {
            if (strlen(f.name()) < sizeof(out[0].name)) {
                sd_rom_entry_t e;
                memset(&e, 0, sizeof(e));
                strncpy(e.name, f.name(), sizeof(e.name) - 1);
                e.size = (uint32_t)f.size();
                n = insert_sorted(out, n, &e);
            }
        }
        f.close();
        f = dir.openNextFile();
    }
    if (f) f.close();
    dir.close();
    return n;
}

int sd_rom_load_lastidx(void)
{
    char path[48];
    snprintf(path, sizeof(path), "%s/.lastidx", find_rom_dir());
    File f = SD.open(path, FILE_READ);
    if (!f) return -1;
    if (f.size() < 1) { f.close(); return -1; }
    int v = f.read();
    f.close();
    return (v < 0) ? -1 : v;
}

int sd_rom_save_lastidx(int idx)
{
    if (idx < 0 || idx > 255) return -1;
    char path[48];
    snprintf(path, sizeof(path), "%s/.lastidx", find_rom_dir());
    File f = SD.open(path, FILE_WRITE);
    if (!f) return -1;
    uint8_t v = (uint8_t)idx;
    size_t w = f.write(&v, 1);
    f.close();
    return (w == 1) ? 0 : -1;
}
