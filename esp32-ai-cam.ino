#include <Arduino.h>
#define ST77XX_DARKGREY 0x4208
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <base64.h>
#include "esp_camera.h"
#include "esp_err.h"
#include "SD_MMC.h"
#include "FS.h"
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <TJpg_Decoder.h>
#include <SPI.h>

// ============================================================
// ПИНЫ КАМЕРЫ (менять запрещено)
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
#define TFT_RST  48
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
// КОНСТАНТЫ ЭКРАНА И ИНТЕРФЕЙСА
// ============================================================
const int SCREEN_WIDTH = 320;
const int SCREEN_HEIGHT = 240;

// Видоискатель: кадр QQVGA 160x120 центрируется на экране 320x240.
// TJpgDec не умеет программно растягивать JPEG вверх,
// поэтому именно центрируем изображение.
const int VF_W = 160;
const int VF_H = 120;
const int VF_X = (SCREEN_WIDTH - VF_W) / 2;
const int VF_Y = (SCREEN_HEIGHT - VF_H) / 2;

const int LINES_PER_PAGE = 20;

// ============================================================
// ОБЪЕКТЫ
// ============================================================
SPIClass hspi(HSPI);
Adafruit_ST7789 tft = Adafruit_ST7789(&hspi, TFT_CS, TFT_DC, TFT_RST);
Preferences prefs;
WebServer server(80);
DNSServer dnsServer;

// ============================================================
// ГЛОБАЛЬНЫЕ ПЕРЕМЕННЫЕ
// ============================================================
String wifiSSID = "";
String wifiPass = "";
String apiUrl = "";
String apiKey = "";
String apiModel = "gpt-4o-mini";

bool sdMounted = false;
bool wifiConnected = false;
bool apModeActive = false;

bool cameraOK = false;
bool cameraErrorShown = false;
esp_err_t cameraErr = ESP_OK;

bool inViewfinder = true;

String currentAnswer = "";
int currentPage = 0;
int totalPages = 0;
bool isArchiveMode = false;
int archiveIndex = 0;
int maxArchiveIndex = 0;

// ============================================================
// ПЕРЕКОДИРОВКА UTF-8 -> CP1251
// ============================================================
String utf8ToCp1251(const String& input) {
  String out;
  out.reserve(input.length());

  for (int i = 0; i < (int)input.length();) {
    uint8_t b0 = (uint8_t)input[i];

    if (b0 < 0x80) {
      out += (char)b0;
      i++;
      continue;
    }

    if ((b0 & 0xE0) == 0xC0 && i + 1 < (int)input.length()) {
      uint8_t b1 = (uint8_t)input[i + 1];
      uint16_t code = ((uint16_t)(b0 & 0x1F) << 6) | (b1 & 0x3F);

      if (code >= 0x0410 && code <= 0x042F) {
        out += (char)(0xC0 + (code - 0x0410));
      } else if (code >= 0x0430 && code <= 0x044F) {
        out += (char)(0xE0 + (code - 0x0430));
      } else if (code == 0x0401) {
        out += (char)0xA8;
      } else if (code == 0x0451) {
        out += (char)0xB8;
      } else if (code == 0x00AB) {
        out += (char)0xAB;
      } else if (code == 0x00BB) {
        out += (char)0xBB;
      } else if (code == 0x00A0) {
        out += (char)0xA0;
      } else {
        out += '?';
      }

      i += 2;
      continue;
    }

    if ((b0 & 0xF0) == 0xE0 && i + 2 < (int)input.length()) {
      uint8_t b1 = (uint8_t)input[i + 1];
      uint8_t b2 = (uint8_t)input[i + 2];
      uint16_t code = ((uint16_t)(b0 & 0x0F) << 12) |
                      ((uint16_t)(b1 & 0x3F) << 6) |
                      (b2 & 0x3F);

      if (code == 0x2013) {
        out += (char)0x96;
      } else if (code == 0x2014) {
        out += (char)0x97;
      } else if (code == 0x2018) {
        out += (char)0x91;
      } else if (code == 0x2019) {
        out += (char)0x92;
      } else if (code == 0x201C) {
        out += (char)0x93;
      } else if (code == 0x201D) {
        out += (char)0x94;
      } else if (code == 0x2116) {
        out += (char)0xB9;
      } else {
        out += '?';
      }

      i += 3;
      continue;
    }

    if ((b0 & 0xF8) == 0xF0) {
      out += '?';
      i += 4;
      continue;
    }

    out += '?';
    i++;
  }

  return out;
}

// ============================================================
// ОТРИСОВКА ТЕКСТА С ПЕРЕКОДИРОВКОЙ
// ============================================================
void drawTextCp1251(int x, int y, const String& text, uint16_t color, int textSize) {
  tft.setTextColor(color);
  tft.setTextSize(textSize);
  tft.setCursor(x, y);
  tft.print(utf8ToCp1251(text));
}

// ============================================================
// СТРОКОВОЕ ПРЕДСТАВЛЕНИЕ КОДА ОШИБКИ ESP
// ============================================================
const char* espErrorToString(esp_err_t err) {
  switch (err) {
    case ESP_OK:                return "ESP_OK";
    case ESP_FAIL:              return "ESP_FAIL";
    case ESP_ERR_NO_MEM:        return "ESP_ERR_NO_MEM";
    case ESP_ERR_INVALID_ARG:   return "ESP_ERR_INVALID_ARG";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE";
    case ESP_ERR_INVALID_SIZE:  return "ESP_ERR_INVALID_SIZE";
    case ESP_ERR_NOT_FOUND:     return "ESP_ERR_NOT_FOUND";
    case ESP_ERR_NOT_SUPPORTED: return "ESP_ERR_NOT_SUPPORTED";
    case ESP_ERR_TIMEOUT:       return "ESP_ERR_TIMEOUT";
    default:                    return "UNKNOWN";
  }
}

// ============================================================
// ИНИЦИАЛИЗАЦИЯ КАМЕРЫ
// Режим без PSRAM: буферы во внутренней памяти DRAM.
// XCLK снижен до 10 МГц, видоискатель уменьшен до QQVGA.
// Это уменьшает вероятность ошибок вида:
// E (xxx) cam_hal: FB-OVF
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

  // Пониженная частота для стабильности камеры без PSRAM
  config.xclk_freq_hz = 10000000;

  config.pixel_format = PIXFORMAT_JPEG;

  // Видоискатель: QQVGA 160x120
  config.frame_size = FRAMESIZE_QQVGA;

  // Более сильное сжатие уменьшает размер буфера кадра
  config.jpeg_quality = 20;

  // Без PSRAM работаем во внутренней памяти
  config.fb_location = CAMERA_FB_IN_DRAM;

  // Сначала пробуем 2 буфера, если памяти не хватит - перейдём на 1
  config.fb_count = 2;
  config.grab_mode = CAMERA_GRAB_LATEST;

  esp_err_t err = esp_camera_init(&config);

  if (err != ESP_OK) {
    esp_camera_deinit();

    // Повторная попытка с минимальным числом буферов
    config.fb_count = 1;
    config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
    err = esp_camera_init(&config);
  }

  if (err != ESP_OK) {
    return err;
  }

  sensor_t *s = esp_camera_sensor_get();
  if (s) {
    s->set_vflip(s, 1);
    s->set_hmirror(s, 0);
    s->set_framesize(s, FRAMESIZE_QQVGA);
  }

  return ESP_OK;
}

// ============================================================
// ЭКРАН ОШИБКИ КАМЕРЫ
// ============================================================
void showCameraError(esp_err_t err) {
  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);

  drawTextCp1251(10, 10, "Ошибка камеры", ST77XX_RED, 2);

  tft.setTextSize(1);
  tft.setTextColor(ST77XX_WHITE);

  tft.setCursor(10, 45);
  tft.print("esp_camera_init failed:");

  tft.setCursor(10, 60);
  tft.print((int)err);

  tft.setCursor(10, 75);
  tft.print(espErrorToString(err));

  drawTextCp1251(10, 100, "Камера отключена", ST77XX_YELLOW, 1);
  drawTextCp1251(10, 115, "SD и Wi-Fi могут работать", ST77XX_WHITE, 1);
  drawTextCp1251(10, 130, "Средняя кнопка: фото недоступно", ST77XX_WHITE, 1);
  drawTextCp1251(10, 145, "Вверх: архив на SD", ST77XX_WHITE, 1);
}

// ============================================================
// ИНИЦИАЛИЗАЦИЯ SD-КАРТЫ
// 1-bit режим: CLK=39, CMD=38, D0=40
// Пониженная частота шины: сначала 10000 кГц, затем 400 кГц.
//
// Важно: вызов SD_MMC.begin с параметром частоты доступен
// в свежих ядрах ESP32 Arduino core (3.0.0+).
// ============================================================
bool initSD() {
  SD_MMC.end();

  // Явное назначение пинов встроенного слота MicroSD
  if (!SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0)) {
    Serial.println("SD error: SD_MMC.setPins failed");
    return false;
  }

  const uint32_t sdFreqs[] = {10000, 400};

  for (uint8_t i = 0; i < 2; i++) {
    Serial.printf("SD begin freq %u kHz... ", sdFreqs[i]);

    // true = 1-bit mode
    if (SD_MMC.begin("/sdcard", true, false, nullptr, sdFreqs[i])) {
      uint8_t cardType = SD_MMC.cardType();

      if (cardType != CARD_NONE) {
        Serial.printf("OK, card type %u\n", cardType);

        Serial.print("SD size: ");
        Serial.print((uint32_t)(SD_MMC.cardSize() / (1024 * 1024)));
        Serial.println(" MB");

        return true;
      }

      Serial.println("card type NONE");
      SD_MMC.end();
    } else {
      Serial.println("begin failed");
    }

    delay(300);
  }

  return false;
}

// ============================================================
// ПОДКЛЮЧЕНИЕ К WI-FI
// ============================================================
bool connectWiFi(int timeoutSec) {
  if (wifiSSID.length() == 0) {
    return false;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.disconnect();
  delay(100);

  WiFi.begin(wifiSSID.c_str(), wifiPass.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < (unsigned long)timeoutSec * 1000) {
    delay(100);
  }

  return WiFi.status() == WL_CONNECTED;
}

// ============================================================
// ЭКРАН ТОЧКИ ДОСТУПА
// ============================================================
void drawAPInfoScreen() {
  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);

  drawTextCp1251(10, 15, "Режим настройки", ST77XX_YELLOW, 2);

  drawTextCp1251(10, 55, "SSID:", ST77XX_CYAN, 2);
  drawTextCp1251(10, 80, "ESP32-AI-Setup", ST77XX_WHITE, 2);

  drawTextCp1251(10, 115, "Пароль:", ST77XX_CYAN, 2);
  drawTextCp1251(10, 140, "12345678", ST77XX_WHITE, 2);

  drawTextCp1251(10, 175, "Адрес:", ST77XX_CYAN, 2);
  drawTextCp1251(10, 200, "192.168.4.1", ST77XX_WHITE, 2);
}

// ============================================================
// ЗАПУСК РЕЖИМА ТОЧКИ ДОСТУПА И ВЕБ-НАСТРОЙКИ
// ============================================================
void startAPMode() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP("ESP32-AI-Setup", "12345678");

  IPAddress local_IP(192, 168, 4, 1);
  IPAddress gateway(192, 168, 4, 1);
  IPAddress subnet(255, 255, 255, 0);
  WiFi.softAPConfig(local_IP, gateway, subnet);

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
    wifiSSID = server.arg("ssid");
    wifiPass = server.arg("pass");
    apiUrl = server.arg("url");
    apiKey = server.arg("key");
    apiModel = server.arg("model");

    if (apiModel.length() == 0) {
      apiModel = "gpt-4o-mini";
    }

    prefs.begin("ai_config", false);
    prefs.putString("ssid", wifiSSID);
    prefs.putString("pass", wifiPass);
    prefs.putString("url", apiUrl);
    prefs.putString("key", apiKey);
    prefs.putString("model", apiModel);
    prefs.end();

    server.send(200, "text/html", "<h1>Сохранено. Идёт перезагрузка...</h1>");
    delay(1000);
    ESP.restart();
  });

  server.onNotFound([]() {
    server.sendHeader("Location", String("http://192.168.4.1/"), true);
    server.send(302, "text/plain", "");
  });

  server.begin();

  Serial.println("AP mode started: ESP32-AI-Setup");
  Serial.print("AP IP: ");
  Serial.println(WiFi.softAPIP());
}

// ============================================================
// ИКОНКИ СТАТУСА: SD + WI-FI
// ============================================================
void drawStatusIcons(int x, int y) {
  tft.setTextSize(1);

  if (sdMounted) {
    tft.setTextColor(ST77XX_GREEN);
  } else {
    tft.setTextColor(ST77XX_RED);
  }

  tft.setCursor(x, y);
  tft.print("SD");

  int bars = 0;

  if (WiFi.status() == WL_CONNECTED) {
    int rssi = WiFi.RSSI();

    if (rssi > -50) {
      bars = 4;
    } else if (rssi > -60) {
      bars = 3;
    } else if (rssi > -70) {
      bars = 2;
    } else if (rssi > -85) {
      bars = 1;
    }
  }

  for (int i = 0; i < 4; i++) {
    int barH = 3 + i * 2;
    int barX = x + 20 + i * 5;
    int barY = y + 10 - barH;

    if (i < bars) {
      tft.fillRect(barX, barY, 3, barH, ST77XX_GREEN);
    } else {
      tft.fillRect(barX, barY, 3, barH, ST77XX_DARKGREY);
    }
  }
}

// ============================================================
// ЗЕЛЁНАЯ РАМКА-ПРИЦЕЛ
// ============================================================
void drawCrosshair() {
  int cx = SCREEN_WIDTH / 2;
  int cy = SCREEN_HEIGHT / 2;
  int cornerSize = 18;
  uint16_t color = ST77XX_GREEN;

  // Верхний левый
  tft.drawLine(cx - cornerSize, cy - cornerSize, cx - cornerSize + 10, cy - cornerSize, color);
  tft.drawLine(cx - cornerSize, cy - cornerSize, cx - cornerSize, cy - cornerSize + 10, color);

  // Верхний правый
  tft.drawLine(cx + cornerSize, cy - cornerSize, cx + cornerSize - 10, cy - cornerSize, color);
  tft.drawLine(cx + cornerSize, cy - cornerSize, cx + cornerSize, cy - cornerSize + 10, color);

  // Нижний левый
  tft.drawLine(cx - cornerSize, cy + cornerSize, cx - cornerSize + 10, cy + cornerSize, color);
  tft.drawLine(cx - cornerSize, cy + cornerSize, cx - cornerSize, cy + cornerSize - 10, color);

  // Нижний правый
  tft.drawLine(cx + cornerSize, cy + cornerSize, cx + cornerSize - 10, cy + cornerSize, color);
  tft.drawLine(cx + cornerSize, cy + cornerSize, cx + cornerSize, cy + cornerSize - 10, color);

  // Тонкое перекрестие в центре
  tft.drawLine(cx - 5, cy, cx + 5, cy, color);
  tft.drawLine(cx, cy - 5, cx, cy + 5, color);
}

// ============================================================
// CALLBACK ДЛЯ TJPG_DECODER
// ============================================================
bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
  if (x >= tft.width() || y >= tft.height()) {
    return true;
  }

  tft.drawRGBBitmap(x, y, bitmap, w, h);
  return true;
}

// ============================================================
// ПОКАЗАТЬ КАДР С КАМЕРЫ
// ============================================================
void showFrame(camera_fb_t *fb) {
  if (!fb || fb->len == 0) {
    return;
  }

  // QQVGA 160x120 рисуем по центру экрана
  TJpgDec.drawJpg(VF_X, VF_Y, fb->buf, fb->len);
}

// ============================================================
// ОВЕРЛЕЙ ВИДОИСКАТЕЛЯ
// ============================================================
void drawViewfinderOverlay() {
  // Верхняя полоса для статуса
  tft.fillRect(0, 0, SCREEN_WIDTH, 18, ST77XX_BLACK);
  drawStatusIcons(275, 4);

  // Прицел
  drawCrosshair();

  // Нижняя плашка
  tft.fillRect(0, SCREEN_HEIGHT - 20, SCREEN_WIDTH, 20, tft.color565(0, 0, 64));
  drawTextCp1251(6, SCREEN_HEIGHT - 14, "Ср:Фото | Вверх:Архив SD", ST77XX_WHITE, 1);
}

// ============================================================
// РАЗБОР ИНДЕКСА ИЗ ИМЕНИ ФАЙЛА
// Например: /history/ans_12.txt -> 12
// ============================================================
int parseFileIndex(const String& name, const String& prefix) {
  int p = name.indexOf(prefix);
  if (p < 0) {
    return -1;
  }

  int dot = name.lastIndexOf('.');
  int start = p + prefix.length();

  if (dot <= start) {
    return -1;
  }

  String num = name.substring(start, dot);
  if (num.length() == 0) {
    return -1;
  }

  for (size_t i = 0; i < num.length(); i++) {
    char c = num[i];
    if (c < '0' || c > '9') {
      return -1;
    }
  }

  return num.toInt();
}

// ============================================================
// ПОЛУЧИТЬ ПОСЛЕДНИЙ ОТВЕТ С SD-КАРТЫ
// ============================================================
String getLastAnswerFromSD() {
  if (!sdMounted) {
    return "";
  }

  File root = SD_MMC.open("/history");
  if (!root) {
    return "";
  }

  if (!root.isDirectory()) {
    root.close();
    return "";
  }

  int maxIdx = -1;

  while (true) {
    File file = root.openNextFile();
    if (!file) {
      break;
    }

    String name = file.name();
    file.close();

    if (name.indexOf("ans_") >= 0 && name.endsWith(".txt")) {
      int idx = parseFileIndex(name, "ans_");
      if (idx > maxIdx) {
        maxIdx = idx;
      }
    }
  }

  root.close();

  if (maxIdx < 0) {
    return "";
  }

  archiveIndex = maxIdx;
  maxArchiveIndex = maxIdx;

  String path = "/history/ans_" + String(maxIdx) + ".txt";
  File f = SD_MMC.open(path);
  if (!f) {
    return "";
  }

  String content = f.readString();
  f.close();

  return content;
}

// ============================================================
// СОХРАНЕНИЕ ФОТО И ОТВЕТА НА SD-КАРТУ
// ============================================================
void saveToSD(camera_fb_t *fb, const String& answer, int photoIndex) {
  if (!sdMounted) {
    return;
  }

  if (!SD_MMC.exists("/history")) {
    SD_MMC.mkdir("/history");
  }

  String photoPath = "/history/photo_" + String(photoIndex) + ".jpg";
  File photoFile = SD_MMC.open(photoPath, FILE_WRITE);
  if (photoFile) {
    photoFile.write(fb->buf, fb->len);
    photoFile.close();
  }

  String ansPath = "/history/ans_" + String(photoIndex) + ".txt";
  File ansFile = SD_MMC.open(ansPath, FILE_WRITE);
  if (ansFile) {
    ansFile.print(answer);
    ansFile.close();
  }
}

// ============================================================
// ИЗВЛЕЧЕНИЕ ОТВЕТА ИЗ JSON
// Простой парсер поля "content" без внешних библиотек.
// ============================================================
String extractContentFromOpenAiJson(const String& json) {
  int contentPos = json.indexOf("\"content\"");
  if (contentPos < 0) {
    return "";
  }

  int colon = json.indexOf(':', contentPos);
  if (colon < 0) {
    return "";
  }

  int i = colon + 1;

  while (i < (int)json.length() &&
         (json[i] == ' ' || json[i] == '\n' || json[i] == '\r' || json[i] == '\t')) {
    i++;
  }

  if (i >= (int)json.length() || json[i] != '"') {
    return "";
  }

  i++;

  String out;

  while (i < (int)json.length()) {
    char c = json[i];

    if (c == '\\' && i + 1 < (int)json.length()) {
      char e = json[i + 1];

      if (e == 'n') {
        out += '\n';
      } else if (e == 'r') {
        out += '\n';
      } else if (e == 't') {
        out += ' ';
      } else if (e == '"') {
        out += '"';
      } else if (e == '\\') {
        out += '\\';
      } else if (e == '/') {
        out += '/';
      } else if (e == 'u' && i + 5 < (int)json.length()) {
        String hex = json.substring(i + 2, i + 6);
        unsigned long code = strtoul(hex.c_str(), nullptr, 16);

        if (code < 0x80) {
          out += (char)code;
        } else if (code < 0x800) {
          out += (char)(0xC0 | (code >> 6));
          out += (char)(0x80 | (code & 0x3F));
        } else {
          out += (char)(0xE0 | (code >> 12));
          out += (char)(0x80 | ((code >> 6) & 0x3F));
          out += (char)(0x80 | (code & 0x3F));
        }

        i += 4;
      } else {
        out += e;
      }

      i += 2;
      continue;
    }

    if (c == '"') {
      break;
    }

    out += c;
    i++;
  }

  out.replace("\r\n", "\n");
  out.replace("\r", "\n");

  return out;
}

// ============================================================
// ОТПРАВКА ЗАПРОСА К API
// ============================================================
String sendToAPI(camera_fb_t *fb) {
  if (WiFi.status() != WL_CONNECTED) {
    return "Ошибка: нет подключения к сети.";
  }

  if (apiUrl.length() == 0 || apiKey.length() == 0) {
    return "Ошибка: не настроен сервер или ключ.";
  }

  if (!fb || fb->len == 0) {
    return "Ошибка: пустой кадр.";
  }

  String base64Image = base64::encode(fb->buf, fb->len);
  if (base64Image.length() == 0) {
    return "Ошибка: не удалось создать Base64.";
  }

  String prompt = "Реши задачу с фото кратко и по шагам.";

  String payload;
  // ----------------------------------------------------------------
// ВАЖНО: добавьте в самое начало файла (до всех #include) строку:
// #define ST77XX_DARKGREY 0x4208
//
// ВАЖНО: в обработчике "/save" внутри функции startAPMode()
// сохранение пароля и ключа должно быть условным, например:
//
//   String newPass = server.arg("pass");
//   String newKey  = server.arg("key");
//
//   if (newPass.length() > 0) wifiPass = newPass;
//   if (newKey.length() > 0) apiKey = newKey;
//
//   prefs.putString("pass", wifiPass);
//   prefs.putString("key", apiKey);
// ----------------------------------------------------------------

  payload.reserve(256 + base64Image.length());

  payload += "{\"model\":\"";
  payload += apiModel;
  payload += "\",\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"";
  payload += prompt;
  payload += "\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64,";
  payload += base64Image;
  payload += "\"}}]}],\"max_tokens\":1000}";

  base64Image = "";

  HTTPClient http;
  http.setReuse(false);
  http.setTimeout(60000);

  WiFiClientSecure secureClient;
  WiFiClient plainClient;
  WiFiClient* clientPtr = &plainClient;

  if (apiUrl.startsWith("https://")) {
    secureClient.setInsecure();
    clientPtr = &secureClient;
  }

  if (!http.begin(*clientPtr, apiUrl)) {
    payload = "";
    return "Ошибка: не удалось начать HTTP-запрос.";
  }

  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", "Bearer " + apiKey);

  int httpCode = http.POST(payload);
  payload = "";

  String answer;

  if (httpCode == HTTP_CODE_OK) {
    String body = http.getString();
    answer = extractContentFromOpenAiJson(body);

    if (answer.length() == 0) {
      if (body.length() > 0) {
        unsigned int snippetLen = body.length() > 120 ? 120 : body.length();
        answer = "Ошибка парсинга: " + body.substring(0, snippetLen);
      } else {
        answer = "Пустой ответ от модели.";
      }
    }
  } else {
    String body = http.getString();
    answer = "Ошибка HTTP: " + String(httpCode);

    if (body.length() > 0) {
      unsigned int snippetLen = body.length() > 100 ? 100 : body.length();
      answer += " ";
      answer += body.substring(0, snippetLen);
    }
  }

  http.end();

  return answer;
}

// ============================================================
// ПОДСЧЁТ ВИЗУАЛЬНЫХ СТРОК ДЛЯ ОДНОБАЙТНОЙ СТРОКИ
// ============================================================
int countLinesCp(const String& text) {
  int lines = 1;
  int x = 0;

  for (size_t i = 0; i < text.length(); i++) {
    char c = text[i];

    if (c == '\n') {
      lines++;
      x = 0;
    } else {
      if (x + 6 > 300) {
        lines++;
        x = 0;
      }
      x += 6;
    }
  }

  return lines;
}

// ============================================================
// ПОЛУЧИТЬ СТРОКИ ДЛЯ КОНКРЕТНОЙ СТРАНИЦЫ
// ============================================================
String getLinesCp(const String& text, int startLine, int endLine) {
  String out;
  int line = 0;
  int x = 0;
  bool want = (line >= startLine && line < endLine);

  for (size_t i = 0; i < text.length(); i++) {
    char c = text[i];

    if (c == '\n') {
      if (want) {
        out += c;
      }

      line++;
      x = 0;

      if (line >= endLine) {
        break;
      }

      want = (line >= startLine && line < endLine);
      continue;
    }

    if (x + 6 > 300) {
      if (want) {
        out += '\n';
      }

      line++;
      x = 0;

      if (line >= endLine) {
        break;
      }

      want = (line >= startLine && line < endLine);
    }

    if (want) {
      out += c;
    }

    x += 6;
  }

  return out;
}

// ============================================================
// СКРОЛЛБАР
// ============================================================
void drawScrollbar() {
  int barX = SCREEN_WIDTH - 8;
  int barY = 25;
  int barHeight = SCREEN_HEIGHT - 30;

  int thumbHeight = barHeight;
  int thumbY = barY;

  if (totalPages > 1) {
    thumbHeight = max(12, barHeight / totalPages);
    thumbY = barY + (currentPage * (barHeight - thumbHeight)) / (totalPages - 1);
  }

  tft.fillRect(barX, barY, 4, barHeight, ST77XX_DARKGREY);
  tft.fillRect(barX, thumbY, 4, thumbHeight, ST77XX_WHITE);
}

// ============================================================
// ОТРИСОВКА СТРАНИЦЫ ОТВЕТА
// ============================================================
void drawAnswerPage() {
  tft.fillScreen(ST77XX_BLACK);

  // Синяя панель статуса
  tft.fillRect(0, 0, SCREEN_WIDTH, 20, tft.color565(0, 0, 180));

  drawTextCp1251(5, 6, "Ср:Кам", ST77XX_WHITE, 1);

  String pageText = "Стр. " + String(currentPage + 1) + "/" + String(totalPages);
  drawTextCp1251(125, 6, pageText, ST77XX_WHITE, 1);

  drawStatusIcons(275, 6);

  // Текст ответа уже перекодируется в CP1251 один раз
  String cp = utf8ToCp1251(currentAnswer);

  int startLine = currentPage * LINES_PER_PAGE;
  int endLine = startLine + LINES_PER_PAGE;

  String page = getLinesCp(cp, startLine, endLine);

  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(1);
  tft.setCursor(5, 25);
  tft.print(page);

  drawScrollbar();
}

// ============================================================
// РАСЧЁТ КОЛИЧЕСТВА СТРАНИЦ
// ============================================================
int calculatePages(const String& text) {
  String cp = utf8ToCp1251(text);
  int lines = countLinesCp(cp);
  int pages = (lines + LINES_PER_PAGE - 1) / LINES_PER_PAGE;

  if (pages < 1) {
    pages = 1;
  }

  return pages;
}

// ============================================================
// ПОКАЗАТЬ ЭКРАН ОТВЕТА
// ============================================================
void showAnswerScreen(const String& answer, bool archiveMode) {
  inViewfinder = false;
  isArchiveMode = archiveMode;

  currentAnswer = answer.length() ? answer : "Пустой ответ.";
  currentPage = 0;
  totalPages = calculatePages(currentAnswer);

  if (totalPages < 1) {
    totalPages = 1;
  }

  drawAnswerPage();
}

// ============================================================
// ПОЛУЧИТЬ СЛЕДУЮЩИЙ ИНДЕКС ФОТО
// ============================================================
int getNextPhotoIndex() {
  if (!sdMounted) {
    return 0;
  }

  if (!SD_MMC.exists("/history")) {
    if (!SD_MMC.mkdir("/history")) {
      return 0;
    }
    return 1;
  }

  File root = SD_MMC.open("/history");
  if (!root) {
    return 1;
  }

  if (!root.isDirectory()) {
    root.close();
    return 1;
  }

  int maxIdx = 0;

  while (true) {
    File file = root.openNextFile();
    if (!file) {
      break;
    }

    String name = file.name();
    file.close();

    if (name.indexOf("photo_") >= 0 && name.endsWith(".jpg")) {
      int idx = parseFileIndex(name, "photo_");
      if (idx > maxIdx) {
        maxIdx = idx;
      }
    }
  }

  root.close();

  return maxIdx + 1;
}

// ============================================================
// ПОЛУЧИТЬ ОТВЕТ ПО ИНДЕКСУ
// ============================================================
String getAnswerByIndex(int index) {
  if (!sdMounted || index < 0) {
    return "";
  }

  String path = "/history/ans_" + String(index) + ".txt";
  File f = SD_MMC.open(path);
  if (!f) {
    return "";
  }

  String content = f.readString();
  f.close();

  return content;
}

// ============================================================
// НАЙТИ ИНДЕКС СОСЕДНЕГО ФАЙЛА АРХИВА
// direction > 0  - следующий
// direction < 0  - предыдущий
// ============================================================
bool findArchiveIndex(int currentIndex, int direction, int &foundIndex) {
  if (!sdMounted) {
    return false;
  }

  File root = SD_MMC.open("/history");
  if (!root) {
    return false;
  }

  if (!root.isDirectory()) {
    root.close();
    return false;
  }

  int best = -1;

  while (true) {
    File file = root.openNextFile();
    if (!file) {
      break;
    }

    String name = file.name();
    file.close();

    if (name.indexOf("ans_") >= 0 && name.endsWith(".txt")) {
      int idx = parseFileIndex(name, "ans_");

      if (idx >= 0) {
        if (direction > 0) {
          if (idx > currentIndex && (best == -1 || idx < best)) {
            best = idx;
          }
        } else {
          if (idx < currentIndex && (best == -1 || idx > best)) {
            best = idx;
          }
        }
      }
    }
  }

  root.close();

  if (best != -1) {
    foundIndex = best;
    return true;
  }

  // Переход по кругу
  root = SD_MMC.open("/history");
  if (!root) {
    return false;
  }

  if (!root.isDirectory()) {
    root.close();
    return false;
  }

  best = -1;

  while (true) {
    File file = root.openNextFile();
    if (!file) {
      break;
    }

    String name = file.name();
    file.close();

    if (name.indexOf("ans_") >= 0 && name.endsWith(".txt")) {
      int idx = parseFileIndex(name, "ans_");

      if (idx >= 0) {
        if (direction > 0) {
          if (best == -1 || idx < best) {
            best = idx;
          }
        } else {
          if (best == -1 || idx > best) {
            best = idx;
          }
        }
      }
    }
  }

  root.close();

  if (best != -1 && best != currentIndex) {
    foundIndex = best;
    return true;
  }

  return false;
}

// ============================================================
// ЗАГРУЗИТЬ ФАЙЛ АРХИВА ПО ИНДЕКСУ
// ============================================================
bool loadArchiveFile(int idx) {
  String ans = getAnswerByIndex(idx);
  if (ans.length() == 0) {
    return false;
  }

  archiveIndex = idx;
  currentAnswer = ans;
  currentPage = 0;
  totalPages = calculatePages(ans);

  if (totalPages < 1) {
    totalPages = 1;
  }

  drawAnswerPage();
  return true;
}

// ============================================================
// ВРЕМЕННОЕ СООБЩЕНИЕ НА ЭКРАНЕ
// ============================================================
void showTempMessage(const String& msg, uint16_t color) {
  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);
  drawTextCp1251(10, 112, msg, color, 1);
  delay(900);
  cameraErrorShown = false;
}

// ============================================================
// СЪЁМКА ФОТО И ОТПРАВКА В API
// По требованию: фото делается в режиме FRAMESIZE_VGA (640x480),
// затем камера возвращается в режим видоискателя FRAMESIZE_QQVGA.
// ============================================================
void takePhotoAndSend() {
  if (!cameraOK) {
    showTempMessage("Камера недоступна", ST77XX_RED);
    return;
  }

  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);
  drawTextCp1251(10, 10, "Съёмка...", ST77XX_CYAN, 1);

  sensor_t *s = esp_camera_sensor_get();

  framesize_t photoSize = FRAMESIZE_VGA;

  if (s) {
    s->set_framesize(s, photoSize);
  }

  delay(300);

  camera_fb_t *fb = esp_camera_fb_get();

  if (!fb && s) {
    s->set_framesize(s, FRAMESIZE_QQVGA);
    delay(150);
    fb = esp_camera_fb_get();
  }

  if (!fb) {
    if (s) {
      s->set_framesize(s, FRAMESIZE_QQVGA);
    }
    showTempMessage("Ошибка получения кадра", ST77XX_RED);
    return;
  }

  drawTextCp1251(10, 30, "Отправка в API...", ST77XX_YELLOW, 1);

  String answer = sendToAPI(fb);

  int photoIndex = getNextPhotoIndex();
  saveToSD(fb, answer, photoIndex);

  esp_camera_fb_return(fb);

  if (s) {
    s->set_framesize(s, FRAMESIZE_QQVGA);
  }

  showAnswerScreen(answer, false);
}

// ============================================================
// ОБРАБОТЧИКИ КНОПОК
// ============================================================
void onUpButton() {
  if (inViewfinder) {
    String lastAns = getLastAnswerFromSD();

    if (lastAns.length() > 0) {
      showAnswerScreen(lastAns, true);
    } else {
      showTempMessage("Архив пуст", ST77XX_YELLOW);
    }
  } else {
    if (currentPage > 0) {
      currentPage--;
      drawAnswerPage();
    } else if (isArchiveMode) {
      int newIndex = archiveIndex;
      if (findArchiveIndex(archiveIndex, -1, newIndex)) {
        loadArchiveFile(newIndex);
      }
    }
  }
}

void onDownButton() {
  if (!inViewfinder) {
    if (currentPage < totalPages - 1) {
      currentPage++;
      drawAnswerPage();
    } else if (isArchiveMode) {
      int newIndex = archiveIndex;
      if (findArchiveIndex(archiveIndex, +1, newIndex)) {
        loadArchiveFile(newIndex);
      }
    }
  }
}

void onMidButton() {
  if (inViewfinder) {
    takePhotoAndSend();
  } else {
    inViewfinder = true;
    cameraErrorShown = false;
    tft.fillScreen(ST77XX_BLACK);
  }
}

// ============================================================
// ОПРОС КНОПОК
// ============================================================
void handleButtons() {
  static bool upPrev = false;
  static bool midPrev = false;
  static bool downPrev = false;

  static unsigned long upLast = 0;
  static unsigned long midLast = 0;
  static unsigned long downLast = 0;

  bool upNow = (digitalRead(BTN_UP) == LOW);
  bool midNow = (digitalRead(BTN_MID) == LOW);
  bool downNow = (digitalRead(BTN_DOWN) == LOW);

  if (upNow && !upPrev && millis() - upLast > 200) {
    upLast = millis();
    onUpButton();
  }
  upPrev = upNow;

  if (midNow && !midPrev && millis() - midLast > 200) {
    midLast = millis();
    onMidButton();
  }
  midPrev = midNow;

  if (downNow && !downPrev && millis() - downLast > 200) {
    downLast = millis();
    onDownButton();
  }
  downPrev = downNow;
}

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(300);

  // Виртуальный общий минус для кнопок
  pinMode(BTN_GND, OUTPUT);
  digitalWrite(BTN_GND, LOW);

  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_MID, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);

  delay(20);

  // Инициализация дисплея
  hspi.begin(TFT_SCLK, -1, TFT_MOSI, -1);

  tft.init(240, 320);
  tft.setRotation(1);
  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);

  drawTextCp1251(10, 10, "Инициализация...", ST77XX_CYAN, 2);

  // Инициализация камеры
  Serial.println("Camera init...");
  cameraErr = initCamera();
  cameraOK = (cameraErr == ESP_OK);

  if (!cameraOK) {
    Serial.printf("Camera init error: %d (%s)\n", (int)cameraErr, espErrorToString(cameraErr));
    showCameraError(cameraErr);
    delay(2500);
  } else {
    Serial.println("Camera init OK");
  }

  // Инициализация SD-карты
  Serial.println("SD init...");
  sdMounted = initSD();

  if (sdMounted) {
    Serial.println("SD OK");
  } else {
    Serial.println("SD FAIL");
  }

  // Загрузка настроек
  prefs.begin("ai_config", false);

  wifiPass = prefs.getString("pass", "");
  wifiSSID = prefs.getString("ssid", "");
  apiUrl = prefs.getString("url", "https://api.openai.com/v1/chat/completions");
  apiKey = prefs.getString("key", "");
  apiModel = prefs.getString("model", "gpt-4o-mini");

  prefs.end();

  if (apiModel.length() == 0) {
    apiModel = "gpt-4o-mini";
  }

  if (apiUrl.length() == 0) {
    apiUrl = "https://api.openai.com/v1/chat/completions";
  }

  // Условия входа в режим настройки:
  // 1) настройки пустые;
  // 2) при включении зажата кнопка ВВЕРХ.
  bool enterSetupMode = false;

  if (wifiSSID.length() == 0) {
    enterSetupMode = true;
  }

  if (digitalRead(BTN_UP) == LOW) {
    enterSetupMode = true;
  }

  if (enterSetupMode) {
    Serial.println("Starting AP setup mode");
    startAPMode();
    apModeActive = true;
    drawAPInfoScreen();
    return;
  }

  // Попытка подключиться к сохранённой сети.
  // Две попытки по 20 секунд, чтобы телефон успевал раздать интернет.
  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);
  drawTextCp1251(10, 10, "Подключение к Wi-Fi...", ST77XX_YELLOW, 1);

  bool wifiOk = false;

  for (int attempt = 1; attempt <= 2; attempt++) {
    drawTextCp1251(10, 30, "Попытка " + String(attempt) + "/2", ST77XX_YELLOW, 1);

    if (connectWiFi(20)) {
      wifiOk = true;
      break;
    }

    drawTextCp1251(10, 50, "Ошибка, повтор через 1 сек...", ST77XX_RED, 1);
    delay(1000);
  }

  if (wifiOk) {
    wifiConnected = true;

    drawTextCp1251(10, 70, "Wi-Fi подключен", ST77XX_GREEN, 1);
    drawTextCp1251(10, 90, "IP: " + WiFi.localIP().toString(), ST77XX_WHITE, 1);

    Serial.print("IP: ");
    Serial.println(WiFi.localIP());

    delay(700);
  } else {
    drawTextCp1251(10, 70, "Wi-Fi не найден", ST77XX_RED, 1);
    drawTextCp1251(10, 90, "Переход в режим настройки...", ST77XX_YELLOW, 1);

    delay(1500);

    startAPMode();
    apModeActive = true;
    drawAPInfoScreen();
    return;
  }

  // Настройка декодера JPEG перед видоискателем
  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  TJpgDec.setCallback(tft_output);

  inViewfinder = true;
  cameraErrorShown = false;

  tft.fillScreen(ST77XX_BLACK);
}

// ============================================================
// LOOP
// ============================================================
void loop() {
  // Режим настройки: работаем только с DNS и веб-сервером
  if (apModeActive) {
    dnsServer.processNextRequest();
    server.handleClient();
    delay(1);
    return;
  }

  if (inViewfinder) {
    // Если камера не запустилась, показываем ошибку,
    // но не блокируем плату бесконечным циклом.
    if (!cameraOK) {
      if (!cameraErrorShown) {
        showCameraError(cameraErr);
        cameraErrorShown = true;
      }

      handleButtons();
      delay(50);
      return;
    }

    camera_fb_t *fb = esp_camera_fb_get();

    if (fb) {
      showFrame(fb);
      esp_camera_fb_return(fb);
    }

    drawViewfinderOverlay();
    handleButtons();
    delay(10);
  } else {
    handleButtons();
    delay(10);
  }
}
