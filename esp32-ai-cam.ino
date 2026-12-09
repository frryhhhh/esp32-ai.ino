/*
  ============================================================
  ПОЛНАЯ МИНИ-ОС ДЛЯ ESP32-S3-CAM В СТИЛЕ HYPEROS / iOS
  Плата: ESP32-S3-WROOM-1 N16R8 CAM
  Дисплей: ST7789 320x240 (альбомная ориентация)
  Камера: OV2640
  ============================================================
*/

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <base64.h>
#include <SPI.h>
#include "esp_private/brownout.h"
#define ST77XX_LIGHTGREY 0xC618
#include <FS.h>
#include <SD_MMC.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <TJpg_Decoder.h>
#include <U8g2_for_Adafruit_GFX.h>
#include "esp_camera.h"
#include "esp_err.h"
#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include <time.h>
#include <lwip/apps/sntp.h>

// ============================================================
// ПИНЫ КАМЕРЫ
// ============================================================
#define PWDN_GPIO_NUM  -1
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM  15
#define SIOD_GPIO_NUM  4
#define SIOC_GPIO_NUM  5
#define Y2_GPIO_NUM    11
#define Y3_GPIO_NUM    9
#define Y4_GPIO_NUM    8
#define Y5_GPIO_NUM    10
#define Y6_GPIO_NUM    12
#define Y7_GPIO_NUM    18
#define Y8_GPIO_NUM    17
#define Y9_GPIO_NUM    16
#define VSYNC_GPIO_NUM 6
#define HREF_GPIO_NUM  7
#define PCLK_GPIO_NUM  13

// ============================================================
// ПИНЫ SD-КАРТЫ (SD_MMC, 1-bit)
// ============================================================
#define SD_CLK 39
#define SD_CMD 38
#define SD_D0  40

// ============================================================
// ПИНЫ TFT-ДИСПЛЕЯ (HSPI)
// ============================================================
#define TFT_CS   21
#define TFT_DC   47
#define TFT_RST  43
#define TFT_MOSI 45
#define TFT_SCLK 46

// ============================================================
// ПИНЫ КНОПОК
// ============================================================
#define BTN_GND  41
#define BTN_UP   1
#define BTN_MID  2
#define BTN_DOWN 42

// ============================================================
// БАТАРЕЯ И NEOPIXEL
// ============================================================
#define BAT_ADC_PIN 14
#define NEOPIXEL_PIN 48

// ============================================================
// КОНСТАНТЫ ЭКРАНА
// ============================================================
const int SCREEN_WIDTH = 320;
const int SCREEN_HEIGHT = 240;
const int STATUS_BAR_H = 22;

const int VF_W = 320;
const int VF_H = 240;

const int ICON_SIZE = 76;
const int ICON_GAP = 10;
const int ICONS_COUNT = 3;

// ============================================================
// ВСПОМОГАТЕЛЬНАЯ ФУНКЦИЯ ДЛЯ ЦВЕТОВ (объявлена ВЫШЕ констант)
// ============================================================
constexpr uint16_t tft_color565_static(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

// ============================================================
// ЦВЕТА ТЁМНОЙ ТЕМЫ
// ============================================================
const uint16_t COLOR_BG_BLACK = 0x0000;
const uint16_t COLOR_CARD_DARK = tft_color565_static(28, 28, 30);
const uint16_t COLOR_ACCENT_BLUE = tft_color565_static(59, 130, 246);
const uint16_t COLOR_ACCENT_GREEN = tft_color565_static(34, 197, 94);
const uint16_t COLOR_ACCENT_YELLOW = tft_color565_static(234, 179, 8);
const uint16_t COLOR_ACCENT_ORANGE = tft_color565_static(249, 115, 22);
const uint16_t COLOR_ACCENT_RED = tft_color565_static(239, 68, 68);
const uint16_t COLOR_ACCENT_PURPLE = tft_color565_static(168, 85, 247);
const uint16_t COLOR_ACCENT_CYAN = tft_color565_static(34, 211, 238);

// ============================================================
// СОСТОЯНИЯ СИСТЕМЫ
// ============================================================
enum AppState {
  STATE_LOCKSCREEN,
  STATE_HOMESCREEN,
  STATE_CAMERA,
  STATE_CHAT,
  STATE_SETTINGS,
  STATE_SETTINGS_WIFI,
  STATE_SETTINGS_RGB,
  STATE_SETTINGS_LOCKSTYLE,
  STATE_SETTINGS_ABOUT,
  STATE_AP_MODE
};

// ============================================================
// ОБЪЕКТЫ
// ============================================================
SPIClass hspi(HSPI);
Adafruit_ST7789 tft = Adafruit_ST7789(&hspi, TFT_CS, TFT_DC, TFT_RST);
U8G2_FOR_ADAFRUIT_GFX u8g2_display;
Preferences prefs;
WebServer server(80);
DNSServer dnsServer;

// ============================================================
// ГЛОБАЛЬНЫЕ ПЕРЕМЕННЫЕ
// ============================================================
AppState currentState = STATE_LOCKSCREEN;
int homeSelection = 0;
int settingsSelection = 0;

bool sdMounted = false;
bool wifiConnected = false;
bool cameraOn = false;
bool apModeActive = false;
bool ecoMode = false;

String wifiSSID = "";
String wifiPass = "";
String apiUrl = "";
String apiKey = "";
String apiModel = "gpt-4o-mini";
String lockScreenPath = "";
String currentChatAnswer = "";

int currentPage = 0;
int totalPages = 1;
int archiveIndex = 0;
int maxArchiveIndex = 0;

unsigned long lastNtpSync = 0;
unsigned long lastLockAnimation = 0;
File lockAnimFile;
bool lockAnimActive = false;

// Файловый менеджер для выбора заставки
int fileMgrSelection = 0;
String fileMgrList[64];
int fileMgrCount = 0;

// RGB подсветка
int rgbMode = 0; // 0=выкл, 1=белый, 2=красный, 3=зелёный, 4=синий, 5=жёлтый, 6=фиолетовый, 7=бирюза, 8=радуга, 9=строб, 10=дыхание
unsigned long lastRgbUpdate = 0;

// ============================================================
// ПЕРЕКЛЮЧЕНИЕ ЭКРАНА
// ============================================================
void switchState(AppState newState);

// ============================================================
// ИНИЦИАЛИЗАЦИЯ КАМЕРЫ
// ============================================================
esp_err_t initCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 10000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = FRAMESIZE_QVGA;
  config.jpeg_quality = 12;
  config.fb_location = CAMERA_FB_IN_DRAM;
  config.fb_count = 1;
  config.grab_mode = CAMERA_GRAB_LATEST;

  esp_err_t err = esp_camera_init(&config);
  if (err == ESP_OK) {
    sensor_t *s = esp_camera_sensor_get();
    if (s) {
      s->set_vflip(s, 1);
      s->set_hmirror(s, 0);
    }
    cameraOn = true;
  }
  return err;
}

// ============================================================
// ИНИЦИАЛИЗАЦИЯ SD-КАРТЫ
// ИСПРАВЛЕНО: убран лишний аргумент nullptr
// ============================================================
bool initSD() {
  SD_MMC.end();
  if (!SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0)) return false;
  const uint32_t freqs[] = {10000, 400};
  for (int i = 0; i < 2; i++) {
    if (SD_MMC.begin("/sdcard", true, false, freqs[i])) {
      if (SD_MMC.cardType() != CARD_NONE) return true;
      SD_MMC.end();
    }
    delay(200);
  }
  return false;
}

// ============================================================
// ЧТЕНИЕ НАПРЯЖЕНИЯ БАТАРЕИ (0-100%)
// ============================================================
int readBatteryPercent() {
  long sum = 0;
  for (int i = 0; i < 16; i++) {
    sum += analogRead(BAT_ADC_PIN);
    delayMicroseconds(200);
  }
  int avg = sum / 16;
  // Делитель 1:1 => Vbat = Vadc * 2
  float vbat = (avg * 3.3f * 2.0f) / 4095.0f;
  // Диапазон 3.2V (0%) .. 4.2V (100%)
  if (vbat <= 3.2f) return 0;
  if (vbat >= 4.2f) return 100;
  return (int)((vbat - 3.2f) * 100.0f);
}

// ============================================================
// СИНХРОНИЗАЦИЯ ВРЕМЕНИ ПО NTP
// ============================================================
void syncTime() {
  configTime(3 * 3600, 0, "pool.ntp.org", "time.nist.gov");
  lastNtpSync = millis();
}

String getTimeString() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo, 100)) {
    return "--:--";
  }
  char buf[6];
  snprintf(buf, sizeof(buf), "%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
  return String(buf);
}

// ============================================================
// ПОДКЛЮЧЕНИЕ К WI-FI (2 попытки по 20 секунд)
// ============================================================
bool connectWiFi() {
  if (wifiSSID.length() == 0) return false;
  WiFi.mode(WIFI_STA);
  WiFi.setTxPower(WIFI_POWER_8_5dBm); // Минимальный стартовый ток, чтобы не было просадки
  WiFi.setSleep(false);

  WiFi.disconnect();
  delay(100);
  for (int attempt = 0; attempt < 2; attempt++) {
    WiFi.begin(wifiSSID.c_str(), wifiPass.c_str());
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
      delay(100);
    }
    if (WiFi.status() == WL_CONNECTED) return true;
    WiFi.disconnect();
    delay(500);
  }
  return false;
}

// ============================================================
// ОТРИСОВКА СТАТУС-БАРА (время, Wi-Fi, батарея)
// ============================================================
void drawStatusBar() {
  tft.fillRect(0, 0, SCREEN_WIDTH, STATUS_BAR_H, COLOR_BG_BLACK);

  // ВРЕМЯ СЛЕВА - используется u8g2_font_10x20_t_cyrillic
  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(6, 17);
  u8g2_display.print(getTimeString());

  // Wi-Fi справа
  int wifiX = SCREEN_WIDTH - 70;
  int wifiY = 8;
  if (WiFi.status() == WL_CONNECTED) {
    for (int i = 0; i < 3; i++) {
      tft.drawCircle(wifiX, wifiY + 4, 3 + i * 3, ST77XX_GREEN);
    }
  } else {
    tft.drawCircle(wifiX, wifiY + 4, 3, ST77XX_RED);
    tft.drawCircle(wifiX, wifiY + 4, 6, ST77XX_RED);
    tft.drawCircle(wifiX, wifiY + 4, 9, ST77XX_RED);
    tft.drawLine(wifiX - 6, wifiY - 2, wifiX + 6, wifiY + 10, ST77XX_RED);
  }

  // Батарея
  int batX = SCREEN_WIDTH - 45;
  int batY = 5;
  int batW = 28;
  int batH = 12;
  int pct = readBatteryPercent();

  tft.drawRect(batX, batY, batW, batH, ST77XX_WHITE);
  tft.fillRect(batX + batW, batY + 3, 2, 6, ST77XX_WHITE);
  int fillW = (batW - 4) * pct / 100;
  uint16_t batColor = pct < 20 ? ST77XX_RED : (pct < 50 ? ST77XX_YELLOW : ST77XX_GREEN);
  tft.fillRect(batX + 2, batY + 2, fillW, batH - 4, batColor);

  // Процент батареи - используется u8g2_font_6x13_t_cyrillic
  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
  u8g2_display.setCursor(batX + 6, batY + 10);
  u8g2_display.print(pct);
}

// ============================================================
// ЭКРАН БЛОКИРОВКИ
// ============================================================
void openLockAnim() {
  if (lockAnimFile) {
    lockAnimFile.close();
  }
  lockAnimActive = false;

  if (lockScreenPath.length() == 0) return;
  if (!sdMounted) return;

  File f = SD_MMC.open(lockScreenPath);
  if (!f) return;

  String name = lockScreenPath;
  if (name.endsWith(".mjpeg") || name.endsWith(".MJPEG")) {
    lockAnimFile = f;
    lockAnimActive = true;
  } else {
    // JPG-файл: показать один раз
    lockAnimFile = f;
    lockAnimActive = false;
  }
}

void drawLockscreen() {
  tft.fillScreen(COLOR_BG_BLACK);

  if (lockScreenPath.length() > 0 && sdMounted) {
    File f = SD_MMC.open(lockScreenPath);
    if (f) {
      if (lockScreenPath.endsWith(".mjpeg") || lockScreenPath.endsWith(".MJPEG")) {
        // Анимация воспроизводится в loop
        openLockAnim();
        f.close();
      } else {
        // ИСПРАВЛЕНО: читаем JPG в буфер памяти
        size_t fileSize = f.size();
        uint8_t* buf = (uint8_t*)ps_malloc(fileSize);
        if (!buf) {
          buf = (uint8_t*)malloc(fileSize);
        }
        
        if (buf) {
          f.read(buf, fileSize);
          f.close();
          
          TJpgDec.setSwapBytes(true);
          TJpgDec.drawJpg(0, 0, buf, fileSize);
          free(buf);
        } else {
          f.close();
          // Не удалось выделить память
          u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
          u8g2_display.setForegroundColor(ST77XX_WHITE);
          u8g2_display.setCursor(60, 115);
          u8g2_display.print("Нажмите среднюю");
          u8g2_display.setCursor(85, 135);
          u8g2_display.print("кнопку");
        }
      }
    } else {
      // Файл не найден
      tft.fillScreen(COLOR_BG_BLACK);
      u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
      u8g2_display.setForegroundColor(ST77XX_WHITE);
      u8g2_display.setCursor(60, 115);
      u8g2_display.print("Нажмите среднюю");
      u8g2_display.setCursor(85, 135);
      u8g2_display.print("кнопку");
    }
  } else {
    // Нет заставки
    u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
    u8g2_display.setForegroundColor(ST77XX_WHITE);
    u8g2_display.setCursor(60, 115);
    u8g2_display.print("Нажмите среднюю");
    u8g2_display.setCursor(85, 135);
    u8g2_display.print("кнопку");
  }
}

void updateLockAnimation() {
  if (!lockAnimActive || !lockAnimFile) return;

  if (millis() - lastLockAnimation < 40) return;
  lastLockAnimation = millis();

  // Найти начало следующего JPEG-кадра (FF D8 ... FF D9)
  uint8_t header[2];
  bool foundStart = false;

  // Ищем маркер начала FFD8
  while (lockAnimFile.available() > 2) {
    lockAnimFile.read(header, 2);
    if (header[0] == 0xFF && header[1] == 0xD8) {
      foundStart = true;
      break;
    }
  }

  if (!foundStart) {
    // Конец файла - зацикливаем
    lockAnimFile.seek(0);
    while (lockAnimFile.available() > 2) {
      lockAnimFile.read(header, 2);
      if (header[0] == 0xFF && header[1] == 0xD8) {
        foundStart = true;
        break;
      }
    }
    if (!foundStart) {
      lockAnimActive = false;
      lockAnimFile.close();
      return;
    }
  }

  // Считываем весь JPEG-кадр
  size_t bufSize = 64 * 1024;
  uint8_t* buf = (uint8_t*)ps_malloc(bufSize);
  if (!buf) {
    buf = (uint8_t*)malloc(bufSize);
  }
  if (!buf) return;

  buf[0] = 0xFF;
  buf[1] = 0xD8;
  size_t pos = 2;

  while (pos < bufSize && lockAnimFile.available()) {
    uint8_t b = lockAnimFile.read();
    buf[pos++] = b;
    if (pos >= 2 && buf[pos - 2] == 0xFF && buf[pos - 1] == 0xD9) {
      break;
    }
  }

  TJpgDec.setSwapBytes(true);
  TJpgDec.drawJpg(0, 0, buf, pos);
  free(buf);
}

// ============================================================
// ГЛАВНЫЙ ЭКРАН (3 иконки)
// ============================================================
void drawIconCamera(int x, int y, bool selected) {
  tft.fillRoundRect(x, y, ICON_SIZE, ICON_SIZE, 18, tft_color565_static(34, 34, 34));
  if (selected) {
    tft.drawRoundRect(x - 2, y - 2, ICON_SIZE + 4, ICON_SIZE + 4, 20, ST77XX_WHITE);
  }
  int cx = x + ICON_SIZE / 2;
  int cy = y + ICON_SIZE / 2;
  // Объектив
  tft.drawCircle(cx, cy, 22, ST77XX_LIGHTGREY);
  tft.drawCircle(cx, cy, 16, ST77XX_LIGHTGREY);
  tft.fillCircle(cx, cy, 10, tft_color565_static(80, 80, 80));
  // Блик
  tft.fillCircle(cx + 10, cy - 12, 3, ST77XX_WHITE);
  // Индикатор
  tft.fillCircle(x + ICON_SIZE - 12, y + 12, 4, ST77XX_ORANGE);
}

void drawIconChat(int x, int y, bool selected) {
  tft.fillRoundRect(x, y, ICON_SIZE, ICON_SIZE, 18, tft_color565_static(24, 24, 24));
  tft.drawRoundRect(x, y, ICON_SIZE, ICON_SIZE, 18, tft_color565_static(60, 60, 60));
  if (selected) {
    tft.drawRoundRect(x - 2, y - 2, ICON_SIZE + 4, ICON_SIZE + 4, 20, ST77XX_WHITE);
  }
  int cx = x + ICON_SIZE / 2;
  int cy = y + ICON_SIZE / 2;
  // Четырёхлучевая звезда Gemini
  tft.fillRect(cx - 2, cy - 18, 4, 36, ST77XX_RED);
  tft.fillRect(cx - 18, cy - 2, 36, 4, ST77XX_BLUE);
  tft.fillRect(cx - 2, cy - 12, 4, 24, ST77XX_YELLOW);
  tft.fillRect(cx - 12, cy - 2, 24, 4, ST77XX_GREEN);
}

void drawIconSettings(int x, int y, bool selected) {
  tft.fillRoundRect(x, y, ICON_SIZE, ICON_SIZE, 18, tft_color565_static(110, 112, 117));
  if (selected) {
    tft.drawRoundRect(x - 2, y - 2, ICON_SIZE + 4, ICON_SIZE + 4, 20, ST77XX_WHITE);
  }
  int cx = x + ICON_SIZE / 2;
  int cy = y + ICON_SIZE / 2;
  // Шестерёнка
  for (int i = 0; i < 8; i++) {
    float a = i * 2 * PI / 8;
    int x1 = cx + cos(a) * 18;
    int y1 = cy + sin(a) * 18;
    int x2 = cx + cos(a) * 24;
    int y2 = cy + sin(a) * 24;
    tft.drawLine(x1, y1, x2, y2, ST77XX_WHITE);
    tft.fillCircle(x2, y2, 3, ST77XX_WHITE);
  }
  tft.fillCircle(cx, cy, 12, ST77XX_WHITE);
  tft.fillCircle(cx, cy, 6, tft_color565_static(110, 112, 117));
}

void drawHomescreen() {
  tft.fillScreen(COLOR_BG_BLACK);
  drawStatusBar();

  int totalW = ICONS_COUNT * ICON_SIZE + (ICONS_COUNT - 1) * ICON_GAP;
  int startX = (SCREEN_WIDTH - totalW) / 2;
  int startY = STATUS_BAR_H + 25;

  for (int i = 0; i < ICONS_COUNT; i++) {
    int x = startX + i * (ICON_SIZE + ICON_GAP);
    int y = startY;
    if (i == 0) drawIconCamera(x, y, homeSelection == i);
    else if (i == 1) drawIconChat(x, y, homeSelection == i);
    else if (i == 2) drawIconSettings(x, y, homeSelection == i);
  }

  // Подписи - используется u8g2_font_6x13_t_cyrillic
  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  int labelY = startY + ICON_SIZE + 18;

  u8g2_display.setCursor(startX + 15, labelY);
  u8g2_display.print("Камера");

  u8g2_display.setCursor(startX + ICON_SIZE + ICON_GAP + 18, labelY);
  u8g2_display.print("ИИ-чат");

  u8g2_display.setCursor(startX + 2 * (ICON_SIZE + ICON_GAP) + 5, labelY);
  u8g2_display.print("Настройки");
}

// ============================================================
// КАМЕРА (видоискатель)
// ============================================================
void drawCameraViewfinder() {
  // Видоискатель на весь экран (без статус-бара)
}

void updateCameraFrame() {
  if (!cameraOn) return;
  camera_fb_t *fb = esp_camera_fb_get();
  if (fb) {
    TJpgDec.setSwapBytes(false);
    TJpgDec.drawJpg(0, 0, fb->buf, fb->len);
    esp_camera_fb_return(fb);
  }
  // Зелёная рамка прицела
  int cx = SCREEN_WIDTH / 2;
  int cy = SCREEN_HEIGHT / 2;
  int cs = 20;
  tft.drawLine(cx - cs, cy - cs, cx - cs + 12, cy - cs, ST77XX_GREEN);
  tft.drawLine(cx - cs, cy - cs, cx - cs, cy - cs + 12, ST77XX_GREEN);
  tft.drawLine(cx + cs, cy - cs, cx + cs - 12, cy - cs, ST77XX_GREEN);
  tft.drawLine(cx + cs, cy - cs, cx + cs, cy - cs + 12, ST77XX_GREEN);
  tft.drawLine(cx - cs, cy + cs, cx - cs + 12, cy + cs, ST77XX_GREEN);
  tft.drawLine(cx - cs, cy + cs, cx - cs, cy + cs - 12, ST77XX_GREEN);
  tft.drawLine(cx + cs, cy + cs, cx + cs - 12, cy + cs, ST77XX_GREEN);
  tft.drawLine(cx + cs, cy + cs, cx + cs, cy + cs - 12, ST77XX_GREEN);
  tft.drawLine(cx - 5, cy, cx + 5, cy, ST77XX_GREEN);
  tft.drawLine(cx, cy - 5, cx, cy + 5, ST77XX_GREEN);
}

void takePhotoAndSwitchToChat() {
  if (!cameraOn) {
    switchState(STATE_CHAT);
    return;
  }

  // Максимальное качество
  sensor_t *s = esp_camera_sensor_get();
  if (s) {
    s->set_framesize(s, FRAMESIZE_VGA);
    s->set_quality(s, 10);
  }
  delay(300);

  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) {
    switchState(STATE_CHAT);
    return;
  }

  // ИСПРАВЛЕНО: удалён первый лишний вызов esp_camera_fb_return(fb)
  // Копируем данные во временный буфер
  uint8_t* tempBuf = (uint8_t*)ps_malloc(fb->len);
  if (!tempBuf) tempBuf = (uint8_t*)malloc(fb->len);
  size_t tempLen = 0;
  if (tempBuf) {
    memcpy(tempBuf, fb->buf, fb->len);
    tempLen = fb->len;
  }
  esp_camera_fb_return(fb); // Только один вызов после memcpy

  // Немедленно выключаем камеру
  esp_camera_deinit();
  cameraOn = false;

  // Отправляем в API и переходим в чат
  if (tempBuf && tempLen > 0) {
    // Формируем запрос синхронно
    String base64Image = base64::encode(tempBuf, tempLen);
    free(tempBuf);

    String prompt = "Реши задачу с фото кратко и по шагам.";
    String payload = "{\"model\":\"" + apiModel + "\",\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"" + prompt + "\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64," + base64Image + "\"}}]}],\"max_tokens\":1000}";

    base64Image = "";

    HTTPClient http;
    http.setReuse(false);
    http.setTimeout(60000);
    WiFiClientSecure sec;
    sec.setInsecure();
    WiFiClient plain;
    WiFiClient* cli = apiUrl.startsWith("https") ? (WiFiClient*)&sec : (WiFiClient*)&plain;

    String answer = "Ошибка запроса";
    if (http.begin(*cli, apiUrl)) {
      http.addHeader("Content-Type", "application/json");
      http.addHeader("Authorization", "Bearer " + apiKey);
      int code = http.POST(payload);
      if (code == 200) {
        String body = http.getString();
        int start = body.indexOf("\"content\":\"");
        if (start != -1) {
          start += 11;
          int end = body.indexOf("\"", start);
          while (end != -1 && body.charAt(end - 1) == '\\') {
            end = body.indexOf("\"", end + 1);
          }
          if (end != -1) {
            answer = body.substring(start, end);
            answer.replace("\\n", "\n");
            answer.replace("\\\"", "\"");
          }
        }
      } else {
        answer = "Ошибка HTTP " + String(code);
      }
      http.end();
    }
    payload = "";

    // Сохраняем на SD
    if (sdMounted) {
      if (!SD_MMC.exists("/history")) SD_MMC.mkdir("/history");
      // Ищем следующий индекс
      int idx = 1;
      File root = SD_MMC.open("/history");
      if (root) {
        while (File f = root.openNextFile()) {
          String n = f.name();
          f.close();
          if (n.indexOf("ans_") >= 0) {
            int p = n.lastIndexOf('.');
            int s2 = n.indexOf("ans_") + 4;
            if (p > s2) {
              int v = n.substring(s2, p).toInt();
              if (v >= idx) idx = v + 1;
            }
          }
        }
        root.close();
      }
      File af = SD_MMC.open("/history/ans_" + String(idx) + ".txt", FILE_WRITE);
      if (af) { af.print(answer); af.close(); }
      archiveIndex = idx;
      maxArchiveIndex = idx;
    }

    currentChatAnswer = answer;
  } else {
    currentChatAnswer = "Ошибка съёмки.";
    if (tempBuf) free(tempBuf);
  }

  switchState(STATE_CHAT);
}

// ============================================================
// ИИ-ЧАТ (просмотр ответа)
// ============================================================
int countChatLines(const String& text) {
  int lines = 1;
  for (size_t i = 0; i < text.length(); i++) {
    if (text[i] == '\n') lines++;
  }
  return lines;
}

String getChatPage(const String& text, int page) {
  const int LPP = 18;
  int startLine = page * LPP;
  int endLine = startLine + LPP;
  String out;
  int line = 0;
  bool want = (line >= startLine && line < endLine);

  for (size_t i = 0; i < text.length(); i++) {
    char c = text[i];
    if (c == '\n') {
      if (want) out += c;
      line++;
      if (line >= endLine) break;
      want = (line >= startLine && line < endLine);
    } else {
      if (want) out += c;
    }
  }
  return out;
}

void drawChatScreen() {
  tft.fillScreen(COLOR_BG_BLACK);
  drawStatusBar();

  // Полоска с номером страницы и записи
  tft.fillRect(0, STATUS_BAR_H, SCREEN_WIDTH, 16, tft_color565_static(30, 30, 32));
  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_LIGHTGREY);

  String pageInfo = "Стр. " + String(currentPage + 1) + "/" + String(totalPages);
  u8g2_display.setCursor(6, STATUS_BAR_H + 12);
  u8g2_display.print(pageInfo);

  String recInfo = "#" + String(archiveIndex);
  u8g2_display.setCursor(SCREEN_WIDTH - 50, STATUS_BAR_H + 12);
  u8g2_display.print(recInfo);

  // Скроллбар справа
  int barX = SCREEN_WIDTH - 4;
  int barY = STATUS_BAR_H + 20;
  int barH = SCREEN_HEIGHT - barY - 4;
  tft.fillRect(barX, barY, 2, barH, tft_color565_static(60, 60, 60));
  if (totalPages > 1) {
    int th = max(20, barH / totalPages);
    int ty = barY + (currentPage * (barH - th)) / (totalPages - 1);
    tft.fillRect(barX, ty, 2, th, ST77XX_WHITE);
  }

  // Текст - используется u8g2_font_6x13_t_cyrillic
  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(6, STATUS_BAR_H + 32);
  String page = getChatPage(currentChatAnswer, currentPage);
  u8g2_display.print(page);

  // Подсказка внизу
  tft.fillRect(0, SCREEN_HEIGHT - 14, SCREEN_WIDTH, 14, tft_color565_static(28, 28, 30));
  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_LIGHTGREY);
  u8g2_display.setCursor(6, SCREEN_HEIGHT - 4);
  u8g2_display.print("Ср:назад | Вверх/Вниз:листать");
}

String loadAnswerFromSD(int index) {
  if (!sdMounted) return "SD-карта недоступна.";
  String path = "/history/ans_" + String(index) + ".txt";
  File f = SD_MMC.open(path);
  if (!f) return "Запись не найдена.";
  String content = f.readString();
  f.close();
  return content.length() > 0 ? content : "Пустая запись.";
}

// ============================================================
// НАСТРОЙКИ - ГЛАВНОЕ МЕНЮ
// ============================================================
void drawSettingsMenuItem(int y, uint16_t bgColor, const String& icon, const String& label, const String& right, bool selected) {
  int x = 8;
  int w = SCREEN_WIDTH - 16;
  int h = 44;
  tft.fillRoundRect(x, y, w, h, 10, bgColor);
  if (selected) {
    tft.drawRoundRect(x - 1, y - 1, w + 2, h + 2, 10, ST77XX_WHITE);
  }

  // Иконка слева (цветной квадрат)
  int iconX = x + 8;
  int iconY = y + 8;
  int iconS = 28;
  tft.fillRoundRect(iconX, iconY, iconS, iconS, 6, bgColor);

  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(iconX + 8, iconY + 20);
  u8g2_display.print(icon);

  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(iconX + iconS + 10, y + 20);
  u8g2_display.print(label);

  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_LIGHTGREY);
  u8g2_display.setCursor(x + w - 60, y + 20);
  u8g2_display.print(right);

  // Стрелка >
  tft.drawLine(x + w - 12, y + h / 2 - 4, x + w - 8, y + h / 2, ST77XX_LIGHTGREY);
  tft.drawLine(x + w - 8, y + h / 2, x + w - 12, y + h / 2 + 4, ST77XX_LIGHTGREY);
}

void drawSettingsScreen() {
  tft.fillScreen(COLOR_BG_BLACK);
  drawStatusBar();

  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(10, STATUS_BAR_H + 25);
  u8g2_display.print("Настройки");

  int y = STATUS_BAR_H + 40;
  int spacing = 50;

  String items[][4] = {
    {"W", "Wi-Fi и API", wifiConnected ? "Вкл." : "Откл.", ""},
    {"S", "RGB подсветка", "", ""},
    {"L", "Стиль блокировки", "", ""},
    {"B", "Эконом-режим", ecoMode ? "Вкл" : "Выкл", ""},
    {"i", "О системе", "", ""}
  };
  uint16_t colors[] = {
    COLOR_ACCENT_BLUE, COLOR_ACCENT_YELLOW, COLOR_ACCENT_ORANGE,
    COLOR_ACCENT_GREEN, tft_color565_static(120, 120, 125)
  };

  for (int i = 0; i < 5; i++) {
    drawSettingsMenuItem(y + i * spacing, colors[i], items[i][0], items[i][1], items[i][2], settingsSelection == i);
  }
}

// ============================================================
// НАСТРОЙКИ - РЕЖИМ ТОЧКИ ДОСТУПА
// ============================================================
void startAPMode() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP("ESP32-AI-Setup", "12345678");
  IPAddress ip(192, 168, 4, 1);
  WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0));
  delay(100);
  dnsServer.start(53, "*", WiFi.softAPIP());

  server.on("/", []() {
    String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'>";
    html += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
    html += "<title>ESP32 AI Setup</title></head><body>";
    html += "<h1>Настройка ESP32-AI</h1>";
    html += "<form method='POST' action='/save'>";
    html += "<label>SSID Wi-Fi:</label><br>";
    html += "<input type='text' name='ssid' value='" + wifiSSID + "'><br><br>";
    html += "<label>Пароль Wi-Fi:</label><br>";
    html += "<input type='password' name='pass'><br><br>";
    html += "<label>URL API:</label><br>";
    html += "<input type='text' name='url' value='" + apiUrl + "'><br><br>";
    html += "<label>API-ключ:</label><br>";
    html += "<input type='password' name='key'><br><br>";
    html += "<label>Модель:</label><br>";
    html += "<input type='text' name='model' value='" + apiModel + "'><br><br>";
    html += "<input type='submit' value='Сохранить'>";
    html += "</form></body></html>";
    server.send(200, "text/html", html);
  });

  server.on("/save", HTTP_POST, []() {
    String newSSID = server.arg("ssid");
    String newPass = server.arg("pass");
    String newURL = server.arg("url");
    String newKey = server.arg("key");
    String newModel = server.arg("model");

    prefs.begin("ai_config", false);
    if (newSSID.length() > 0) prefs.putString("ssid", newSSID);
    if (newPass.length() > 0) prefs.putString("pass", newPass);
    if (newURL.length() > 0) prefs.putString("url", newURL);
    if (newKey.length() > 0) prefs.putString("key", newKey);
    if (newModel.length() > 0) prefs.putString("model", newModel);
    prefs.end();

    server.send(200, "text/html", "<h1>Сохранено. Перезагрузка...</h1>");
    delay(1000);
    ESP.restart();
  });

  server.onNotFound([]() {
    server.sendHeader("Location", "http://192.168.4.1/", true);
    server.send(302, "text/plain", "");
  });

  server.begin();
  apModeActive = true;
}

void drawAPModeScreen() {
  tft.fillScreen(COLOR_BG_BLACK);
  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_YELLOW);
  u8g2_display.setCursor(50, 30);
  u8g2_display.print("Режим настройки");

  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_CYAN);
  u8g2_display.setCursor(10, 70);
  u8g2_display.print("SSID:");
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(10, 90);
  u8g2_display.print("ESP32-AI-Setup");

  u8g2_display.setForegroundColor(ST77XX_CYAN);
  u8g2_display.setCursor(10, 120);
  u8g2_display.print("Пароль:");
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(10, 140);
  u8g2_display.print("12345678");

  u8g2_display.setForegroundColor(ST77XX_CYAN);
  u8g2_display.setCursor(10, 170);
  u8g2_display.print("Адрес:");
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(10, 190);
  u8g2_display.print("192.168.4.1");
}

// ============================================================
// НАСТРОЙКИ - RGB
// ============================================================
void setRgbColor(int mode) {
  rgbMode = mode;
  switch (mode) {
    case 0: neopixelWrite(NEOPIXEL_PIN, 0, 0, 0); break;
    case 1: neopixelWrite(NEOPIXEL_PIN, 255, 255, 255); break;
    case 2: neopixelWrite(NEOPIXEL_PIN, 255, 0, 0); break;
    case 3: neopixelWrite(NEOPIXEL_PIN, 0, 255, 0); break;
    case 4: neopixelWrite(NEOPIXEL_PIN, 0, 0, 255); break;
    case 5: neopixelWrite(NEOPIXEL_PIN, 255, 255, 0); break;
    case 6: neopixelWrite(NEOPIXEL_PIN, 255, 0, 255); break;
    case 7: neopixelWrite(NEOPIXEL_PIN, 0, 255, 255); break;
  }
}

void updateRgbAnimation() {
  if (rgbMode < 8) return;
  unsigned long now = millis();

  if (rgbMode == 8) {
    // Радуга
    if (now - lastRgbUpdate < 50) return;
    lastRgbUpdate = now;
    static int hue = 0;
    hue = (hue + 5) % 360;
    float h = hue / 60.0f;
    int i = (int)h;
    float f = h - i;
    int q = (int)(255 * (1 - f));
    int t = (int)(255 * f);
    int r = 0, g = 0, b = 0;
    switch (i % 6) {
      case 0: r = 255; g = t; b = 0; break;
      case 1: r = q; g = 255; b = 0; break;
      case 2: r = 0; g = 255; b = t; break;
      case 3: r = 0; g = q; b = 255; break;
      case 4: r = t; g = 0; b = 255; break;
      case 5: r = 255; g = 0; b = q; break;
    }
    neopixelWrite(NEOPIXEL_PIN, r, g, b);
  } else if (rgbMode == 9) {
    // Стробоскоп
    if (now - lastRgbUpdate < 100) return;
    lastRgbUpdate = now;
    static bool on = false;
    on = !on;
    neopixelWrite(NEOPIXEL_PIN, on ? 255 : 0, on ? 255 : 0, on ? 255 : 0);
  } else if (rgbMode == 10) {
    // Дыхание
    if (now - lastRgbUpdate < 30) return;
    lastRgbUpdate = now;
    static int breath = 0;
    static int dir = 1;
    breath += dir;
    if (breath >= 255) dir = -1;
    if (breath <= 0) dir = 1;
    neopixelWrite(NEOPIXEL_PIN, breath, breath / 2, 0);
  }
}

void drawRgbScreen() {
  tft.fillScreen(COLOR_BG_BLACK);
  drawStatusBar();

  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(10, STATUS_BAR_H + 25);
  u8g2_display.print("RGB подсветка");

  const char* names[] = {"Выкл", "Белый", "Красный", "Зелёный", "Синий", "Жёлтый", "Фиолет.", "Бирюза", "Радуга", "Стробоск", "Дыхание"};
  int y = STATUS_BAR_H + 40;
  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);

  for (int i = 0; i < 11; i++) {
    tft.fillRect(10, y + i * 18, 8, 8,
      i == 0 ? COLOR_BG_BLACK :
      i == 1 ? ST77XX_WHITE :
      i == 2 ? ST77XX_RED :
      i == 3 ? ST77XX_GREEN :
      i == 4 ? ST77XX_BLUE :
      i == 5 ? ST77XX_YELLOW :
      i == 6 ? COLOR_ACCENT_PURPLE :
      i == 7 ? COLOR_ACCENT_CYAN :
      i == 8 ? ST77XX_MAGENTA :
      i == 9 ? ST77XX_LIGHTGREY : ST77XX_ORANGE
    );

    u8g2_display.setForegroundColor(settingsSelection == i ? ST77XX_WHITE : ST77XX_LIGHTGREY);
    u8g2_display.setCursor(24, y + i * 18 + 10);
    u8g2_display.print(names[i]);

    if (i == rgbMode) {
      u8g2_display.setCursor(SCREEN_WIDTH - 30, y + i * 18 + 10);
      u8g2_display.print("*");
    }
  }
}

// ============================================================
// НАСТРОЙКИ - ВЫБОР ЗАСТАВКИ
// ============================================================
void loadLockFiles() {
  fileMgrCount = 0;
  if (!sdMounted) return;
  if (!SD_MMC.exists("/lock screen")) return;

  File root = SD_MMC.open("/lock screen");
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    return;
  }

  while (File f = root.openNextFile()) {
    if (fileMgrCount >= 64) { f.close(); break; }
    String name = f.name();
    if (name.endsWith(".jpg") || name.endsWith(".JPG") ||
        name.endsWith(".mjpeg") || name.endsWith(".MJPEG")) {
      fileMgrList[fileMgrCount] = "/lock screen/" + name.substring(name.lastIndexOf('/') + 1);
      fileMgrCount++;
    }
    f.close();
  }
  root.close();
}

void drawLockStyleScreen() {
  tft.fillScreen(COLOR_BG_BLACK);
  drawStatusBar();

  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(10, STATUS_BAR_H + 25);
  u8g2_display.print("Стиль блокировки");

  if (fileMgrCount == 0) {
    u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2_display.setForegroundColor(ST77XX_LIGHTGREY);
    u8g2_display.setCursor(20, 120);
    u8g2_display.print("Папка /lock screen");
    u8g2_display.setCursor(20, 140);
    u8g2_display.print("пуста или SD недоступна");
    return;
  }

  int visible = 8;
  int startY = STATUS_BAR_H + 42;
  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);

  int offset = max(0, fileMgrSelection - visible + 1);
  for (int i = 0; i < visible && (offset + i) < fileMgrCount; i++) {
    int idx = offset + i;
    int y = startY + i * 20;
    if (idx == fileMgrSelection) {
      tft.fillRect(0, y, SCREEN_WIDTH, 18, tft_color565_static(40, 40, 44));
    }
    tft.fillRoundRect(8, y + 2, 12, 12, 2, tft_color565_static(245, 184, 0));
    u8g2_display.setForegroundColor(ST77XX_WHITE);
    u8g2_display.setCursor(26, y + 13);
    String name = fileMgrList[idx];
    name = name.substring(name.lastIndexOf('/') + 1);
    u8g2_display.print(name);
    u8g2_display.setCursor(SCREEN_WIDTH - 12, y + 13);
    u8g2_display.print(">");
  }
}

// ============================================================
// НАСТРОЙКИ - О СИСТЕМЕ
// ============================================================
void drawAboutScreen() {
  tft.fillScreen(COLOR_BG_BLACK);
  drawStatusBar();

  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_WHITE);
  u8g2_display.setCursor(10, STATUS_BAR_H + 25);
  u8g2_display.print("О системе");

  u8g2_display.setFont(u8g2_font_6x13_t_cyrillic);
  int y = STATUS_BAR_H + 50;
  int spacing = 18;

  u8g2_display.setCursor(10, y);
  u8g2_display.print("Прошивка: v1.0 HyperOS");

  y += spacing;
  u8g2_display.setCursor(10, y);
  u8g2_display.print("IP: " + String(WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "---"));

  y += spacing;
  u8g2_display.setCursor(10, y);
  uint32_t freeHeap = ESP.getFreeHeap();
  u8g2_display.print("Своб. память: " + String(freeHeap / 1024) + " КБ");

  y += spacing;
  u8g2_display.setCursor(10, y);
  u8g2_display.print("SD: " + String(sdMounted ? "OK" : "нет карты"));

  if (sdMounted) {
    y += spacing;
    uint64_t cardSize = SD_MMC.cardSize() / (1024 * 1024);
    u8g2_display.setCursor(10, y);
    u8g2_display.print("SD размер: " + String(cardSize) + " МБ");
  }

  y += spacing;
  u8g2_display.setCursor(10, y);
  u8g2_display.print("Wi-Fi: " + String(WiFi.status() == WL_CONNECTED ? "подключен" : "отключен"));

  y += spacing;
  u8g2_display.setCursor(10, y);
  int pct = readBatteryPercent();
  u8g2_display.print("Батарея: " + String(pct) + "%");
}

// ============================================================
// ПЕРЕКЛЮЧЕНИЕ СОСТОЯНИЙ
// ============================================================
void switchState(AppState newState) {
  // При выходе из камеры - выключаем её
  if (currentState == STATE_CAMERA && newState != STATE_CAMERA) {
    if (cameraOn) {
      esp_camera_deinit();
      cameraOn = false;
    }
  }

  currentState = newState;

  switch (newState) {
    case STATE_LOCKSCREEN:
      drawLockscreen();
      break;
    case STATE_HOMESCREEN:
      drawHomescreen();
      break;
    case STATE_CAMERA:
      if (!cameraOn) {
        if (initCamera() != ESP_OK) {
          switchState(STATE_HOMESCREEN);
          return;
        }
      }
      tft.fillScreen(COLOR_BG_BLACK);
      break;
        case STATE_CHAT: {
      if (currentChatAnswer.length() == 0) {
        currentChatAnswer = loadAnswerFromSD(archiveIndex > 0 ? archiveIndex : 1);
      }
      int lines = countChatLines(currentChatAnswer);
      totalPages = max(1, (lines + 17) / 18);
      if (currentPage >= totalPages) currentPage = totalPages - 1;
      drawChatScreen();
      break;
    }

    case STATE_SETTINGS:
      drawSettingsScreen();
      break;
    case STATE_SETTINGS_WIFI:
      startAPMode();
      drawAPModeScreen();
      break;
    case STATE_SETTINGS_RGB:
      settingsSelection = rgbMode;
      drawRgbScreen();
      break;
    case STATE_SETTINGS_LOCKSTYLE:
      loadLockFiles();
      fileMgrSelection = 0;
      drawLockStyleScreen();
      break;
    case STATE_SETTINGS_ABOUT:
      drawAboutScreen();
      break;
  }
}

// ============================================================
// ОБРАБОТКА КНОПОК
// ИСПРАВЛЕНО: добавлены обработчики удержания upHeld
// ============================================================
void handleButtons() {
  static unsigned long lastUp = 0, lastMid = 0, lastDown = 0;
  static unsigned long upPressTime = 0, downPressTime = 0;
  static bool upHeld = false, downHeld = false;

  bool upNow = digitalRead(BTN_UP) == LOW;
  bool midNow = digitalRead(BTN_MID) == LOW;
  bool downNow = digitalRead(BTN_DOWN) == LOW;
  unsigned long now = millis();

  // Удержание кнопок
  if (upNow) {
    if (upPressTime == 0) upPressTime = now;
    if (!upHeld && now - upPressTime > 800) {
      upHeld = true;
      
      // ИСПРАВЛЕНО: добавлены обработчики удержания для настроек
      if (currentState == STATE_CAMERA) {
        switchState(STATE_HOMESCREEN);
        return;
      } else if (currentState == STATE_CHAT) {
        switchState(STATE_HOMESCREEN);
        return;
      } else if (currentState == STATE_SETTINGS) {
        switchState(STATE_HOMESCREEN);
        return;
      } else if (currentState == STATE_SETTINGS_WIFI) {
        apModeActive = false;
        switchState(STATE_SETTINGS);
        return;
      } else if (currentState == STATE_SETTINGS_RGB) {
        switchState(STATE_SETTINGS);
        return;
      } else if (currentState == STATE_SETTINGS_LOCKSTYLE) {
        switchState(STATE_SETTINGS);
        return;
      } else if (currentState == STATE_SETTINGS_ABOUT) {
        switchState(STATE_SETTINGS);
        return;
      }
    }
  } else {
    upPressTime = 0;
    upHeld = false;
  }

  if (downNow) {
    if (downPressTime == 0) downPressTime = now;
  } else {
    downPressTime = 0;
  }

  // Клик ВВЕРХ
  if (upNow && now - lastUp > 250) {
    lastUp = now;
    switch (currentState) {
      case STATE_HOMESCREEN:
        homeSelection = (homeSelection - 1 + ICONS_COUNT) % ICONS_COUNT;
        drawHomescreen();
        break;
      case STATE_SETTINGS:
        settingsSelection = (settingsSelection - 1 + 5) % 5;
        drawSettingsScreen();
        break;
      case STATE_SETTINGS_RGB:
        settingsSelection = (settingsSelection - 1 + 11) % 11;
        setRgbColor(settingsSelection);
        drawRgbScreen();
        break;
      case STATE_SETTINGS_LOCKSTYLE:
        if (fileMgrCount > 0) {
          fileMgrSelection = (fileMgrSelection - 1 + fileMgrCount) % fileMgrCount;
          drawLockStyleScreen();
        }
        break;
      case STATE_CHAT:
        if (currentPage > 0) {
          currentPage--;
          drawChatScreen();
        }
        break;
    }
  }

  // Клик ВНИЗ
  if (downNow && now - lastDown > 250) {
    lastDown = now;
    switch (currentState) {
      case STATE_HOMESCREEN:
        homeSelection = (homeSelection + 1) % ICONS_COUNT;
        drawHomescreen();
        break;
      case STATE_SETTINGS:
        settingsSelection = (settingsSelection + 1) % 5;
        drawSettingsScreen();
        break;
      case STATE_SETTINGS_RGB:
        settingsSelection = (settingsSelection + 1) % 11;
        setRgbColor(settingsSelection);
        drawRgbScreen();
        break;
      case STATE_SETTINGS_LOCKSTYLE:
        if (fileMgrCount > 0) {
          fileMgrSelection = (fileMgrSelection + 1) % fileMgrCount;
          drawLockStyleScreen();
        }
        break;
      case STATE_CHAT:
        if (currentPage < totalPages - 1) {
          currentPage++;
          drawChatScreen();
        }
        break;
    }
  }

  // Клик СРЕДНЯЯ
  if (midNow && now - lastMid > 250) {
    lastMid = now;
    switch (currentState) {
      case STATE_LOCKSCREEN:
        switchState(STATE_HOMESCREEN);
        break;
      case STATE_HOMESCREEN:
        if (homeSelection == 0) switchState(STATE_CAMERA);
        else if (homeSelection == 1) switchState(STATE_CHAT);
        else if (homeSelection == 2) switchState(STATE_SETTINGS);
        break;
      case STATE_CAMERA:
        takePhotoAndSwitchToChat();
        break;
      case STATE_CHAT:
        switchState(STATE_HOMESCREEN);
        break;
      case STATE_SETTINGS:
        if (settingsSelection == 0) switchState(STATE_SETTINGS_WIFI);
        else if (settingsSelection == 1) switchState(STATE_SETTINGS_RGB);
        else if (settingsSelection == 2) switchState(STATE_SETTINGS_LOCKSTYLE);
        else if (settingsSelection == 3) {
          ecoMode = !ecoMode;
          prefs.begin("ai_config", false);
          prefs.putBool("eco", ecoMode);
          prefs.end();
          WiFi.setTxPower(ecoMode ? WIFI_POWER_11dBm : WIFI_POWER_17dBm);
          drawSettingsScreen();
        }
        else if (settingsSelection == 4) switchState(STATE_SETTINGS_ABOUT);
        break;
      case STATE_SETTINGS_RGB:
        // Выбор уже применён, возврат
        switchState(STATE_SETTINGS);
        break;
      case STATE_SETTINGS_LOCKSTYLE:
        if (fileMgrCount > 0) {
          lockScreenPath = fileMgrList[fileMgrSelection];
          prefs.begin("ai_config", false);
          prefs.putString("lockpath", lockScreenPath);
          prefs.end();
          switchState(STATE_SETTINGS);
        }
        break;
      case STATE_SETTINGS_ABOUT:
        switchState(STATE_SETTINGS);
        break;
      case STATE_AP_MODE:
        switchState(STATE_LOCKSCREEN);
        apModeActive = false;
        break;
    }
  }
}

// ============================================================
// CALLBACK ДЛЯ TJPG_DECODER
// ============================================================
bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
  if (x >= tft.width() || y >= tft.height()) return true;
  tft.drawRGBBitmap(x, y, bitmap, w, h);
  return true;
}

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(200);

  // Отключение brownout-детектора
  esp_brownout_disable();

  // Пины кнопок
  pinMode(BTN_GND, OUTPUT);
  digitalWrite(BTN_GND, LOW);
  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_MID, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(BAT_ADC_PIN, INPUT);
  analogReadResolution(12);

  // Дисплей
  hspi.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.init(240, 320);
  tft.setRotation(1);
  tft.fillScreen(COLOR_BG_BLACK);

  u8g2_display.begin(tft);

  // Декодер JPEG
  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  TJpgDec.setCallback(tft_output);

  u8g2_display.setFont(u8g2_font_10x20_t_cyrillic);
  u8g2_display.setForegroundColor(ST77XX_CYAN);
  u8g2_display.setCursor(40, 110);
  u8g2_display.print("Загрузка...");

  // SD
  sdMounted = initSD();
  Serial.print("SD: "); Serial.println(sdMounted ? "OK" : "FAIL");

  // Загрузка настроек
  prefs.begin("ai_config", false);
  wifiSSID = prefs.getString("ssid", "");
  wifiPass = prefs.getString("pass", "");
  apiUrl = prefs.getString("url", "");
  apiKey = prefs.getString("key", "");
  apiModel = prefs.getString("model", "gpt-4o-mini");
  lockScreenPath = prefs.getString("lockpath", "");
  ecoMode = prefs.getBool("eco", false);
  prefs.end();

  // Wi-Fi
  delay(1000);
  wifiConnected = connectWiFi();
  Serial.print("Wi-Fi: "); Serial.println(wifiConnected ? "OK" : "FAIL");

  if (wifiConnected) {
    syncTime();
  }

  // Мощность Wi-Fi по умолчанию
  WiFi.setTxPower(ecoMode ? WIFI_POWER_11dBm : WIFI_POWER_17dBm);

  // НЕ блокируем интерфейс, если Wi-Fi нет
  // Сразу показываем экран блокировки
  switchState(STATE_LOCKSCREEN);
}

// ============================================================
// LOOP
// ============================================================
void loop() {
  // Режим точки доступа
  if (apModeActive) {
    dnsServer.processNextRequest();
    server.handleClient();
    handleButtons();
    delay(5);
    return;
  }

  // Обработка кнопок
  handleButtons();

  // Анимация RGB
  updateRgbAnimation();

  // Логика состояний
  switch (currentState) {
    case STATE_LOCKSCREEN:
      updateLockAnimation();
      break;
    case STATE_CAMERA:
      updateCameraFrame();
      break;
  }

  // Повторная синхронизация времени раз в 10 минут
  if (WiFi.status() == WL_CONNECTED && millis() - lastNtpSync > 600000) {
    syncTime();
  }

  delay(5);
}
