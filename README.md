# ESP32 小喵掌机 — NES 模拟器 (Nofrendo) — SD 卡版 + WiFi 文件管理

基于 [arduino-nofrendo](https://github.com/moononournation/arduino-nofrendo) 改造，适配 学而思的ESP32 小喵掌机 **ESP32 + ST7735 160x128** 屏幕，支持 **SD 卡读取 ROM**、**SD 卡存档**、**WiFi Web 文件管理** 和 **掌机 6 键**。

## 功能一览

| 功能 | 说明 |
|------|------|
| 显示 | ST7735 160x128，NES 256x240 缩小到 160x128 全屏 |
| ROM 加载 | 从 SD 卡 `/rom/` 目录读取 `.nes` 文件，开机显示选档菜单 |
| **菜单式存档** | 弹出 2 槽位菜单（含存档时间），上下选槽位 A 确认 |
| **菜单式读档** | 弹出 2 槽位菜单，列表显示存档时间，A 确认读档 |
| WiFi 文件管理 | 选ROM菜单期间通过浏览器上传 ROM、下载存档、删除/改名文件 |
| 控制 | 串口键盘 + 掌机 6 键 |
| 音频 | 蜂鸣器 PWM 模拟（可开关） |

## 硬件接线

硬件接线来源：https://github.com/pysn2012/xueersi-xiaomiao

### TFT 屏幕 (ST7735 160x128, SPI2/HSPI)

| TFT 引脚 | ESP32 GPIO | 说明 |
|----------|-------------|------|
| VCC      | 3V3         | |
| GND      | GND         | |
| SCK      | GPIO 18     | 与 SD 卡共享 |
| SDA(MOSI)| GPIO 23     | 与 SD 卡共享 |
| CS       | GPIO 5      | |
| DC       | GPIO 4      | |
| RES      | GPIO 19     | 与 SD 卡 MISO 共享 |
| BLK      | GPIO 5      | 背光 |

### MicroSD 卡 (SPI2/HSPI)

| SD 引脚 | ESP32 GPIO | 说明 |
|---------|-------------|------|
| SCK     | GPIO 18     | 与 TFT 共享 |
| MOSI    | GPIO 23     | 与 TFT 共享 |
| MISO    | GPIO 19     | 与 TFT RES 共享 |
| CS      | GPIO 22     | |
| VCC     | 3V3         | |
| GND     | GND         | |

> TFT 与 SD 卡共用 SPI2 总线 (GPIO18/23/19)，通过各自 CS 分时复用。

### 按键（6 键）

| 按键 | GPIO | 说明 |
|------|------|------|
| 上   | GPIO 2  | |
| 下   | GPIO 13 | |
| 左   | GPIO 27 | |
| 右   | GPIO 35 | 仅输入 |
| A    | GPIO 34 | 仅输入 |
| B    | GPIO 12 | boot strap pin，需上拉 |

### 其他硬件

| 功能 | GPIO |
|------|------|
| 蜂鸣器 | GPIO 14 (PWM) |
| 光照传感器 | GPIO 36 (ADC1_CH0) |
| 热敏电阻 | GPIO 39 (ADC1_CH3) |
| I2C SCL | GPIO 15 |
| I2C SDA | GPIO 21 |

## SD 卡准备

1. 把 MicroSD 卡格式化为 **FAT32**
2. 根目录建一个 `rom` 文件夹，放入 `.nes` ROM 文件：

```
/
├── rom/
│   ├── SuperMario.nes
│   ├── Contra.nes
│   └── BattleCity.nes
└── save/          （自动创建，无需手动建）
    ├── SuperMario.sa1    （槽位1 存档，菜单式存读档生成）
    └── SuperMario.sa2    （槽位2 存档，菜单式存读档生成）
```

3. 可选：在 `rom/romlist.txt` 里指定 ROM 顺序（每行一个文件名，可省略 `.nes` 后缀）

> 没插 SD 卡 / 没有 `rom` 目录 / 目录里没有 `.nes` 文件时，固件会自动回退到 SPIFFS 分区里的 ROM（需要先用 `upload_spiffs.ps1` 烧录）。

## 编译烧录

### 依赖库

通过 Arduino IDE 库管理器安装：

- **Arduino_GFX** — TFT 屏幕驱动

> ⚠️ **重要**：本项目自带完整 nofrendo 模拟器源码于 `src/` 目录。**请勿**通过 Arduino IDE 库管理器安装 `nofrendo` 库，否则会与项目内 `src/` 重复定义导致编译失败。如已安装，请删除 `Documents\Arduino\libraries\nofrendo` 目录。

### Arduino IDE 设置

- 开发板: **ESP32 Dev Module**
- 分区方案: **Default 4MB with SPIFFS**
- PSRAM: **Enabled**
- ESP32 开发板库版本: **2.0.9**（其他版本可能无法点亮屏幕）

### 烧录

1. 用 Arduino IDE 打开 `nofrendo-xiaomiao.ino`
2. 选择 ESP32 开发板，编译上传
3. （可选）无 SD 卡时，运行 `upload_spiffs.ps1` 烧录 ROM 到 SPIFFS 分区

## 使用方法

### 开机流程

1. 上电 → 连接 WiFi → 屏幕显示 IP 地址
2. 进入选档菜单（期间 Web 服务器后台运行，可通过浏览器管理文件）
3. **UP/DOWN** 选 ROM，**A** 确认启动
4. 进入游戏后 Web 服务器停止，释放内存给 NES 模拟器

### WiFi 文件管理

选档菜单期间，浏览器访问屏幕显示的 IP 地址即可：
- 浏览 `/rom` 和 `/save` 目录
- 上传 ROM 文件到 SD 卡
- 下载存档文件（`.sa1` / `.sa2`）到电脑
- 删除文件
- 改名文件

> WiFi 配置在 `web_server.cpp` 顶部的 `WIFI_SSID` 和 `WIFI_PASSWORD` 宏。

### 按键映射

#### 掌机 6 键

| 按键 | 功能 |
|------|------|
| 上/下/左/右 | 方向 |
| A (GPIO34) | A 键 |
| B (GPIO12) | B 键 |
| 上+下+B | SELECT |
| 上+下+A | START |
| **左+右+B** | **弹出存档菜单**（2 槽位 + 时间显示） |
| **左+右+A** | **弹出读档菜单**（2 槽位 + 时间显示） |
| 左+上+右+A | 蜂鸣器开关 |

#### 串口键盘（调试/备用，9600 波特率）

| 按键 | 功能 |
|------|------|
| W/S/A/D | 上/下/左/右 |
| V | SELECT |
| B | START |
| K | A |
| J | B |
| I | 存档 |
| U | 读档 |
| [ | 弹出存档菜单 |
| ] | 弹出读档菜单 |
| \\ | 蜂鸣器开关 |

#### 存档菜单操作

| 按键 | 功能 |
|------|------|
| UP | 选中槽位 1 |
| DOWN | 选中槽位 2 |
| A | 确认（存档到/读档自当前选中槽位） |
| B | 取消（退出菜单，不存不读） |

### 菜单式存档说明

- **存档触发**：游戏中按 **左+右+B** → 弹出红底标题 SAVE 菜单
- **读档触发**：游戏中按 **左+右+A** → 弹出蓝底标题 LOAD 菜单
- **槽位文件**：`/save/<rom_name>.sa1`、`<rom_name>.sa2`（两个独立槽位，互不覆盖）
- **时间显示**：槽位下方显示存档时间（`YYYY-MM-DD HH:MM`），由 SNTP 同步后格式化；无存档显示 `-- no save --`
- **游戏暂停**：菜单期间 NES 模拟器自动暂停（避免 SPI2 总线争抢），确认/取消后自动恢复
- **双槽位 = 历史保护**：不再需要 `.bak` 备份文件，双槽位本身提供历史快照

## 项目文件说明

| 文件 | 说明 |
|------|------|
| `nofrendo-xiaomiao.ino` | 主程序入口：SD 挂载 → WiFi 连接 → ROM 选单 → 启动模拟器 |
| `hw_config.h` | 硬件配置（引脚、控制器类型） |
| `display.cpp` | ST7735 160x128 显示驱动，NES 画面缩小适配 |
| `controller.cpp` | 控制器：串口 + 掌机 6 键，菜单式存读档触发 + 菜单 UI 绘制 |
| `osd.c` | OSD 层：内存分配、视频驱动、输入、定时器、暂停/恢复模拟器主循环 |
| `sound.c` | 蜂鸣器音频驱动 |
| `sd_rom.h` / `sd_rom.cpp` | SD 卡 ROM 列表扫描与读取（`@sd:` 协议） |
| `sd_state.h` / `sd_state.cpp` | SD 卡存档读写（`/save/游戏名.sa1`/`.sa2` 槽位文件 + 时间查询） |
| `web_server.h` / `web_server.cpp` | WiFi Web 文件管理服务器（上传/下载/删除/改名） + SNTP 时间同步 |
| `rom_menu.h` / `rom_menu.cpp` | 开机 ROM 选档菜单（160x128 GUI） |
| `src/nes/nesstate.c` | NES 存档/读档核心：内存中转 blob + 异步 SD 卡读写 |
| `src/nes/nes.c` | NES 模拟器主循环，含 `g_emulation_suspended` 挂起检测 |
| `src/` | Nofrendo 模拟器核心源码（自包含） |
| `upload_spiffs.ps1` | （可选）ROM 烧录脚本：直接 esptool 写入 SPIFFS 分区 |

## 技术要点

### SD 卡 ROM 加载

`argv[0]` 形如 `@sd:/rom/Chase.nes`，`rom_load` 看到 `@sd:` 前缀后用 `sd_rom_read_all()` 把整个 ROM 读入 PSRAM（设备无 PSRAM 时回退内部 RAM），游戏退出时释放。不影响原有的 `@spiffs` mmap 路径。

### 菜单式存读档

游戏内按 **左+右+B/A** 弹出红/蓝底 2 槽位菜单（含存档时间），上下选槽位 A 确认 B 取消。`sdTask` 负责显示菜单，菜单关闭后在 NES 定时器回调内同步触发 `state_save()` / `state_request_load()`，SD 卡操作在独立任务中异步完成。

### SPI2 总线冲突修复（关键）

TFT 与 SD 卡共享 SPI2 总线（SCK=18 / MOSI=23 / MISO=19）。旧版菜单式存读档的崩溃由两层因素叠加导致：

1. `nofrendo_pause_timer()` 只 `xTimerStop(nes_timer)` 停止 `nofrendo_ticks` 递增，但 `nes_emulate()` 主循环仍可能在 `frames_to_render > 0` 时调 `nes_renderframe → vid_flush → displayTask` 继续写屏（SPI2）；
2. `sdTask` 在同一窗口内操作 SD 卡（SPI2 DMA）→ 两条路径争抢 SPI2 → ESP32 Guru Meditation 崩溃重启。

**修复方案**：
- [osd.c](file:///D:/ok/学而思编程掌机备份/NES模拟器/github/osd.c) 新增 `volatile bool g_emulation_suspended` 标志，`nofrendo_pause_timer()` 置 true + 同步 `xTimerStop`，`nofrendo_resume_timer()` 置 false + `xTimerStart`。
- [src/nes/nes.c](file:///D:/ok/学而思编程掌机备份/NES模拟器/github/src/nes/nes.c) `nes_emulate()` 循环开头检测 `g_emulation_suspended`：为 true 时 `vTaskDelay(2)` 并 `continue`，跳过渲染和 `vid_flush` → displayTask 因 `vidQueue` 空而阻塞 → SPI2 空闲让给 sdTask。

### 存读档：内存中转方案

TFT 与 SD 卡共享 SPI2 总线，不能在 NES 定时器回调内直接操作 SD 卡。采用**内存中转**方案：

**存档流程**：
1. 菜单选完槽位后 `g_pending_save = slot`；
2. `controller_read_input()` 在 NES 定时器回调内检测到 `g_pending_save` → **同步**调 `state_save(slot)`：把 NES 状态快照到内部 RAM 预分配的 `g_blob`（约 31KB，纯内存操作，极快，不碰 SPI 总线），置 `g_save_pending = true`；
3. `sdTask` 检测到 `g_save_pending` → 暂停定时器+挂起 nes_emulate → 把 `g_blob` 写入 SD 卡 → 恢复。

**读档流程**：
1. 菜单选完槽位后 `g_pending_load = slot`；
2. 定时器回调内调 `state_request_load(slot)` → sdTask 异步读 SD 卡到 `g_blob`，校验 magic 成功则 `g_load_ready = true`；
3. 下一次 `controller_read_input()` 检测到 `state_is_load_ready()` → 调 `state_load(slot)` 从 `g_blob` 恢复 NES 各部件上下文（CPU/PPU/mapper/sound/VRAM/SRAM）；
4. 校验 ROM 文件名防止跨 ROM 混档导致花屏。

**关键优势**：
- NES 状态的保存/恢复都在定时器回调内**同步**完成，不存在竞态条件；
- SD 卡操作在独立任务中**异步**完成，不阻塞 NES 定时器；
- 操作 SD 卡前通过 `g_emulation_suspended` 挂起 `nes_emulate()`，确保 displayTask 不再争抢 SPI2；
- 内存 blob 使用 `MALLOC_CAP_INTERNAL` 内部 RAM，避免 PSRAM cache 一致性问题（SD 库 SPI DMA 绕过 cache，PSRAM 会读到旧数据）。

### 双槽位存档（取代 .bak 备份）

采用 `sa1` / `sa2` 两个独立槽位：
- 存档触发后 `sd_state_write()` 写入 `<rom_name>.sa1` 或 `.sa2`；
- 读档时菜单显示两个槽位各自的时间戳，由 `sd_state_get_time()` 读取；
- 历史保护由双槽位本身提供，不再需要 `.sav.bak` 备份文件。

### GPIO19 复用

GPIO19 同时是 TFT RES 和 SD MISO。解决方案：
- TFT 使用软件复位命令（RST = -1），不占用 GPIO19
- GFX bus 的 MISO 设为 19（让 GFX 初始化时把 GPIO19 配置为 INPUT）
- `display_begin()` 后再调一次 `sdSpi.begin()` 确保 SPI 路由正确

### WiFi 内存管理

WiFi 仅在选档菜单期间运行（Web 服务器处理文件上传/下载/删除/改名）。选择游戏进入 NES 模拟器前停止 Web 服务器并释放内存，避免 WiFi 占用过多 RAM 导致游戏崩溃。进游戏后 WiFi 进入省电模式减少后台中断对 SD 卡 SPI 的干扰。

### 选档菜单持久化

上次选中的 ROM 下标写入 `/rom/.lastidx`，下次启动自动恢复高亮。

## 常见问题

**Q: 选档菜单里没看到 ROM？**
A: 确认 SD 卡已格式化为 FAT32；确认 `/rom/` 目录存在；确认 `.nes` 后缀是英文小写。目录名支持 `rom` 或 `nes`。

**Q: 菜单式存读档时按了没反应？**
A: 确认按键是「**左+右+B** 弹存档菜单 / **左+右+A** 弹读档菜单」（边沿触发）。串口发 `[` / `]` 也可以触发。日志会打印 `[sd] menu mode=1 enter` / `mode=2 enter`。

**Q: 菜单弹出后选完槽位崩溃？**
A: 已通过 `g_emulation_suspended` 挂起 `nes_emulate()` 主循环 + 内存中转方案修复。NES 状态保存/恢复在定时器回调内同步完成，SD 卡操作在独立任务中异步完成且与 displayTask 互斥使用 SPI2。如问题复现，请抓串口日志关注 `[osd] pause_timer → [sd] menu show → [sd] menu slot=N → [osd] resume_timer` 顺序。

**Q: 存档槽位下方时间显示为 1970-01-01 或不显示？**
A: 需先成功同步 SNTP 时间（`web_server.cpp` 中 `configTime`）。如果设备没连过 WiFi，SNTP 不会运行；连上 WiFi 进入选档菜单后会自动同步，几秒后菜单里的存档时间就会正确。

**Q: 进游戏后 Web 服务器打不开？**
A: 正常行为。Web 服务器仅在选档菜单期间运行，进入游戏后停止以释放内存。如需访问 Web 服务器，按 B 键退回选档菜单。

**Q: SD 卡拔了还能玩吗？**
A: 能。固件会回退到 SPIFFS 分区里的 ROM（需要先用 `upload_spiffs.ps1` 烧录好）。

**Q: 游戏运行卡顿？**
A: ESP32 运行 NES 模拟器性能有限，复杂场景可能掉帧。确保 PSRAM 已启用。

## 参考

- [arduino-nofrendo](https://github.com/moononournation/arduino-nofrendo) — 原始 NES 模拟器 Arduino 库
- [Arduino_GFX](https://github.com/moononournion/Arduino_GFX) — TFT 屏幕驱动库

## 实物图

| 图片 | 说明 |
|------|------|
| ![ESP32小喵掌机NES模拟器](pic/ESP32小喵掌机NES模拟器.jpg) | ESP32 小喵掌机 NES 模拟器运行效果 |
| ![小喵掌机WiFi文件管理](pic/小喵掌机WiFi文件管理.jpg) | 小喵掌机 WiFi 文件管理 |
| ![小喵掌机WiFi文件管理界面](pic/小喵掌机WiFi文件管理界面.jpg) | 小喵掌机 WiFi 文件管理 Web 界面 |

## License

Nofrendo 部分遵循其原始 License (GPL)。新增代码可自由使用。
