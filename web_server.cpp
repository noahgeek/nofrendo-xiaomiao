/*
 * web_server.cpp - WiFi 文件管理模块实现
 *
 * 功能：
 *   - 连接 WiFi（SSID/PWD 在文件顶部宏定义，或通过串口配置）
 *   - HTTP 服务器（端口 80）提供：
 *     GET  /            -> 文件管理主页（列出 /rom 和 /save 目录）
 *     GET  /download?path=xxx -> 下载文件
 *     POST /upload?dir=xxx    -> 上传文件到指定目录
 *     GET  /delete?path=xxx   -> 删除文件
 *     GET  /mkdir?path=xxx    -> 创建目录
 *   - 进游戏后仍可访问（WebServer 在 loop 中处理）
 *
 * 依赖：ESP32 内置 WebServer 库（无需额外安装）
 */
#include "web_server.h"

#include <WiFi.h>
#include <WebServer.h>
#include <SD.h>
#include <SPI.h>

// ============ WiFi 配置 ============
// 修改为你的 WiFi SSID 和密码
#define WIFI_SSID     "你的 WiFi SSID"
#define WIFI_PASSWORD "你的 WiFi 密码"

static WebServer server(80);
static bool gWifiConnected = false;
static String gIpStr = "";

// ============ HTML 页面 ============
static const char HTML_HEAD[] =
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>ESP32 NES 文件管理</title>"
    "<style>"
    "body{font-family:monospace;max-width:800px;margin:0 auto;padding:10px;"
    "background:#222;color:#eee;font-size:14px}"
    "h2{color:#ffe000;border-bottom:1px solid #555}"
    "a{color:#7bef;text-decoration:none}"
    "a:hover{text-decoration:underline}"
    ".btn{display:inline-block;padding:4px 12px;margin:2px;border-radius:4px;"
    "background:#444;color:#eee;cursor:pointer;font-size:13px;border:none}"
    ".btn:hover{background:#666}"
    ".btn-del{background:#a33}.btn-del:hover{background:#c44}"
    ".btn-dl{background:#363}.btn-dl:hover{background:#484}"
    "table{width:100%;border-collapse:collapse;margin:5px 0}"
    "td{padding:3px 6px;border-bottom:1px solid #333}"
    ".path{color:#ffe000}"
    ".size{color:#999;text-align:right;width:80px}"
    ".act{width:120px;text-align:right}"
    "form{margin:10px 0}"
    "input[type=file]{color:#eee}"
    "</style></head><body>";

static const char HTML_FOOT[] = "</body></html>";

// URL 解码（简单版）
static String urlDecode(String str) {
    String decoded = "";
    char c;
    for (int i = 0; i < str.length(); i++) {
        c = str.charAt(i);
        if (c == '+') decoded += ' ';
        else if (c == '%' && i + 2 < str.length()) {
            char hex[3] = {str.charAt(i+1), str.charAt(i+2), 0};
            decoded += (char)strtol(hex, NULL, 16);
            i += 2;
        } else decoded += c;
    }
    return decoded;
}

// 文件大小格式化
static String formatSize(uint64_t bytes) {
    if (bytes < 1024) return String((int)bytes) + " B";
    if (bytes < 1048576) return String((float)bytes / 1024, 1) + " KB";
    return String((float)bytes / 1048576, 1) + " MB";
}

// 列出目录内容
static String listDir(const String &path) {
    String html = HTML_HEAD;
    html += "<h2>" + path + "/</h2>";
    html += "<table>";

    File dir = SD.open(path);
    if (!dir) {
        html += "<tr><td colspan='3'>目录不存在</td></tr>";
    } else {
        File f = dir.openNextFile();
        while (f) {
            String name = f.name();
            String fpath = path + "/" + name;
            bool isDir = f.isDirectory();

            html += "<tr><td class='path'>";
            if (isDir) html += "[DIR] " + name;
            else html += name;
            html += "</td><td class='size'>";
            if (!isDir) html += formatSize(f.size());
            html += "</td><td class='act'>";

            if (isDir) {
                html += "<a class='btn' href='/?dir=" + fpath + "'>打开</a>";
            } else {
                html += "<a class='btn btn-dl' href='/download?path=" + fpath + "'>下载</a>";
                html += "<a class='btn' href='/rename?path=" + fpath + "'>改名</a>";
                html += "<a class='btn btn-del' href='/delete?path=" + fpath + "' "
                        "onclick='return confirm(\"删除 " + name + "?\")'>删除</a>";
            }
            html += "</td></tr>";
            f = dir.openNextFile();
        }
    }
    html += "</table>";
    dir.close();

    // 上传表单
    html += "<form method='POST' action='/upload' enctype='multipart/form-data'>";
    html += "<input type='hidden' name='dir' value='" + path + "'>";
    html += "<input type='file' name='upload'>";
    html += "<input type='submit' class='btn' value='上传到 " + path + "/'>";
    html += "</form>";

    html += "<hr><a class='btn' href='/?dir=/rom'>ROM 目录</a> ";
    html += "<a class='btn' href='/?dir=/save'>存档目录</a> ";
    html += "<a class='btn' href='/?dir=/'>根目录</a>";
    html += HTML_FOOT;
    return html;
}

// ============ HTTP 处理函数 ============
static void handleRoot() {
    String dir = "/";
    if (server.hasArg("dir")) dir = urlDecode(server.arg("dir"));
    server.send(200, "text/html", listDir(dir));
}

static void handleDownload() {
    if (!server.hasArg("path")) {
        server.send(400, "text/plain", "Missing path");
        return;
    }
    String path = urlDecode(server.arg("path"));
    File f = SD.open(path, FILE_READ);
    if (!f) {
        server.send(404, "text/plain", "File not found: " + path);
        return;
    }
    String name = path.substring(path.lastIndexOf('/') + 1);
    server.sendHeader("Content-Disposition", "attachment; filename=\"" + name + "\"");
    server.streamFile(f, "application/octet-stream");
    f.close();
}

static void handleDelete() {
    if (!server.hasArg("path")) {
        server.send(400, "text/plain", "Missing path");
        return;
    }
    String path = urlDecode(server.arg("path"));
    if (SD.remove(path)) {
        server.send(200, "text/html",
            String(HTML_HEAD) + "<p>已删除: " + path + "</p>"
            "<p><a class='btn' href='/'>返回</a></p>" + HTML_FOOT);
    } else {
        server.send(500, "text/html",
            String(HTML_HEAD) + "<p>删除失败: " + path + "</p>"
            "<p><a class='btn' href='/'>返回</a></p>" + HTML_FOOT);
    }
}

static void handleRename() {
    if (!server.hasArg("path")) {
        server.send(400, "text/plain", "Missing path");
        return;
    }
    String oldpath = urlDecode(server.arg("path"));

    /* GET 带 newname 参数 = 执行改名 */
    if (server.hasArg("newname")) {
        String newname = urlDecode(server.arg("newname"));
        String dir = oldpath.substring(0, oldpath.lastIndexOf('/') + 1);
        String newpath = dir + newname;
        if (SD.exists(newpath)) {
            server.send(200, "text/html",
                String(HTML_HEAD) + "<p>目标已存在: " + newpath + "</p>"
                "<p><a class='btn' href='/'>返回</a></p>" + HTML_FOOT);
            return;
        }
        if (SD.rename(oldpath, newpath)) {
            server.send(200, "text/html",
                String(HTML_HEAD) + "<p>已改名: " + oldpath + " -> " + newpath + "</p>"
                "<p><a class='btn' href='/'>返回</a></p>" + HTML_FOOT);
        } else {
            server.send(500, "text/html",
                String(HTML_HEAD) + "<p>改名失败: " + oldpath + "</p>"
                "<p><a class='btn' href='/'>返回</a></p>" + HTML_FOOT);
        }
        return;
    }

    /* GET 不带 newname = 显示改名表单 */
    String oldname = oldpath.substring(oldpath.lastIndexOf('/') + 1);
    String dir = oldpath.substring(0, oldpath.lastIndexOf('/') + 1);
    server.send(200, "text/html",
        String(HTML_HEAD) + "<h2>改名</h2>"
        "<p>原文件名: " + oldname + "</p>"
        "<form method='GET' action='/rename'>"
        "<input type='hidden' name='path' value='" + oldpath + "'>"
        "<input type='text' name='newname' value='" + oldname + "' size='30'>"
        "<input type='submit' class='btn' value='改名'>"
        "</form>"
        "<p><a class='btn' href='/?dir=" + dir + "'>返回目录</a></p>" + HTML_FOOT);
}

static void handleUpload() {
    String dir = "/";
    if (server.hasArg("dir")) dir = urlDecode(server.arg("dir"));
    HTTPUpload &upload = server.upload();
    if (upload.status == UPLOAD_FILE_START) {
        String path = dir + "/" + upload.filename;
        // 如果已存在则先删除
        if (SD.exists(path)) SD.remove(path);
        String logMsg = "[web] Upload start: " + path;
        Serial.println(logMsg);
    } else if (upload.status == UPLOAD_FILE_WRITE) {
        String path = dir + "/" + upload.filename;
        File f = SD.open(path, FILE_APPEND);
        if (f) {
            f.write(upload.buf, upload.currentSize);
            f.close();
        }
    } else if (upload.status == UPLOAD_FILE_END) {
        String path = dir + "/" + upload.filename;
        Serial.printf("[web] Upload done: %s (%u bytes)\n",
                      path.c_str(), (unsigned)upload.totalSize);
    }
}

static void handleUploadDone() {
    String dir = "/";
    if (server.hasArg("dir")) dir = urlDecode(server.arg("dir"));
    server.send(200, "text/html",
        String(HTML_HEAD) + "<p>上传完成</p>"
        "<p><a class='btn' href='/?dir=" + dir + "'>返回目录</a></p>" + HTML_FOOT);
}

static void handleMkdir() {
    if (!server.hasArg("path")) {
        server.send(400, "text/plain", "Missing path");
        return;
    }
    String path = urlDecode(server.arg("path"));
    if (SD.mkdir(path)) {
        server.send(200, "text/html",
            String(HTML_HEAD) + "<p>目录已创建: " + path + "</p>"
            "<p><a class='btn' href='/'>返回</a></p>" + HTML_FOOT);
    } else {
        server.send(500, "text/html",
            String(HTML_HEAD) + "<p>创建失败: " + path + "</p>"
            "<p><a class='btn' href='/'>返回</a></p>" + HTML_FOOT);
    }
}

// ============ 对外接口 ============
void web_server_init(void) {
    Serial.printf("[web] Connecting WiFi SSID=%s ...\n", WIFI_SSID);
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    int timeout = 0;
    while (WiFi.status() != WL_CONNECTED && timeout < 15000) {
        delay(500);
        Serial.print(".");
        timeout += 500;
    }

    if (WiFi.status() == WL_CONNECTED) {
        gWifiConnected = true;
        gIpStr = WiFi.localIP().toString();
        Serial.printf("\n[web] WiFi connected! IP: %s\n", gIpStr.c_str());

        // 注册路由
        server.on("/", HTTP_GET, handleRoot);
        server.on("/download", HTTP_GET, handleDownload);
        server.on("/delete", HTTP_GET, handleDelete);
        server.on("/rename", HTTP_GET, handleRename);
        server.on("/mkdir", HTTP_GET, handleMkdir);
        server.on("/upload", HTTP_POST, handleUploadDone, handleUpload);
        server.onNotFound([]() {
            server.send(404, "text/plain", "Not found");
        });
        server.begin();
        Serial.println("[web] HTTP server started on port 80");
    } else {
        gWifiConnected = false;
        Serial.println("\n[web] WiFi connect FAILED, skipping web server");
    }
}

void web_server_loop(void) {
    if (gWifiConnected) {
        server.handleClient();
    }
}

void web_server_stop(void) {
    if (gWifiConnected) {
        server.stop();
        /* WiFi 保持连接但进入最大省电模式，减少后台中断对 SD 卡 SPI 的干扰 */
        WiFi.setSleep(true);
        Serial.println("[web] Server stopped, WiFi set to power-save");
    }
}

bool web_server_is_connected(void) {
    return gWifiConnected;
}

const char *web_server_ip(void) {
    return gIpStr.c_str();
}
