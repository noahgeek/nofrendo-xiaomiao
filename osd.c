/* start rewrite from: https://github.com/espressif/esp32-nesemu.git */
#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/timers.h>
#include <freertos/task.h>
#include <freertos/queue.h>

#include <esp_heap_caps.h>

#include "src/noftypes.h"

#include "src/event.h"
#include "src/gui.h"
#include "src/log.h"
#include "src/nes/nes.h"
#include "src/nes/nes_pal.h"
#include "src/nes/nesinput.h"
#include "src/nofconfig.h"
#include "src/osd.h"

#include "hw_config.h"

/* ESP32 ROM 直接写 UART0，不经过 printf 重定向，调试必现 */
extern int ets_printf(const char *fmt, ...);

TimerHandle_t nes_timer;   /* nofrendo 节拍定时器（FreeRTOS 软件定时器）；改名以避开 sound.c 内的同名 hw_timer_t 全局 */

/* 模拟器主循环挂起标志。
 * 旧版 nofrendo_pause_timer 只 xTimerStop 停止 nofrendo_ticks 递增，
 * 但 nes_emulate() 主循环仍在 core 1 跑，可能在 frames_to_render > 0
 * 或 autoframeskip=false 时继续 nes_renderframe → vid_flush → displayTask 用 SPI2。
 * 与 sdTask 操作 SD 卡（同一 SPI2 总线）冲突 → 崩溃重启。
 * 解决：sdTask 进入临界区前把此位置 true，nes_emulate 循环开头检测到就 vTaskDelay
 *      不渲染帧、不发帧到 vidQueue，displayTask 自然阻塞 → SPI2 空闲。 */
volatile bool g_emulation_suspended = false;

/* 暂停 NES 定时器并挂起 nes_emulate 主循环。
 * 调用者随后应 vTaskDelay 一小段（>=30ms）让 nes_emulate 进入挂起分支，
 * 确保 displayTask 已阻塞、SPI2 总线空闲后再操作 SPI2 设备（SD/gfx）。 */
void nofrendo_pause_timer() {
	ets_printf("[osd] pause_timer\n");
	g_emulation_suspended = true;   /* 先置位让 nes_emulate 立刻退出渲染 */
	if (nes_timer) {
		/* 同步等待定时器服务任务处理 stop 命令，避免残留 tick 唤醒渲染 */
		BaseType_t ok = xTimerStop(nes_timer, pdMS_TO_TICKS(100));
		ets_printf("[osd] pause_timer: xTimerStop=%d\n", (int)ok);
	}
}

void nofrendo_resume_timer() {
	ets_printf("[osd] resume_timer\n");
	g_emulation_suspended = false;
	if (nes_timer) {
		BaseType_t ok = xTimerStart(nes_timer, pdMS_TO_TICKS(100));
		ets_printf("[osd] resume_timer: xTimerStart=%d\n", (int)ok);
	}
}

/* memory allocation */
extern void *mem_alloc(int size, bool prefer_fast_memory)
{
	void *ptr;
	if (prefer_fast_memory)
	{
		ptr = heap_caps_malloc(size, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
	}
	else
	{
		ptr = heap_caps_malloc(size, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
	}
	if (!ptr)
	{
		nofrendo_log_printf("mem_alloc FAILED: size=%d, free_heap=%d\n", size, esp_get_free_heap_size());
	}
	return ptr;
}

/* sound */
extern int osd_init_sound();
extern void osd_stopsound();
extern void do_audio_frame();
extern void osd_getsoundinfo(sndinfo_t *info);

/* display */
extern void display_init();
extern void display_write_frame(const uint8_t *data[]);
extern void display_clear();

//This runs on core 0.
QueueHandle_t vidQueue;
static void displayTask(void *arg)
{
	bitmap_t *bmp = NULL;
	while (1)
	{
		// xQueueReceive(vidQueue, &bmp, portMAX_DELAY); //skip one frame to drop to 30
		xQueueReceive(vidQueue, &bmp, portMAX_DELAY);
		display_write_frame((const uint8_t **)bmp->line);
	}
}

/* get info */
/* 帧缓冲：用堆动态分配真实 40960 字节（NES 160x128*2），避免原 char fb[1]
   每帧越界写 40KB 腐蚀堆元数据、导致存档 malloc 崩溃。指针在 osd_init 分配。 */
static uint8 *fb = NULL;
bitmap_t *myBitmap;

/* initialise video */
static int init(int width, int height)
{
	return 0;
}

static void shutdown(void)
{
}

/* set a video mode */
static int set_mode(int width, int height)
{
	return 0;
}

/* copy nes palette over to hardware */
uint16 myPalette[256];
static void set_palette(rgb_t *pal)
{
	uint16 c;

	int i;

	for (i = 0; i < 256; i++)
	{
		c = (pal[i].b >> 3) + ((pal[i].g >> 2) << 5) + ((pal[i].r >> 3) << 11);
		//myPalette[i]=(c>>8)|((c&0xff)<<8);
		myPalette[i] = c;
	}
}

/* clear all frames to a particular color */
static void clear(uint8 color)
{
	// SDL_FillRect(mySurface, 0, color);
	display_clear();
}

/* acquire the directbuffer for writing */
static bitmap_t *lock_write(void)
{
	// SDL_LockSurface(mySurface);
	myBitmap = bmp_createhw(fb, NES_SCREEN_WIDTH, NES_SCREEN_HEIGHT, NES_SCREEN_WIDTH * 2);
	return myBitmap;
}

/* release the resource */
static void free_write(int num_dirties, rect_t *dirty_rects)
{
	bmp_destroy(&myBitmap);
}

static void custom_blit(bitmap_t *bmp, int num_dirties, rect_t *dirty_rects)
{
	xQueueSend(vidQueue, &bmp, 0);
	do_audio_frame();
}

viddriver_t sdlDriver =
	{
		"Simple DirectMedia Layer", /* name */
		init,						/* init */
		shutdown,					/* shutdown */
		set_mode,					/* set_mode */
		set_palette,				/* set_palette */
		clear,						/* clear */
		lock_write,					/* lock_write */
		free_write,					/* free_write */
		custom_blit,				/* custom_blit */
		false						/* invalidate flag */
};

void osd_getvideoinfo(vidinfo_t *info)
{
	info->default_width = NES_SCREEN_WIDTH;
	info->default_height = NES_SCREEN_HEIGHT;
	info->driver = &sdlDriver;
}

/* input */
extern void controller_init();
extern uint32_t controller_read_input();

static void osd_initinput()
{
	controller_init();
}

static void osd_freeinput(void)
{
}

void osd_getinput(void)
{
	const int ev[32] = {
		event_joypad1_up, event_joypad1_down, event_joypad1_left, event_joypad1_right,
		event_joypad1_select, event_joypad1_start, event_joypad1_a, event_joypad1_b,
		event_state_save, event_state_load, 0, 0,
		0, 0, 0, 0,
		0, 0, 0, 0,
		0, 0, 0, 0,
		0, 0, 0, 0,
		0, 0, 0, 0};
	static int oldb = 0xffff;
	uint32_t b = controller_read_input();
	uint32_t chg = b ^ oldb;
	int x;
	oldb = b;
	event_t evh;
	// nofrendo_log_printf("Input: %x\n", b);
	for (x = 0; x < 16; x++)
	{
		if (chg & 1)
		{
			evh = event_get(ev[x]);
			if (evh)
				evh((b & 1) ? INP_STATE_BREAK : INP_STATE_MAKE);
		}
		chg >>= 1;
		b >>= 1;
	}
}

void osd_getmouse(int *x, int *y, int *button)
{
}

/* init / shutdown */
static int logprint(const char *string)
{
	return printf("%s", string);
}

int osd_init()
{
	nofrendo_log_chain_logfunc(logprint);

	if (osd_init_sound())
		return -1;

	display_init();
	ets_printf("DBG display_init free_int=%d\n", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));

	/* 分配真实帧缓冲（消除原 char fb[1] 每帧越界写 120KB 对堆的腐蚀）。
	   NES 原生分辨率 256x240，需 120KB 连续内存；内部 RAM 启动后碎片化无法满足，
	   优先放 PSRAM（硬件含 SPIRAM），内部 RAM 作为回退。 */
	size_t fb_size = NES_SCREEN_WIDTH * NES_SCREEN_HEIGHT * 2;
	fb = (uint8 *)heap_caps_malloc(fb_size, MALLOC_CAP_8BIT | MALLOC_CAP_SPIRAM);
	if (!fb)
		fb = (uint8 *)heap_caps_malloc(fb_size, MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL);
	ets_printf("DBG fb=%p size=%u free_int=%d free_spi=%d\n",
		fb, fb_size,
		heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
		heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
	if (!fb)
	{
		ets_printf("fb alloc failed\n");
		return -1;
	}

	vidQueue = xQueueCreate(1, sizeof(bitmap_t *));
	ets_printf("DBG vidQueue ok\n");
	// ESP32-C3 single core: larger stack, higher priority
	xTaskCreatePinnedToCore(&displayTask, "displayTask", 4096, NULL, 1, NULL, 0);
	osd_initinput();
	ets_printf("DBG osd_init done\n");
	return 0;
}

void osd_shutdown()
{
	osd_stopsound();
	osd_freeinput();
}

char configfilename[] = "na";
int osd_main(int argc, char *argv[])
{
	config.filename = configfilename;

	return main_loop(argv[0], system_autodetect);
}

//Seemingly, this will be called only once. Should call func with a freq of frequency,
int osd_installtimer(int frequency, void *func, int funcsize, void *counter, int countersize)
{
	nofrendo_log_printf("Timer install, configTICK_RATE_HZ=%d, freq=%d\n", configTICK_RATE_HZ, frequency);
	nes_timer = xTimerCreate("nes", configTICK_RATE_HZ / frequency, pdTRUE, NULL, func);
	xTimerStart(nes_timer, 0);
	return 0;
}

/* filename manipulation */
void osd_fullname(char *fullname, const char *shortname)
{
	strncpy(fullname, shortname, PATH_MAX);
}

/* This gives filenames for storage of saves */
char *osd_newextension(char *string, char *ext)
{
	// dirty: assume both extensions is 3 characters
	size_t l = strlen(string);
	string[l - 3] = ext[1];
	string[l - 2] = ext[2];
	string[l - 1] = ext[3];

	return string;
}

/* This gives filenames for storage of PCX snapshots */
int osd_makesnapname(char *filename, int len)
{
	return -1;
}
