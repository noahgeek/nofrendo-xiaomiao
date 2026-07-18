/*
** Nofrendo (c) 1998-2000 Matthew Conte (matt@conte.com)
**
** This program is free software; you can redistribute it and/or
** modify it under the terms of version 2 of the GNU Library General 
** Public License as published by the Free Software Foundation.
**
** nesstate.c
**
** state saving/loading
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../noftypes.h"
#include "nesstate.h"
#include "../gui.h"
#include "nes.h"
#include "../log.h"
#include "../osd.h"
#include "../libsnss/libsnss.h"
#include "../cpu/nes6502.h"
#include "../../sd_state.h"   // C 可调用的 SD 卡存档封装（优先存储后端）

#ifdef ESP_PLATFORM
#include "esp_partition.h"
#include "esp_heap_caps.h"
#define STATE_PART_LABEL "coredump"
#define STATE_SLOT_SIZE  (32 * 1024)   /* 每个槽位 32KB（coredump 分区 64KB 容纳 2 个槽位） */
#define STATE_MAGIC      "NES2"
/* ESP32 ROM 直接写 UART0，调试必现 */
extern int ets_printf(const char *fmt, ...);
#endif

#define FIRST_STATE_SLOT 0
#define LAST_STATE_SLOT 9

static int state_slot = FIRST_STATE_SLOT;

/* Set the state-save slot to use (0 - 9) */
void state_setslot(int slot)
{
   /* Don't send a message if we're already at that slot */
   if (state_slot != slot && slot >= FIRST_STATE_SLOT && slot <= LAST_STATE_SLOT)
   {
      state_slot = slot;
      gui_sendmsg(GUI_WHITE, "State slot set to %d", slot);
   }
}

static int save_baseblock(nes_t *state, SNSS_FILE *snssFile)
{
   int i;

   ASSERT(state);

   nes6502_getcontext(state->cpu);
   ppu_getcontext(state->ppu);

   snssFile->baseBlock.regA = state->cpu->a_reg;
   snssFile->baseBlock.regX = state->cpu->x_reg;
   snssFile->baseBlock.regY = state->cpu->y_reg;
   snssFile->baseBlock.regFlags = state->cpu->p_reg;
   snssFile->baseBlock.regStack = state->cpu->s_reg;
   snssFile->baseBlock.regPc = state->cpu->pc_reg;

   snssFile->baseBlock.reg2000 = state->ppu->ctrl0;
   snssFile->baseBlock.reg2001 = state->ppu->ctrl1;

   memcpy(snssFile->baseBlock.cpuRam, state->cpu->mem_page[0], 0x800);
   memcpy(snssFile->baseBlock.spriteRam, state->ppu->oam, 0x100);
   memcpy(snssFile->baseBlock.ppuRam, state->ppu->nametab, 0x1000);

   /* Mask off priority color bits */
   for (i = 0; i < 32; i++)
      snssFile->baseBlock.palette[i] = state->ppu->palette[i] & 0x3F;

   snssFile->baseBlock.mirrorState[0] = (state->ppu->page[8] + 0x2000 - state->ppu->nametab) / 0x400;
   snssFile->baseBlock.mirrorState[1] = (state->ppu->page[9] + 0x2400 - state->ppu->nametab) / 0x400;
   snssFile->baseBlock.mirrorState[2] = (state->ppu->page[10] + 0x2800 - state->ppu->nametab) / 0x400;
   snssFile->baseBlock.mirrorState[3] = (state->ppu->page[11] + 0x2C00 - state->ppu->nametab) / 0x400;

   snssFile->baseBlock.vramAddress = state->ppu->vaddr;
   snssFile->baseBlock.spriteRamAddress = state->ppu->oam_addr;
   snssFile->baseBlock.tileXOffset = state->ppu->tile_xofs;

   return 0;
}

static int save_vramblock(nes_t *state, SNSS_FILE *snssFile)
{
   ASSERT(state);

   if (NULL == state->rominfo->vram)
      return -1;

   if (state->rominfo->vram_banks > 2)
      return -1;

   snssFile->vramBlock.vramSize = VRAM_8K * state->rominfo->vram_banks;
   memcpy(snssFile->vramBlock.vram, state->rominfo->vram, snssFile->vramBlock.vramSize);
   return 0;
}

static int save_sramblock(nes_t *state, SNSS_FILE *snssFile)
{
   int i;
   bool written = false;
   int sram_length;

   ASSERT(state);

   sram_length = state->rominfo->sram_banks * SRAM_1K;

   for (i = 0; i < sram_length; i++)
   {
      if (state->rominfo->sram[i])
      {
         written = true;
         break;
      }
   }

   if (false == written) return -1;
   if (state->rominfo->sram_banks > 8) return -1;

   snssFile->sramBlock.sramSize = SRAM_1K * state->rominfo->sram_banks;
   snssFile->sramBlock.sramEnabled = true;
   memcpy(snssFile->sramBlock.sram, state->rominfo->sram, snssFile->sramBlock.sramSize);

   return 0;
}

static int save_soundblock(nes_t *state, SNSS_FILE *snssFile)
{
   ASSERT(state);

   apu_getcontext(state->apu);

   snssFile->soundBlock.soundRegisters[0x00] = state->apu->rectangle[0].regs[0];
   snssFile->soundBlock.soundRegisters[0x01] = state->apu->rectangle[0].regs[1];
   snssFile->soundBlock.soundRegisters[0x02] = state->apu->rectangle[0].regs[2];
   snssFile->soundBlock.soundRegisters[0x03] = state->apu->rectangle[0].regs[3];
   snssFile->soundBlock.soundRegisters[0x04] = state->apu->rectangle[1].regs[0];
   snssFile->soundBlock.soundRegisters[0x05] = state->apu->rectangle[1].regs[1];
   snssFile->soundBlock.soundRegisters[0x06] = state->apu->rectangle[1].regs[2];
   snssFile->soundBlock.soundRegisters[0x07] = state->apu->rectangle[1].regs[3];
   snssFile->soundBlock.soundRegisters[0x08] = state->apu->triangle.regs[0];
   snssFile->soundBlock.soundRegisters[0x0A] = state->apu->triangle.regs[1];
   snssFile->soundBlock.soundRegisters[0x0B] = state->apu->triangle.regs[2];
   snssFile->soundBlock.soundRegisters[0X0C] = state->apu->noise.regs[0];
   snssFile->soundBlock.soundRegisters[0X0E] = state->apu->noise.regs[1];
   snssFile->soundBlock.soundRegisters[0x0F] = state->apu->noise.regs[2];
   snssFile->soundBlock.soundRegisters[0x10] = state->apu->dmc.regs[0];
   snssFile->soundBlock.soundRegisters[0x11] = state->apu->dmc.regs[1];
   snssFile->soundBlock.soundRegisters[0x12] = state->apu->dmc.regs[2];
   snssFile->soundBlock.soundRegisters[0x13] = state->apu->dmc.regs[3];
   snssFile->soundBlock.soundRegisters[0x15] = state->apu->enable_reg;

   return 0;
}

static int save_mapperblock(nes_t *state, SNSS_FILE *snssFile)
{
   int i;
   ASSERT(state);

   mmc_getcontext(state->mmc);

   if (0 == state->mmc->intf->number) return -1;

   nes6502_getcontext(state->cpu);

   for (i = 0; i < 4; i++)
      snssFile->mapperBlock.prgPages[i] = (state->cpu->mem_page[(i + 4) * 2] - state->rominfo->rom) >> 13;

   if (state->rominfo->vrom_banks)
   {
      for (i = 0; i < 8; i++)
         snssFile->mapperBlock.chrPages[i] = (ppu_getpage(i) - state->rominfo->vrom + (i * 0x400)) >> 10;
   }
   else
   {
      for (i = 0; i < 8; i++)
         snssFile->mapperBlock.chrPages[i] = i;
   }

   if (state->mmc->intf->get_state)
      state->mmc->intf->get_state(&snssFile->mapperBlock);

   return 0;
}

static void load_baseblock(nes_t *state, SNSS_FILE *snssFile)
{
   int i;

   ASSERT(state);

   nes6502_getcontext(state->cpu);
   ppu_getcontext(state->ppu);

   state->cpu->a_reg = snssFile->baseBlock.regA;
   state->cpu->x_reg = snssFile->baseBlock.regX;
   state->cpu->y_reg = snssFile->baseBlock.regY;
   state->cpu->p_reg = snssFile->baseBlock.regFlags;
   state->cpu->s_reg = snssFile->baseBlock.regStack;
   state->cpu->pc_reg = snssFile->baseBlock.regPc;

   state->ppu->ctrl0 = snssFile->baseBlock.reg2000;
   state->ppu->ctrl1 = snssFile->baseBlock.reg2001;

   memcpy(state->cpu->mem_page[0], snssFile->baseBlock.cpuRam, 0x800);
   memcpy(state->ppu->oam, snssFile->baseBlock.spriteRam, 0x100);
   memcpy(state->ppu->nametab, snssFile->baseBlock.ppuRam, 0x1000);
   memcpy(state->ppu->palette, snssFile->baseBlock.palette, 0x20);

   for (i = 0; i < 8; i++)
      state->ppu->palette[i << 2] = state->ppu->palette[0] | 0x80;

   for (i = 0; i < 4; i++)
   {
      state->ppu->page[i + 8] = state->ppu->page[i + 12] =
          state->ppu->nametab + (snssFile->baseBlock.mirrorState[i] * 0x400) - (0x2000 + (i * 0x400));
   }

   state->ppu->vaddr = snssFile->baseBlock.vramAddress;
   state->ppu->oam_addr = snssFile->baseBlock.spriteRamAddress;
   state->ppu->tile_xofs = snssFile->baseBlock.tileXOffset;

   state->ppu->flipflop = 0;
   state->ppu->strikeflag = false;

   nes6502_setcontext(state->cpu);
   ppu_setcontext(state->ppu);

   ppu_write(PPU_CTRL0, state->ppu->ctrl0);
   ppu_write(PPU_CTRL1, state->ppu->ctrl1);
   ppu_write(PPU_VADDR, (uint8)(state->ppu->vaddr >> 8));
   ppu_write(PPU_VADDR, (uint8)(state->ppu->vaddr & 0xFF));
}

static void load_vramblock(nes_t *state, SNSS_FILE *snssFile)
{
   ASSERT(state);
   if (state->rominfo->vram && snssFile->vramBlock.vramSize <= VRAM_8K)
      memcpy(state->rominfo->vram, snssFile->vramBlock.vram, snssFile->vramBlock.vramSize);
}

static void load_sramblock(nes_t *state, SNSS_FILE *snssFile)
{
   ASSERT(state);
   if (state->rominfo->sram && snssFile->sramBlock.sramSize <= SRAM_8K)
      memcpy(state->rominfo->sram, snssFile->sramBlock.sram, snssFile->sramBlock.sramSize);
}

static void load_soundblock(nes_t *state, SNSS_FILE *snssFile)
{
   int i;
   ASSERT(state);
   for (i = 0; i < 0x15; i++)
   {
      if (i != 0x13)
         apu_write(0x4000 + i, snssFile->soundBlock.soundRegisters[i]);
   }
}

static void load_mapperblock(nes_t *state, SNSS_FILE *snssFile)
{
   int i;

   ASSERT(state);

   mmc_getcontext(state->mmc);

   for (i = 0; i < 4; i++)
      mmc_bankrom(8, 0x8000 + (i * 0x2000), snssFile->mapperBlock.prgPages[i]);

   if (state->rominfo->vrom_banks)
   {
      for (i = 0; i < 8; i++)
         mmc_bankvrom(1, i * 0x400, snssFile->mapperBlock.chrPages[i]);
   }
   else if (state->rominfo->vram)
   {
      for (i = 0; i < 8; i++)
         ppu_setpage(1, i, state->rominfo->vram);
   }

   if (state->mmc->intf->set_state)
      state->mmc->intf->set_state(&snssFile->mapperBlock);

   mmc_setcontext(state->mmc);
}

#ifdef ESP_PLATFORM
/* ===== ESP32 partition-based save/load =====
 * 直接把 SNSS 子结构体（不含 fp）作为一个紧凑二进制 blob 存进 coredump 分区。
 * 布局：
 *   [magic:4] [flags:4] [baseBlock] [vramBlock] [sramBlock] [mapperBlock] [soundBlock]
 * flags bit0: vramBlock 有效；bit1: sramBlock 有效；bit2: mapperBlock 有效
 * 大小：约 0x1931 + 0x4002 + 0x2003 + 0x98 + 0x16 = ~24KB，能装进 32KB 槽位。
 */

typedef struct {
   char magic[4];
   uint32_t flags;
   char rom_name[32];  /* 存档时的 ROM 文件名，读档时校验防止跨 ROM 混档 */
   SnssBaseBlock   baseBlock;
   SnssVramBlock   vramBlock;
   SnssSramBlock   sramBlock;
   SnssMapperBlock mapperBlock;
   SnssSoundBlock  soundBlock;
} state_blob_t;

#define STATE_FLAG_VRAM   0x1
#define STATE_FLAG_SRAM   0x2
#define STATE_FLAG_MAPPER 0x4

/* ===== 内存中转 blob =====
 * TFT 与 SD 卡共享 SPI2 总线，不能在 NES 定时器回调内操作 SD 卡。
 * state_save/state_load 只在回调内同步操作 g_blob（极快，纯内存拷贝），
 * SD 卡读写由 state_sd_task() 在独立任务中异步完成。
 * g_blob 必须在内部 RAM：SD 库 SPI DMA 直接从内存读取，
 * 若在 PSRAM 上 DMA 会绕过 cache 读到旧数据/触发总线错误。 */
static state_blob_t *g_blob = NULL;
static volatile bool g_save_pending = false;  /* 存档待写 SD */
static volatile int  g_save_slot = 0;         /* 待写入的槽位 */
static volatile bool g_load_pending = false;  /* 读档待读 SD */
static volatile int  g_load_slot = 0;         /* 待读取的槽位 */
static volatile bool g_load_ready   = false;  /* 读档数据已就绪 */

int state_init_memory(void)
{
   if (g_blob) return 0;
   g_blob = (state_blob_t *)heap_caps_malloc(sizeof(state_blob_t),
                                              MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
   if (!g_blob) g_blob = (state_blob_t *)heap_caps_malloc(sizeof(state_blob_t),
                                                           MALLOC_CAP_8BIT);
   return g_blob ? 0 : -1;
}
#endif /* ESP_PLATFORM */

/* 从 state_blob_t 恢复 NES 各部件上下文 */
static int restore_from_blob(nes_t *machine, state_blob_t *blob)
{
   SNSS_FILE *sf = (SNSS_FILE *)heap_caps_malloc(sizeof(SNSS_FILE),
                                                 MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
   if (!sf) sf = (SNSS_FILE *)heap_caps_malloc(sizeof(SNSS_FILE),
                                               MALLOC_CAP_8BIT);
   if (!sf) {
      gui_sendmsg(GUI_RED, "Load failed: no memory (sf)");
      return -1;
   }
   memset(sf, 0, sizeof(*sf));
   memcpy(&sf->baseBlock,   &blob->baseBlock,   sizeof(SnssBaseBlock));
   memcpy(&sf->vramBlock,   &blob->vramBlock,   sizeof(SnssVramBlock));
   memcpy(&sf->sramBlock,   &blob->sramBlock,   sizeof(SnssSramBlock));
   memcpy(&sf->mapperBlock, &blob->mapperBlock, sizeof(SnssMapperBlock));
   memcpy(&sf->soundBlock,  &blob->soundBlock,  sizeof(SnssSoundBlock));

   load_baseblock(machine, sf);

   if (blob->flags & STATE_FLAG_VRAM)
      load_vramblock(machine, sf);
   if (blob->flags & STATE_FLAG_SRAM)
      load_sramblock(machine, sf);
   if (blob->flags & STATE_FLAG_MAPPER)
      load_mapperblock(machine, sf);

   load_soundblock(machine, sf);

   heap_caps_free(sf);
   return 0;
}

/* state_save：在 NES 定时器回调内调用（状态稳定），把 NES 状态快照到内存 blob。
 * SD 卡写入由 state_sd_task() 异步完成。slot: 0=槽位1, 1=槽位2 */
int state_save(int slot)
{
   nes_t *machine;
   machine = nes_getcontextptr();
   ASSERT(machine);

#ifdef ESP_PLATFORM
   ets_printf("[st] save slot=%d enter\n", slot);
   if (g_save_pending) {
      ets_printf("[st] save busy\n");
      gui_sendmsg(GUI_YELLOW, "Save busy, try later");
      return -1;
   }
   if (!g_blob) {
      ets_printf("[st] save: blob NULL\n");
      gui_sendmsg(GUI_RED, "Save: blob not init");
      return -1;
   }

   /* 同步：把 NES 状态快照到内存 blob（纯内存操作，不碰 SD 卡/SPI） */
   memset(g_blob, 0, sizeof(*g_blob));
   memcpy(g_blob->magic, STATE_MAGIC, 4);

   if (machine->rominfo && machine->rominfo->filename) {
      const char *fn = machine->rominfo->filename;
      const char *base = strrchr(fn, '/');
      if (!base) base = strrchr(fn, '\\');
      base = base ? base + 1 : fn;
      strncpy(g_blob->rom_name, base, sizeof(g_blob->rom_name) - 1);
   }

   SNSS_FILE *sf = (SNSS_FILE *)heap_caps_malloc(sizeof(SNSS_FILE),
                                                 MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
   if (!sf) sf = (SNSS_FILE *)heap_caps_malloc(sizeof(SNSS_FILE),
                                               MALLOC_CAP_8BIT);
   if (!sf) {
      gui_sendmsg(GUI_RED, "Save failed: no memory (sf)");
      return -1;
   }
   memset(sf, 0, sizeof(*sf));

   if (save_baseblock(machine, sf) == 0)
      memcpy(&g_blob->baseBlock, &sf->baseBlock, sizeof(SnssBaseBlock));
   if (save_vramblock(machine, sf) == 0) {
      memcpy(&g_blob->vramBlock, &sf->vramBlock, sizeof(SnssVramBlock));
      g_blob->flags |= STATE_FLAG_VRAM;
   }
   if (save_sramblock(machine, sf) == 0) {
      memcpy(&g_blob->sramBlock, &sf->sramBlock, sizeof(SnssSramBlock));
      g_blob->flags |= STATE_FLAG_SRAM;
   }
   if (save_soundblock(machine, sf) == 0)
      memcpy(&g_blob->soundBlock, &sf->soundBlock, sizeof(SnssSoundBlock));
   if (save_mapperblock(machine, sf) == 0) {
      memcpy(&g_blob->mapperBlock, &sf->mapperBlock, sizeof(SnssMapperBlock));
      g_blob->flags |= STATE_FLAG_MAPPER;
   }

   heap_caps_free(sf);

   /* 标记待写入 SD 卡，由 state_sd_task() 异步完成 */
   g_save_slot = slot;
   g_save_pending = true;
   ets_printf("[st] save slot=%d snapshot ok, pending SD\n", slot);
   gui_sendmsg(GUI_GREEN, "State saved slot %d (mem)", slot + 1);
   nofrendo_log_printf("SAVE slot%d: snapshot to memory blob, pending SD write\n", slot);
   return 0;
#else
   return -1;
#endif
}

/* state_load：在 NES 定时器回调内调用，从内存 g_blob 恢复 NES 状态。
 * g_blob 必须已由 state_sd_task() 异步读取就绪。 */
int state_load(int slot)
{
   nes_t *machine;
   machine = nes_getcontextptr();
   ASSERT(machine);

#ifdef ESP_PLATFORM
   ets_printf("[st] load slot=%d enter ready=%d\n", slot, g_load_ready ? 1 : 0);
   if (!g_load_ready || !g_blob) {
      ets_printf("[st] load not ready\n");
      gui_sendmsg(GUI_YELLOW, "Load not ready");
      return -1;
   }

   /* 校验 ROM 文件名防止跨 ROM 混档 */
   int ret = -1;
   if (machine->rominfo && machine->rominfo->filename) {
      const char *fn = machine->rominfo->filename;
      const char *base = strrchr(fn, '/');
      if (!base) base = strrchr(fn, '\\');
      base = base ? base + 1 : fn;
      if (strncmp(g_blob->rom_name, base, sizeof(g_blob->rom_name)) != 0) {
         gui_sendmsg(GUI_RED, "Load: ROM mismatch");
         g_load_ready = false;
         return -1;
      }
   }

   ret = restore_from_blob(machine, g_blob);
   g_load_ready = false;

   if (ret == 0) {
      ets_printf("[st] load slot=%d restore ok\n", slot);
      gui_sendmsg(GUI_GREEN, "State loaded slot %d", slot + 1);
   } else {
      ets_printf("[st] load slot=%d restore FAIL\n", slot);
      gui_sendmsg(GUI_RED, "Load failed slot %d", slot + 1);
   }
   return ret;
#else
   return -1;
#endif
}

/* ===== 异步 SD 卡读写（由外部 sdTask 调用）===== */
/* 调用前必须暂停 NES 定时器，确保 SPI2 空闲 */

void state_request_load(int slot)
{
   ets_printf("[st] request_load slot=%d\n", slot);
   g_load_slot = slot;
   g_load_pending = true;
}

int state_is_load_ready(void)
{
   return g_load_ready ? 1 : 0;
}

int state_has_pending(void)
{
   return (g_save_pending || g_load_pending) ? 1 : 0;
}

void state_sd_task(void)
{
   nes_t *machine = nes_getcontextptr();

   /* 存档：把内存 blob 写入 SD 卡 */
   if (g_save_pending && g_blob) {
      if (sd_state_is_mounted() && machine) {
         const char *romfn = (machine->rominfo && machine->rominfo->filename) ?
                              machine->rominfo->filename : "unknown";
         ets_printf("[st] SD write slot=%d size=%d rom=%s\n",
                    g_save_slot, (int)sizeof(*g_blob), romfn);
         int r = sd_state_write((const uint8_t *)g_blob, sizeof(*g_blob), romfn, g_save_slot);
         ets_printf("[st] SD write slot=%d r=%d\n", g_save_slot, r);
         nofrendo_log_printf("SAVE SD slot%d: %s (%d bytes)\n",
                     g_save_slot, r == 0 ? "OK" : "FAIL", (int)sizeof(*g_blob));
      } else {
         ets_printf("[st] SD write skip: mounted=%d machine=%p\n",
                    sd_state_is_mounted() ? 1 : 0, machine);
      }
      g_save_pending = false;
   }

   /* 读档：从 SD 卡读取到内存 blob */
   if (g_load_pending && g_blob) {
      if (sd_state_is_mounted() && machine) {
         const char *romfn = (machine->rominfo && machine->rominfo->filename) ?
                              machine->rominfo->filename : "unknown";
         ets_printf("[st] SD read slot=%d size=%d rom=%s\n",
                    g_load_slot, (int)sizeof(*g_blob), romfn);
         int r = sd_state_read((uint8_t *)g_blob, sizeof(*g_blob), romfn, g_load_slot);
         ets_printf("[st] SD read slot=%d r=%d\n", g_load_slot, r);
         if (r == 0 && memcmp(g_blob->magic, STATE_MAGIC, 4) == 0) {
            g_load_ready = true;
            ets_printf("[st] SD read slot=%d magic ok, ready\n", g_load_slot);
            nofrendo_log_printf("LOAD SD slot%d: OK (%d bytes)\n",
                        g_load_slot, (int)sizeof(*g_blob));
         } else {
            ets_printf("[st] SD read slot=%d FAIL (magic=%c%c%c%c)\n", g_load_slot,
                       g_blob->magic[0], g_blob->magic[1], g_blob->magic[2], g_blob->magic[3]);
            nofrendo_log_printf("LOAD SD slot%d: read failed or magic mismatch\n", g_load_slot);
            gui_sendmsg(GUI_RED, "Load slot%d: no save", g_load_slot + 1);
         }
      } else {
         ets_printf("[st] SD read skip: mounted=%d machine=%p\n",
                    sd_state_is_mounted() ? 1 : 0, machine);
      }
      g_load_pending = false;
   }
}

/* 获取指定槽位存档的修改时间（菜单显示用），不存在返回 0。
 * 调用前必须暂停 NES 定时器（SPI2 空闲）。 */
unsigned long state_get_slot_time(int slot)
{
   nes_t *machine = nes_getcontextptr();
   if (!machine || !machine->rominfo || !machine->rominfo->filename) {
      ets_printf("[st] get_slot_time slot=%d: no rom\n", slot);
      return 0;
   }
   unsigned long t = (unsigned long)sd_state_get_time(machine->rominfo->filename, slot);
   ets_printf("[st] get_slot_time slot=%d t=%u\n", slot, (unsigned)t);
   return t;
}
