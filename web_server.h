/*
 * web_server.h - WiFi 文件管理模块
 * 连 WiFi 后通过浏览器管理 SD 卡文件：上传 ROM、下载存档、删除文件。
 */
#ifndef _WEB_SERVER_H_
#define _WEB_SERVER_H_

#include <Arduino.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 初始化 WiFi + Web 服务器 */
void web_server_init(void);

/* 停止 Web 服务器并断开 WiFi，释放内存给 NES 模拟器 */
void web_server_stop(void);

/* 在 loop 中调用，处理 HTTP 请求 */
void web_server_loop(void);

/* WiFi 是否已连接 */
bool web_server_is_connected(void);

/* 获取 IP 地址字符串 */
const char *web_server_ip(void);

#ifdef __cplusplus
}
#endif

#endif /* _WEB_SERVER_H_ */
