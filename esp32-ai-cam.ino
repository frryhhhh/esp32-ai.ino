/*
 * Professional ESP32-S3 CAM Premium Dark UI Sketch
 * Hardware: ESP32-S3-WROOM-1 N16R8, ST7789 320x240, OV2640, SD MMC, 3 Buttons
 * Style: iOS / HyperOS Dark Mode (#000000 deep black, #1C1C1E cards)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <SD_MMC.h>
#include <esp_camera.h>
#include <esp_private/brownout.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <TJpg_Decoder.h>
#include <U8g2_for_Adafruit_GFX.h>
#define u8g2_font_7x14B_t_cyrillic u8g2_font_8x13B_t_cyrillic
#include <WebServer.h>
#include <time.h>
#include <mbedtls/base64.h>
#include <math.h>
#include <vector>

// --- Pin Definitions ---
#define PWDN_GPIO_NUM    -1
#define RESET_GPIO_NUM   -1
#define XCLK_GPIO_NUM    15
#define SIOD_GPIO_NUM    4
#define SIOC_GPIO_NUM    5
#define Y9_GPIO_NUM      16
#define Y8_GPIO_NUM      17
#define Y7_GPIO_NUM      18
#define Y6_GPIO_NUM      12
#define Y5_GPIO_NUM      10
#define Y4_GPIO_NUM      8
#define Y3_GPIO_NUM      9
#define Y2_GPIO_NUM      11
#define VSYNC_GPIO_NUM   6
#define HREF_GPIO_NUM    7
#define PCLK_GPIO_NUM    13

#define SD_CLK  39
#define SD_CMD  38
#define SD_D0   40

#define BTN_GND  41
#define BTN_UP   1
#define BTN_MID  2
#define BTN_DOWN 42

#define BAT_PIN  14
#define RGB_PIN  48

// --- UI Colors ---
#define COLOR_BLACK       0x0000
#define COLOR_CARD_BG     0x1C1E 
#define COLOR_FALLBACK_BG 0x18E3
#define COLOR_WHITE       0xFFFF
#define COLOR_GRAY        0x8410
#define COLOR_GREEN       0x07E0
#define COLOR_RED         0xF800
#define COLOR_BLUE        0x001F
#define COLOR_YELLOW      0xFFE0
#define COLOR_MAGENTA     0xF81F
#define COLOR_CYAN        0x07FF

// --- Global Objects ---
SPIClass hspi(HSPI);
Adafruit_ST7789 tft = Adafruit_ST7789(&hspi, 21, 47, 43);
U8G2_FOR_ADAFRUIT_GFX u8g2;
Preferences prefs;
WebServer server(80);

enum State {
    STATE_LOCK,
    STATE_MAIN,
    STATE_CAMERA,
    STATE_AI_CHAT,
    STATE_SETTINGS,
    STATE_DIAG,
    STATE_AP_SETUP,
    STATE_LOCK_SELECTOR,
    STATE_RGB_MENU
};

State currentState = STATE_LOCK;
int menuIndex = 0;
int settingsIndex = 0;
int rgbIndex = 0;
int activeRgbIndex = 0;
int lockFileIndex = 0;
bool ecoMode = false;
bool wifiConnected = false;

String ssid = "";
String pass = "";
String apiUrl = "https://openrouter.ai/api/v1/chat/completions";
String apiKey = "";
String model = "google/gemma-4-31b-it:free";

char lockScreenFile[64] = "";
bool lockScreenIsMjpeg = false;

bool btnUpState = false;
bool btnMidState = false;
bool btnDownState = false;
unsigned long btnUpPressTime = 0;
unsigned long btnMidPressTime = 0;
unsigned long btnDownPressTime = 0;
bool btnUpHoldHandled = false;

uint32_t diagStartTime = 0;
unsigned long lastDiagUpdate = 0;
bool lastBtnUpStateDiag = false;
bool lastBtnMidStateDiag = false;
bool lastBtnDownStateDiag = false;

int photoCounter = 0;
bool sdCardAvailable = false;
String aiResponse = "";
int chatScrollOffset = 0;

std::vector<String> lockFiles;
void sendPhotoToAI(const char* path);

const char* rgbModes[] = {"Выкл", "Белый фонарик", "Красный", "Зелёный", "Синий", "Жёлтый", "Фиолетовый", "Бирюзовый", "Радуга", "Стробоскоп", "Дыхание"};

// --- Helper Functions ---
float getBatteryVoltage() {
    int mv = analogReadMilliVolts(BAT_PIN);
    return (mv * 2.0) / 1000.0; // 1:1 Divider
}

int getBatteryPercent(float v) {
    if (v > 4.2) v = 4.2;
    if (v < 3.2) v = 3.2;
    return map(v * 100, 320, 420, 0, 100);
}

bool initSD() {
    pinMode(SD_CLK, INPUT_PULLUP);
    pinMode(SD_CMD, INPUT_PULLUP);
    pinMode(SD_D0, INPUT_PULLUP);
    SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0);
    
    if (SD_MMC.begin("/sdcard", true, false, 20000000)) return true;
    if (SD_MMC.begin("/sdcard", true, false, 10000000)) return true;
    if (SD_MMC.begin("/sdcard", true, false, 400)) return true;
    return false;
}

bool initCamera(framesize_t fs) {
    camera_config_t config;
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer = LEDC_TIMER_0;
    config.pin_d0 = Y2_GPIO_NUM; config.pin_d1 = Y3_GPIO_NUM;
    config.pin_d2 = Y4_GPIO_NUM; config.pin_d3 = Y5_GPIO_NUM;
    config.pin_d4 = Y6_GPIO_NUM; config.pin_d5 = Y7_GPIO_NUM;
    config.pin_d6 = Y8_GPIO_NUM; config.pin_d7 = Y9_GPIO_NUM;
    config.pin_xclk = XCLK_GPIO_NUM; config.pin_pclk = PCLK_GPIO_NUM;
    config.pin_vsync = VSYNC_GPIO_NUM; config.pin_href = HREF_GPIO_NUM;
    config.pin_sccb_sda = SIOD_GPIO_NUM; config.pin_sccb_scl = SIOC_GPIO_NUM;
    config.pin_pwdn = PWDN_GPIO_NUM; config.pin_reset = RESET_GPIO_NUM;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_JPEG;
    config.grab_mode = CAMERA_GRAB_LATEST;
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.jpeg_quality = 10;
    config.fb_count = 2;
    config.frame_size = fs;

    return esp_camera_init(&config) == ESP_OK;
}

bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
    if (y >= tft.height()) return 0;
    tft.drawRGBBitmap(x, y, bitmap, w, h);
    return 1;
}

bool drawJpgFromSDMMC(const char* path, int x, int y) {
    File f = SD_MMC.open(path);
    if (!f) return false;
    size_t size = f.size();
    uint8_t* buf = (uint8_t*)ps_malloc(size);
    if (!buf) {
        f.close();
        return false;
    }
    f.read(buf, size);
    f.close();
    TJpgDec.drawJpg(x, y, buf, size);
    free(buf);
    return true;
}

void drawStatusBar() {
    tft.fillRect(0, 0, 320, 22, COLOR_BLACK);
    
    struct tm timeinfo;
    if (getLocalTime(&timeinfo)) {
        char timeStr[6];
        strftime(timeStr, sizeof(timeStr), "%H:%M", &timeinfo);
        u8g2.setFont(u8g2_font_6x13_t_cyrillic);
        u8g2.setForegroundColor(COLOR_WHITE);
        u8g2.setCursor(5, 15);
        u8g2.print(timeStr);
    }
    
    int wx = 250;
    int wy = 6;
    if (wifiConnected) {
        tft.drawCircle(wx, wy + 10, 8, COLOR_GREEN);
        tft.drawCircle(wx, wy + 10, 5, COLOR_GREEN);
        tft.drawCircle(wx, wy + 10, 2, COLOR_GREEN);
    } else {
        tft.drawCircle(wx, wy + 10, 8, COLOR_RED);
        tft.drawLine(wx - 6, wy + 4, wx + 6, wy + 16, COLOR_RED);
    }
    
    int bx = 270, by = 6, bw = 24, bh = 12;
    tft.drawRect(bx, by, bw, bh, COLOR_WHITE);
    tft.fillRect(bx + bw, by + 3, 2, 6, COLOR_WHITE);
    
    float vbat = getBatteryVoltage();
    int vpercent = getBatteryPercent(vbat);
    int fillW = map(vpercent, 0, 100, 0, bw - 4);
    uint16_t batColor = (vpercent > 20) ? COLOR_GREEN : COLOR_RED;
    tft.fillRect(bx + 2, by + 2, fillW, bh - 4, batColor);
    
    char percStr[6];
    sprintf(percStr, "%d%%", vpercent);
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(COLOR_WHITE);
    u8g2.setCursor(300, 15);
    u8g2.print(percStr);
}

void drawMainScreen() {
    tft.fillScreen(COLOR_BLACK);
    drawStatusBar();
    
    int cardW = 90, cardH = 90, spacing = 12;
    int startX = (320 - (3 * cardW + 2 * spacing)) / 2;
    int startY = 60;
    
    const char* icons[] = {"/icons/camera.jpg", "/icons/ai.jpg", "/icons/settings.jpg"};
    const char* labels[] = {"Камера", "ИИ-Чат", "Настройки"};
    
    for (int i = 0; i < 3; i++) {
        int x = startX + i * (cardW + spacing);
        tft.fillRoundRect(x, startY, cardW, cardH, 12, COLOR_FALLBACK_BG);
        
        bool hasIcon = false;
        if (sdCardAvailable) {
            File f = SD_MMC.open(icons[i]);
            if (f) {
                f.close();
                hasIcon = true;
                drawJpgFromSDMMC(icons[i], x + 9, startY + 9);
                tft.drawRoundRect(x + 9, startY + 9, 72, 72, 8, COLOR_BLACK); 
            }
        }
        if (!hasIcon) {
            tft.drawCircle(x + 45, startY + 35, 15, COLOR_GRAY);
            tft.drawLine(x + 35, startY + 35, x + 55, startY + 35, COLOR_GRAY);
            tft.drawLine(x + 45, startY + 25, x + 45, startY + 45, COLOR_GRAY);
        }
        
        u8g2.setFont(u8g2_font_6x13_t_cyrillic);
        u8g2.setForegroundColor(COLOR_WHITE);
        int tw = u8g2.getUTF8Width(labels[i]);
        u8g2.setCursor(x + (cardW - tw)/2, startY + cardH + 15);
        u8g2.print(labels[i]);
        
        if (i == menuIndex) {
            tft.drawRoundRect(x - 2, startY - 2, cardW + 4, cardH + 4, 14, COLOR_WHITE);
        }
    }
}

void drawLockScreen() {
    tft.fillScreen(COLOR_BLACK);
    if (strlen(lockScreenFile) == 0 && sdCardAvailable) {
        File root = SD_MMC.open("/lock screen");
        if (root && root.isDirectory()) {
            File file = root.openNextFile();
            while(file) {
                String name = file.name();
                if (name.endsWith(".jpg") || name.endsWith(".mjpeg")) {
                    strcpy(lockScreenFile, file.path());
                    prefs.putString("lockscreen", lockScreenFile);
                    break;
                }
                file = root.openNextFile();
            }
        }
        if (root) root.close();
    }
    
    if (strlen(lockScreenFile) > 0) {
        String fname = String(lockScreenFile);
        lockScreenIsMjpeg = fname.endsWith(".mjpeg");
        if (!lockScreenIsMjpeg) {
            drawJpgFromSDMMC(lockScreenFile, 0, 0);
        }
    } else {
        u8g2.setFont(u8g2_font_6x13_t_cyrillic);
        u8g2.setForegroundColor(COLOR_GRAY);
        String txt = "Нажмите среднюю кнопку";
        int tw = u8g2.getUTF8Width(txt.c_str());
        u8g2.setCursor((320 - tw)/2, 220);
        u8g2.print(txt);
    }
}

void drawSettingsScreen() {
    tft.fillScreen(COLOR_BLACK);
    drawStatusBar();
    
    u8g2.setFont(u8g2_font_7x14B_t_cyrillic);
    u8g2.setForegroundColor(COLOR_WHITE);
    u8g2.setCursor(10, 40);
    u8g2.print("Настройки");
    
    const char* items[] = {"Wi-Fi и API", "Стиль блокировки", "RGB подсветка", "Эконом-режим", "Диагностика"};
    uint16_t iconColors[] = {COLOR_BLUE, COLOR_YELLOW, COLOR_MAGENTA, COLOR_GREEN, COLOR_CYAN};
    
    for (int i = 0; i < 5; i++) {
        int y = 60 + i * 35;
        uint16_t bg = (i == settingsIndex) ? 0x2C2C2E : COLOR_CARD_BG;
        tft.fillRoundRect(10, y, 300, 30, 8, bg);
        tft.fillCircle(25, y + 15, 8, iconColors[i]); 
        
        u8g2.setFont(u8g2_font_6x13_t_cyrillic);
        u8g2.setForegroundColor(COLOR_WHITE);
        u8g2.setCursor(45, y + 20);
        u8g2.print(items[i]);
        
        if (i == 3) {
            tft.fillRoundRect(260, y + 8, 30, 14, 7, ecoMode ? COLOR_GREEN : COLOR_GRAY);
            tft.fillCircle(ecoMode ? 283 : 267, y + 15, 5, COLOR_WHITE);
        }
    }
}

int drawWrappedText(String text, int x, int y, int maxW, int lineHeight) {
    int currentY = y;
    String currentLine = "";
    for (int i = 0; i < text.length(); i++) {
        char c = text[i];
        String testLine = currentLine + c;
        int w = u8g2.getUTF8Width(testLine.c_str());
        if (w > maxW && currentLine.length() > 0) {
            if (currentY >= 45 && currentY <= 240) {
                u8g2.setCursor(x, currentY);
                u8g2.print(currentLine);
            }
            currentY += lineHeight;
            currentLine = String(c);
        } else {
            currentLine = testLine;
        }
    }
    if (currentLine.length() > 0) {
        if (currentY >= 45 && currentY <= 240) {
            u8g2.setCursor(x, currentY);
            u8g2.print(currentLine);
        }
        currentY += lineHeight;
    }
    return currentY;
}

void drawAIChat() {
    tft.fillScreen(COLOR_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_7x14B_t_cyrillic);
    u8g2.setForegroundColor(COLOR_CYAN);
    u8g2.setCursor(10, 35);
    u8g2.print("ИИ-Ассистент");
    
    tft.fillRect(0, 45, 312, 195, COLOR_BLACK);
    tft.fillRect(312, 45, 4, 195, COLOR_GRAY);
    
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(COLOR_WHITE);
    drawWrappedText(aiResponse, 10, 60 - (chatScrollOffset * 15), 290, 15);
}

void drawDiagnostics() {
    tft.fillScreen(COLOR_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_7x14B_t_cyrillic);
    u8g2.setForegroundColor(COLOR_WHITE);
    u8g2.setCursor(10, 40);
    u8g2.print("Диагностика");
    
    bool up = !digitalRead(BTN_UP);
    bool mid = !digitalRead(BTN_MID);
    bool down = !digitalRead(BTN_DOWN);
    
    int y = 60;
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    
    u8g2.setCursor(10, y); u8g2.print("UP:");
    tft.fillCircle(40, y - 4, 6, up ? COLOR_GREEN : COLOR_GRAY);
    
    u8g2.setCursor(80, y); u8g2.print("MID:");
    tft.fillCircle(115, y - 4, 6, mid ? COLOR_GREEN : COLOR_GRAY);
    
    u8g2.setCursor(150, y); u8g2.print("DOWN:");
    tft.fillCircle(195, y - 4, 6, down ? COLOR_GREEN : COLOR_GRAY);
    
    y += 20;
    if (sdCardAvailable) {
        uint64_t cardSize = SD_MMC.cardSize() / (1024 * 1024);
        uint64_t freeSize = (SD_MMC.totalBytes() - SD_MMC.usedBytes()) / (1024 * 1024);
        u8g2.setCursor(10, y);
        u8g2.printf("SD: OK (%llu/%llu MB)", freeSize, cardSize);
    } else {
        u8g2.setCursor(10, y); u8g2.print("SD: ERROR");
    }
    
    y += 15;
    esp_err_t cam_err = esp_camera_init(NULL); // Just to test state roughly, or deinit/init
    // Better to check if sensor is initialized
    sensor_t * s = esp_camera_sensor_get();
    if (s) {
        u8g2.setCursor(10, y); u8g2.printf("Camera: OK (PID:%d)", s->id.PID);
    } else {
        u8g2.setCursor(10, y); u8g2.print("Camera: OFF");
    }
    
    y += 15;
    u8g2.setCursor(10, y);
    u8g2.printf("Heap: %d KB", ESP.getFreeHeap() / 1024);
    
    y += 15;
    u8g2.setCursor(10, y);
    u8g2.printf("PSRAM: %d KB", ESP.getPsramSize() / 1024);
    
    y += 15;
    u8g2.setCursor(10, y);
    u8g2.printf("Battery: %.2f V (%d%%)", getBatteryVoltage(), getBatteryPercent(getBatteryVoltage()));
    
    y += 15;
    u8g2.setCursor(10, y);
    u8g2.printf("Wi-Fi RSSI: %d dBm", WiFi.RSSI());
}

void drawRGBMenu() {
    tft.fillScreen(COLOR_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_7x14B_t_cyrillic);
    u8g2.setForegroundColor(COLOR_WHITE);
    u8g2.setCursor(10, 40);
    u8g2.print("RGB подсветка");
    
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    for (int i = 0; i < 11; i++) {
        int y = 55 + i * 16;
        uint16_t bg = (i == rgbIndex) ? 0x2C2C2E : COLOR_CARD_BG;
        tft.fillRoundRect(10, y, 300, 15, 4, bg);
        
        u8g2.setForegroundColor(COLOR_WHITE);
        u8g2.setCursor(20, y + 12);
        u8g2.print(rgbModes[i]);
    }
}

void drawLockSelector() {
    tft.fillScreen(COLOR_BLACK);
    drawStatusBar();
    
    lockFiles.clear();
    File root = SD_MMC.open("/lock screen");
    if (root && root.isDirectory()) {
        File file = root.openNextFile();
        while(file) {
            String name = file.name();
            if (name.endsWith(".jpg") || name.endsWith(".mjpeg")) {
                lockFiles.push_back(String(file.path()));
            }
            file = root.openNextFile();
        }
    }
    if (root) root.close();
    
    u8g2.setFont(u8g2_font_7x14B_t_cyrillic);
    u8g2.setForegroundColor(COLOR_WHITE);
    u8g2.setCursor(10, 40);
    u8g2.print("Стиль блокировки");
    
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    int maxShow = 5;
    int startIdx = 0;
    if (lockFileIndex >= maxShow) startIdx = lockFileIndex - maxShow + 1;
    
    for (int i = 0; i < lockFiles.size() && i < maxShow; i++) {
        int idx = startIdx + i;
        if (idx >= lockFiles.size()) break;
        int y = 60 + i * 30;
        uint16_t bg = (idx == lockFileIndex) ? 0x2C2C2E : COLOR_CARD_BG;
        tft.fillRoundRect(10, y, 300, 26, 8, bg);
        
        tft.fillRoundRect(15, y + 5, 16, 16, 4, COLOR_YELLOW);
        
        u8g2.setForegroundColor(COLOR_WHITE);
        u8g2.setCursor(40, y + 18);
        String fname = lockFiles[idx];
        fname = fname.substring(fname.lastIndexOf('/') + 1);
        u8g2.print(fname);
    }
    
    if (lockFiles.empty()) {
        u8g2.setCursor(20, 100);
        u8g2.print("Папка /lock screen пуста");
    }
}

void setupAP() {
    tft.fillScreen(COLOR_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_7x14B_t_cyrillic);
    u8g2.setForegroundColor(COLOR_WHITE);
    u8g2.setCursor(10, 60);
    u8g2.print("Точка доступа:");
    u8g2.setCursor(10, 80);
    u8g2.print("ESP32-AI-Setup");
    u8g2.setCursor(10, 100);
    u8g2.print("Пароль: 12345678");
    u8g2.setCursor(10, 120);
    u8g2.print("IP: 192.168.4.1");

    WiFi.softAP("ESP32-AI-Setup", "12345678");
    
    server.on("/", []() {
        String html = "<!DOCTYPE html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'><style>"
                      "body{background:#000;color:#fff;font-family:sans-serif;padding:20px;}"
                      "input{width:90%;padding:10px;margin:5px 0;background:#222;color:#fff;border:1px solid #444;border-radius:8px;}"
                      "input[type=submit]{background:#007AFF;border:none;cursor:pointer;}"
                      "</style></head><body>"
                      "<h2>Настройки ESP32</h2>"
                      "<form action='/save' method='POST'>"
                      "SSID Wi-Fi:<br><input name='ssid' value='" + prefs.getString("ssid", "") + "'><br>"
                      "Пароль Wi-Fi:<br><input name='pass' type='password' value='" + prefs.getString("pass", "") + "'><br>"
                      "URL API:<br><input name='apiurl' value='" + prefs.getString("apiurl", "https://openrouter.ai/api/v1/chat/completions") + "'><br>"
                      "API-ключ:<br><input name='apikey' value='" + prefs.getString("apikey", "") + "'><br>"
                      "Модель:<br><input name='model' value='" + prefs.getString("model", "google/gemma-4-31b-it:free") + "'><br><br>"
                      "<input type='submit' value='Сохранить и Перезагрузить'>"
                      "</form></body></html>";
        server.send(200, "text/html", html);
    });
    
    server.on("/save", HTTP_POST, []() {
        if (server.hasArg("ssid") && server.arg("ssid") != "") prefs.putString("ssid", server.arg("ssid").c_str());
        if (server.hasArg("pass") && server.arg("pass") != "") prefs.putString("pass", server.arg("pass").c_str());
        if (server.hasArg("apiurl") && server.arg("apiurl") != "") prefs.putString("apiurl", server.arg("apiurl").c_str());
        if (server.hasArg("apikey") && server.arg("apikey") != "") prefs.putString("apikey", server.arg("apikey").c_str());
        if (server.hasArg("model") && server.arg("model") != "") prefs.putString("model", server.arg("model").c_str());
        server.send(200, "text/html", "<meta http-equiv='refresh' content='2;url=/'>Сохранено! Перезагрузка...");
        delay(1000);
        ESP.restart();
    });
    server.begin();
}

void handleUpShortPress() {
    if (currentState == STATE_MAIN) { menuIndex = (menuIndex - 1 + 3) % 3; drawMainScreen(); }
    else if (currentState == STATE_SETTINGS) { settingsIndex = (settingsIndex - 1 + 5) % 5; drawSettingsScreen(); }
    else if (currentState == STATE_AI_CHAT) { chatScrollOffset++; drawAIChat(); }
    else if (currentState == STATE_RGB_MENU) { rgbIndex = (rgbIndex - 1 + 11) % 11; drawRGBMenu(); }
    else if (currentState == STATE_LOCK_SELECTOR) { if (lockFiles.size() > 0) { lockFileIndex = (lockFileIndex - 1 + lockFiles.size()) % lockFiles.size(); drawLockSelector(); } }
}

void handleUpHoldPress() {
    if (currentState == STATE_CAMERA || currentState == STATE_AI_CHAT || currentState == STATE_SETTINGS) {
        if (currentState == STATE_CAMERA) { esp_camera_deinit(); }
        currentState = STATE_MAIN;
        drawMainScreen();
    } else if (currentState == STATE_AP_SETUP || currentState == STATE_LOCK_SELECTOR || currentState == STATE_RGB_MENU || currentState == STATE_DIAG) {
        if (currentState == STATE_AP_SETUP) {
            WiFi.softAPdisconnect(true);
            server.stop();
        }
        currentState = STATE_SETTINGS;
        drawSettingsScreen();
    }
}

void handleMidShortPress() {
    if (currentState == STATE_LOCK) { currentState = STATE_MAIN; drawMainScreen(); }
    else if (currentState == STATE_MAIN) {
        if (menuIndex == 0) { currentState = STATE_CAMERA; initCamera(FRAMESIZE_QVGA); }
        else if (menuIndex == 1) { currentState = STATE_AI_CHAT; aiResponse = "Сделайте фото в Камере"; drawAIChat(); }
        else if (menuIndex == 2) { currentState = STATE_SETTINGS; drawSettingsScreen(); }
    } else if (currentState == STATE_CAMERA) {
        esp_camera_deinit();
        if (initCamera(FRAMESIZE_SVGA)) {
            delay(200);
            camera_fb_t * fb = esp_camera_fb_get();
            if (fb) {
                char path[64];
                sprintf(path, "/history/photo_%d.jpg", photoCounter++);
                File f = SD_MMC.open(path, FILE_WRITE);
                if(f) { f.write(fb->buf, fb->len); f.close(); }
                esp_camera_fb_return(fb);
                
                esp_camera_deinit(); 
                currentState = STATE_AI_CHAT;
                aiResponse = "Обработка...";
                drawAIChat();
                sendPhotoToAI(path);
            } else {
                esp_camera_deinit();
                currentState = STATE_MAIN;
                drawMainScreen();
            }
        } else {
            currentState = STATE_MAIN;
            drawMainScreen();
        }
    } else if (currentState == STATE_SETTINGS) {
        if (settingsIndex == 0) { currentState = STATE_AP_SETUP; setupAP(); }
        else if (settingsIndex == 1) { currentState = STATE_LOCK_SELECTOR; lockFileIndex = 0; drawLockSelector(); }
        else if (settingsIndex == 2) { currentState = STATE_RGB_MENU; rgbIndex = activeRgbIndex; drawRGBMenu(); }
        else if (settingsIndex == 3) { ecoMode = !ecoMode; prefs.putBool("eco", ecoMode); drawSettingsScreen(); }
        else if (settingsIndex == 4) { currentState = STATE_DIAG; diagStartTime = millis(); lastDiagUpdate = 0; drawDiagnostics(); }
    } else if (currentState == STATE_RGB_MENU) {
        activeRgbIndex = rgbIndex;
        prefs.putInt("rgbMode", activeRgbIndex);
    } else if (currentState == STATE_LOCK_SELECTOR) {
        if (lockFiles.size() > 0 && lockFileIndex < lockFiles.size()) {
            strcpy(lockScreenFile, lockFiles[lockFileIndex].c_str());
            prefs.putString("lockscreen", lockScreenFile);
            lockScreenIsMjpeg = String(lockScreenFile).endsWith(".mjpeg");
            currentState = STATE_SETTINGS;
            drawSettingsScreen();
        }
    }
}

void handleDownShortPress() {
    if (currentState == STATE_MAIN) { menuIndex = (menuIndex + 1) % 3; drawMainScreen(); }
    else if (currentState == STATE_SETTINGS) { settingsIndex = (settingsIndex + 1) % 5; drawSettingsScreen(); }
    else if (currentState == STATE_AI_CHAT) { if(chatScrollOffset > 0) chatScrollOffset--; drawAIChat(); }
    else if (currentState == STATE_RGB_MENU) { rgbIndex = (rgbIndex + 1) % 11; drawRGBMenu(); }
    else if (currentState == STATE_LOCK_SELECTOR) { if (lockFiles.size() > 0) { lockFileIndex = (lockFileIndex + 1) % lockFiles.size(); drawLockSelector(); } }
}

void handleButtons() {
    bool up = !digitalRead(BTN_UP);
    bool mid = !digitalRead(BTN_MID);
    bool down = !digitalRead(BTN_DOWN);

    if (up && !btnUpState) {
        btnUpState = true;
        btnUpPressTime = millis();
        btnUpHoldHandled = false;
    } else if (!up && btnUpState) {
        btnUpState = false;
        if (!btnUpHoldHandled && (millis() - btnUpPressTime < 300)) {
            handleUpShortPress();
        }
    } else if (up && btnUpState && !btnUpHoldHandled) {
        if (millis() - btnUpPressTime > 700) {
            handleUpHoldPress();
            btnUpHoldHandled = true;
        }
    }

    if (mid && !btnMidState) {
        btnMidState = true;
        btnMidPressTime = millis();
    } else if (!mid && btnMidState) {
        btnMidState = false;
        if (millis() - btnMidPressTime < 300) {
            handleMidShortPress();
        }
    }

    if (down && !btnDownState) {
        btnDownState = true;
        btnDownPressTime = millis();
    } else if (!down && btnDownState) {
        btnDownState = false;
        if (millis() - btnDownPressTime < 300) {
            handleDownShortPress();
        }
    }
}

void sendPhotoToAI(const char* path) {
    if (!wifiConnected) { aiResponse = "Нет соединения с Wi-Fi"; drawAIChat(); return; }
    
    File f = SD_MMC.open(path);
    if(!f) { aiResponse = "Ошибка чтения фото"; drawAIChat(); return; }
    
    size_t size = f.size();
    uint8_t* buffer = (uint8_t*)ps_malloc(size);
    if (!buffer) { f.close(); aiResponse = "Ошибка памяти"; drawAIChat(); return; }
    f.read(buffer, size);
    f.close();
    
    size_t out_len = 0;
    mbedtls_base64_encode(NULL, 0, &out_len, buffer, size);
    uint8_t* encoded = (uint8_t*)ps_malloc(out_len);
    if (!encoded) { free(buffer); aiResponse = "Ошибка памяти"; drawAIChat(); return; }
    mbedtls_base64_encode(encoded, out_len, &out_len, buffer, size);
    free(buffer);
    
    String b64 = "data:image/jpeg;base64," + String((char*)encoded);
    free(encoded);
    
    WiFiClientSecure client;
    client.setInsecure();
    HTTPClient http;
    
    http.begin(client, apiUrl);
    http.addHeader("Content-Type", "application/json");
    http.addHeader("Authorization", "Bearer " + apiKey);
    
    String payload;
    payload.reserve(b64.length() + 512);
    payload += "{\"model\":\"" + model + "\",\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"Реши задачу с фото кратко и по шагам на русском языке.\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"" + b64 + "\"}}]}]}";
    
    int httpCode = http.POST(payload);
    if (httpCode == HTTP_CODE_OK || httpCode == 200) {
        String response = http.getString();
        DynamicJsonDocument doc(8192); 
        DeserializationError error = deserializeJson(doc, response);
        if (!error) {
            aiResponse = doc["choices"][0]["message"]["content"].as<String>();
            
            File logFile = SD_MMC.open("/history/response.txt", FILE_APPEND);
            if(logFile) {
                logFile.println("---");
                logFile.println(aiResponse);
                logFile.close();
            }
        } else {
            aiResponse = "Ошибка парсинга JSON";
        }
    } else {
        aiResponse = "Ошибка API: " + String(httpCode);
    }
    http.end();
    drawAIChat();
}

void applyRGBMode(int mode) {
    uint32_t t = millis();
    switch (mode) {
        case 0: neopixelWrite(RGB_PIN, 0, 0, 0); break;
        case 1: neopixelWrite(RGB_PIN, 255, 255, 255); break;
        case 2: neopixelWrite(RGB_PIN, 255, 0, 0); break;
        case 3: neopixelWrite(RGB_PIN, 0, 255, 0); break;
        case 4: neopixelWrite(RGB_PIN, 0, 0, 255); break;
        case 5: neopixelWrite(RGB_PIN, 255, 255, 0); break;
        case 6: neopixelWrite(RGB_PIN, 255, 0, 255); break;
        case 7: neopixelWrite(RGB_PIN, 0, 255, 255); break;
        case 8: { // Rainbow
            float r = sin(0.002 * t + 0) * 127 + 128;
            float g = sin(0.002 * t + 2.094) * 127 + 128; 
            float b = sin(0.002 * t + 4.188) * 127 + 128; 
            neopixelWrite(RGB_PIN, (uint8_t)r, (uint8_t)g, (uint8_t)b);
            break;
        }
                case 9: { // Полицейский стробоскоп (красно-синие вспышки)
            uint32_t phase = t % 1000; // Полный цикл 1 секунда (1000 мс)
            bool flash = ((phase % 125) < 60); // 4 быстрых импульса за каждые 500 мс
            if (phase < 500) {
                neopixelWrite(RGB_PIN, flash ? 255 : 0, 0, 0); // Серия красных вспышек
            } else {
                neopixelWrite(RGB_PIN, 0, 0, flash ? 255 : 0); // Серия синих вспышек
            }
            break;
        }
        case 10: { // Breathing
            float breath = abs(sin(0.003 * t) * 255);
            neopixelWrite(RGB_PIN, (uint8_t)breath, (uint8_t)breath, (uint8_t)breath);
            break;
        }
    }
}

void setup() {
    Serial.begin(115200);
    esp_brownout_disable();

    pinMode(BTN_GND, OUTPUT); digitalWrite(BTN_GND, LOW);
    pinMode(BTN_UP, INPUT_PULLUP);
    pinMode(BTN_MID, INPUT_PULLUP);
    pinMode(BTN_DOWN, INPUT_PULLUP);

    hspi.begin(46, -1, 45, 21);
    tft.init(240, 320);
    tft.invertDisplay(true);
    tft.setRotation(1);
    tft.fillScreen(COLOR_BLACK);

    TJpgDec.setSwapBytes(true);
    TJpgDec.setCallback(tft_output);

    u8g2.begin(tft);
    
    prefs.begin("my-app", false);
    ssid = prefs.getString("ssid", "");
    pass = prefs.getString("pass", "");
    apiUrl = prefs.getString("apiurl", "https://openrouter.ai/api/v1/chat/completions");
    apiKey = prefs.getString("apikey", "");
    model = prefs.getString("model", "google/gemma-4-31b-it:free");
    ecoMode = prefs.getBool("eco", false);
    activeRgbIndex = prefs.getInt("rgbMode", 0);
    
    String savedLock = prefs.getString("lockscreen", "");
    if (savedLock != "") strcpy(lockScreenFile, savedLock.c_str());

    sdCardAvailable = initSD();
    if (!sdCardAvailable) {
        u8g2.setFont(u8g2_font_6x13_t_cyrillic);
        u8g2.setForegroundColor(COLOR_RED);
        u8g2.setCursor(10, 120);
        u8g2.print("SD Card Error");
    }

    if (ssid != "") {
        WiFi.setSleep(false);
        WiFi.setTxPower(ecoMode ? WIFI_POWER_11dBm : WIFI_POWER_15dBm);
        WiFi.begin(ssid.c_str(), pass.c_str());
        
        unsigned long startWifi = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - startWifi < 15000) {
            delay(500);
        }
        wifiConnected = (WiFi.status() == WL_CONNECTED);
    }

    if (wifiConnected) {
        configTime(3 * 3600, 0, "pool.ntp.org");
    }

    drawLockScreen();
}

void loop() {
    applyRGBMode(activeRgbIndex);

    if (currentState == STATE_LOCK && lockScreenIsMjpeg && strlen(lockScreenFile) > 0) {
        File mjpegFile = SD_MMC.open(lockScreenFile);
        if (mjpegFile) {
            while (currentState == STATE_LOCK) {
                mjpegFile.seek(0);
                while (currentState == STATE_LOCK) {
                    while (mjpegFile.available()) {
                        if (mjpegFile.read() == 0xFF && mjpegFile.peek() == 0xD8) break;
                    }
                    if (!mjpegFile.available()) break;
                    
                    size_t capacity = 65536;
                    uint8_t* buf = (uint8_t*)ps_malloc(capacity);
                    size_t len = 2;
                    buf[0] = 0xFF; buf[1] = 0xD8;
                    
                    while (mjpegFile.available()) {
                        if (len >= capacity - 2) {
                            capacity += 32768;
                            buf = (uint8_t*)ps_realloc(buf, capacity);
                        }
                        uint8_t b = mjpegFile.read();
                        buf[len++] = b;
                        if (b == 0xD9 && buf[len-2] == 0xFF) break;
                    }
                    if (len > 2) {
                        TJpgDec.drawJpg(0, 0, buf, len);
                    }
                    free(buf);
                    
                    handleButtons();
                    if (currentState != STATE_LOCK) break;
                }
            }
            mjpegFile.close();
        }
    }

    if (currentState == STATE_CAMERA) {
        camera_fb_t * fb = esp_camera_fb_get();
        if (fb) {
            if (fb->format == PIXFORMAT_JPEG) {
                TJpgDec.drawJpg(0, 0, fb->buf, fb->len);
            }
            esp_camera_fb_return(fb);
            
            tft.drawRect(140, 100, 40, 40, COLOR_GREEN);
            tft.drawFastHLine(150, 120, 20, COLOR_GREEN);
            tft.drawFastVLine(160, 110, 20, COLOR_GREEN);
            
            tft.fillRect(0, 220, 320, 20, COLOR_BLACK); 
            u8g2.setFont(u8g2_font_6x13_t_cyrillic);
            u8g2.setForegroundColor(COLOR_WHITE);
            u8g2.setCursor(10, 235);
            u8g2.print("Ср:Фото | Удерж.Вверх:Назад");
        }
    }
    
    if (currentState == STATE_DIAG) {
        bool up = !digitalRead(BTN_UP);
        bool mid = !digitalRead(BTN_MID);
        bool down = !digitalRead(BTN_DOWN);
        
        if (millis() - lastDiagUpdate > 300 || up != lastBtnUpStateDiag || mid != lastBtnMidStateDiag || down != lastBtnDownStateDiag) {
            lastDiagUpdate = millis();
            lastBtnUpStateDiag = up;
            lastBtnMidStateDiag = mid;
            lastBtnDownStateDiag = down;
            drawDiagnostics();
        }
    }

    if (currentState == STATE_AP_SETUP) {
        server.handleClient();
    }

    handleButtons();
    delay(10);
}
