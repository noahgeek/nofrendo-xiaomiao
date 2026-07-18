/*
 * Buzzer part start rewrite from: https://github.com/moononournation/esp_8_bit.git
 */
#include <freertos/FreeRTOS.h>
#include <freertos/timers.h>
#include <freertos/task.h>
#include <freertos/queue.h>

#include <driver/i2s.h>
#include <soc/ledc_struct.h>
#include <esp32-hal-timer.h>

#include "src/nes/nes.h"

#include "hw_config.h"

#if defined(HW_AUDIO)

#define DEFAULT_FRAGSIZE 64
static void (*audio_callback)(void *buffer, int length) = NULL;
QueueHandle_t queue;
static int16_t *audio_frame;

int osd_init_sound()
{
	audio_frame = NOFRENDO_MALLOC(4 * DEFAULT_FRAGSIZE);

	i2s_config_t cfg = {
#if defined(HW_AUDIO_EXTDAC)
		.mode = I2S_MODE_MASTER | I2S_MODE_TX,
#else  /* !defined(HW_AUDIO_EXTDAC) */
		.mode = I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_DAC_BUILT_IN,
#endif /* !defined(HW_AUDIO_EXTDAC) */
		.sample_rate = HW_AUDIO_SAMPLERATE,
		.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
		.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT,
#if defined(HW_AUDIO_EXTDAC)
		.communication_format = I2S_COMM_FORMAT_I2S | I2S_COMM_FORMAT_I2S_MSB,
#else  /* !defined(HW_AUDIO_EXTDAC) */
		.communication_format = I2S_COMM_FORMAT_PCM | I2S_COMM_FORMAT_I2S_MSB,
#endif /* !defined(HW_AUDIO_EXTDAC) */
		.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1,
		.dma_buf_count = 7,
		.dma_buf_len = 256,
		.use_apll = false,
	};
	i2s_driver_install(I2S_NUM_0, &cfg, 2, &queue);
#if defined(HW_AUDIO_EXTDAC)
	i2s_pin_config_t pins = {
		.bck_io_num = HW_AUDIO_EXTDAC_BCLK,
		.ws_io_num = HW_AUDIO_EXTDAC_WCLK,
		.data_out_num = HW_AUDIO_EXTDAC_DOUT,
		.data_in_num = I2S_PIN_NO_CHANGE,
	};
	i2s_set_pin(I2S_NUM_0, &pins);
#else  /* !defined(HW_AUDIO_EXTDAC) */
	i2s_set_pin(I2S_NUM_0, NULL);
	i2s_set_dac_mode(I2S_DAC_CHANNEL_BOTH_EN);
#endif /* !defined(HW_AUDIO_EXTDAC) */
	i2s_zero_dma_buffer(I2S_NUM_0);

	audio_callback = NULL;

	return 0;
}

void osd_stopsound()
{
	audio_callback = NULL;
}

void do_audio_frame()
{
	int left = HW_AUDIO_SAMPLERATE / NES_REFRESH_RATE;
	while (left)
	{
		int n = DEFAULT_FRAGSIZE;
		if (n > left)
			n = left;
		audio_callback(audio_frame, n); //get more data

		//16 bit mono -> 32-bit (16 bit r+l)
		int16_t *mono_ptr = audio_frame + n;
		int16_t *stereo_ptr = audio_frame + n + n;
		int i = n;
		while (i--)
		{
#if defined(HW_AUDIO_EXTDAC)
			int16_t a = (*(--mono_ptr) >> 2);
			*(--stereo_ptr) = a;
			*(--stereo_ptr) = a;
#else  /* !defined(HW_AUDIO_EXTDAC) */
			int16_t a = (*(--mono_ptr) >> 3);
			*(--stereo_ptr) = 0x8000 + a;
			*(--stereo_ptr) = 0x8000 - a;
#endif /* !defined(HW_AUDIO_EXTDAC) */
		}

		size_t i2s_bytes_write;
		i2s_write(I2S_NUM_0, (const char *)audio_frame, 4 * n, &i2s_bytes_write, portMAX_DELAY);
		left -= i2s_bytes_write / 4;
	}
}

void osd_setsound(void (*playfunc)(void *buffer, int length))
{
	//Indicates we should call playfunc() to get more data.
	audio_callback = playfunc;
}

void osd_getsoundinfo(sndinfo_t *info)
{
	info->sample_rate = HW_AUDIO_SAMPLERATE;
	info->bps = 16;
}

#elif defined(HW_AUDIO_BUZZER)

/* 蜂鸣器音量：100kHz 载波 PWM-DAC，duty = 128 + s*GAIN（限幅 0..255）。
 * signed 样本居中到 50% 占空比(无直流偏置)；GAIN 放大摆幅=响度。
 * 此方案【保留音高=正常音乐】，但 100kHz 偏离无源蜂鸣器 ~2kHz 谐振点→偏小声(物理限制)。
 * GAIN=16 默认(有音高、小声、正常)；再大只是更早削波成满摆幅方波，蜂鸣器响应的是音频基频
 * (偏离谐振)→响度仍由谐振决定，增益到顶也难更响(实测 16/48/100 听感无差)。
 * 若想更响且不计音高→2kHz 谐振载波方案(LEDC 载波=2000Hz + |样本| 包络调制)。 */
#ifndef HW_AUDIO_BUZZER_GAIN
#define HW_AUDIO_BUZZER_GAIN 16   /* 100kHz PWM-DAC 居中映射增益：16=默认(有音高、小声、正常音乐) */
#endif

#define DEFAULT_FRAGSIZE (HW_AUDIO_SAMPLERATE / NES_REFRESH_RATE)
static void (*audio_callback)(void *buffer, int length) = NULL;
static int16_t *audio_frame;

hw_timer_t *buzzer_hw_timer = NULL;   /* 蜂鸣器采样硬件定时器；改名以避开 osd.c 内同名 FreeRTOS 定时器全局 */
portMUX_TYPE timerMux = portMUX_INITIALIZER_UNLOCKED;

volatile uint32_t audio_frame_idx = 0;
volatile bool g_buzzer_on = true;   /* true=声音开, false=静音 */

void IRAM_ATTR audioSampleTimer()
{
	audio_frame_idx++;
	if (audio_frame_idx >= DEFAULT_FRAGSIZE)
	{
		audio_frame_idx = 0;
	}

	if (g_buzzer_on)
	{
		int16_t s = audio_frame[audio_frame_idx];
		/* 100kHz 载波 PWM-DAC（保留音高，正常音乐；只是偏离蜂鸣器 ~2kHz 谐振点→偏小声）。
		 * duty = 128 + s*GAIN：signed 样本居中到 50% 占空比(无直流偏置)；GAIN 放大摆幅=响度。
		 * GAIN=16(默认) 摆幅适中→有音高、小声、正常音乐；GAIN 再大只是更早削波成满摆幅方波，
		 * 但蜂鸣器响应的是音频基频(偏离谐振)→响度仍由谐振决定，增益到顶也难更响。 */
		int32_t v = (int32_t)s * HW_AUDIO_BUZZER_GAIN;          // 样本乘法放大
		int32_t duty = 128 + (v >> 8);                          // 居中到 50% 占空比
		if (duty > 255) duty = 255;
		else if (duty < 0) duty = 0;
		LEDC.channel_group[0].channel[2].duty.duty = (uint32_t)duty;
		LEDC.channel_group[0].channel[2].conf0.sig_out_en = 1; // This is the output enable control bit for channel
		LEDC.channel_group[0].channel[2].conf1.duty_start = 1; // When duty_num duty_cycle and duty_scale has been configured. these register won't take effect until set duty_start. this bit is automatically cleared by hardware
		LEDC.channel_group[0].channel[2].conf0.clk_en = 1;
	}
	else
	{
		LEDC.channel_group[0].channel[2].duty.duty = 0;   /* 静音 */
	}
}

/* 掌机声音开关（由组合键调用） */
void handheld_sound_toggle()
{
	g_buzzer_on = !g_buzzer_on;
	if (!g_buzzer_on) ledcWrite(2, 0);
}

void handheld_sound_set(uint8_t on)
{
	g_buzzer_on = on ? true : false;
	if (!g_buzzer_on) ledcWrite(2, 0);
}

uint8_t handheld_sound_is_on()
{
	return g_buzzer_on ? 1 : 0;
}

int osd_init_sound()
{
	audio_frame = NOFRENDO_MALLOC(4 * DEFAULT_FRAGSIZE);

	ledcSetup(2, 100000, 8);   // 100kHz 载波 / 8bit 占空比（保留音高，PWM-DAC 模式）
	ledcAttachPin(HW_AUDIO_BUZZER_PIN, 2);
	ledcWrite(2, 0);

	/* ===== 开机蜂鸣器最大音量测试音（音量参考基准）=====
	 * 用 ledcWriteTone 直接输出 50% 占空比方波 = 蜂鸣器物理上能发出的最响声。
	 * 用户可用它和游戏声对比：若测试音很响而游戏声小 → 说明 APU 样本幅度太小(需加大 GAIN)；
	 * 若测试音也小 → 说明是硬件/驱动上限，软件无法再增强。哔两声(高→低)便于辨识。 */
	ledcWriteTone(2, 2000);   // 2kHz 满摆幅方波
	delay(200);
	ledcWriteTone(2, 1000);   // 1kHz 满摆幅方波
	delay(200);
	ledcWrite(2, 0);
	/* 恢复游戏音频的 100kHz PWM-DAC 模式（ledcWriteTone 改过频率，重设回 100kHz/8bit）*/
	ledcSetup(2, 100000, 8);
	ledcAttachPin(HW_AUDIO_BUZZER_PIN, 2);
	ledcWrite(2, 0);

	// Use 1st timer of 4 (counted from zero).
	// Set 80 divider for prescaler (see ESP32 Technical Reference Manual for more
	// info).
	buzzer_hw_timer = timerBegin(0, 80, true);

	// Attach audioSampleTimer function to our timer.
	timerAttachInterrupt(buzzer_hw_timer, &audioSampleTimer, true);

	// Set alarm to call audioSampleTimer function every second (value in microseconds).
	// Repeat the alarm (third parameter)
	timerAlarmWrite(buzzer_hw_timer, 1000000 / HW_AUDIO_SAMPLERATE, true);

	// Start an alarm
	timerAlarmEnable(buzzer_hw_timer);

	return 0;
}

void osd_stopsound()
{
	audio_callback = NULL;
}

void do_audio_frame()
{
	/* 加判空：displayTask 可能在 osd_setsound 设置回调前调用本函数，
	   此时 audio_callback 为 NULL，直接调用会崩溃（蜂鸣器分支特有） */
	if (audio_callback) audio_callback(audio_frame, DEFAULT_FRAGSIZE); //get more data
}

void osd_setsound(void (*playfunc)(void *buffer, int length))
{
	//Indicates we should call playfunc() to get more data.
	audio_callback = playfunc;
}

void osd_getsoundinfo(sndinfo_t *info)
{
	info->sample_rate = HW_AUDIO_SAMPLERATE;
	info->bps = 16;
}

#else /* !defined(HW_AUDIO) */

int osd_init_sound()
{
	return 0;
}

void osd_stopsound()
{
}

void do_audio_frame()
{
}

void osd_setsound(void (*playfunc)(void *buffer, int length))
{
}

void osd_getsoundinfo(sndinfo_t *info)
{
	// dummy value
	info->sample_rate = 22050;
	info->bps = 16;
}

#endif /* !defined(HW_AUDIO) */
