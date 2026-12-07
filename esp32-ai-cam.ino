#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <base64.h>
#include "esp_camera.h"
#include "SD_MMC.h"
#include "FS.h"
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <TJpg_Decoder.h>
#include <SPI.h>
#define ST77XX_DARKGREY 0x4208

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

#define SD_CLK 39
#define SD_CMD 38
#define SD_D0  40

#define TFT_CS   21
#define TFT_DC   47
#define TFT_RST  48
#define TFT_MOSI 45
#define TFT_SCLK 46

#define BTN_GND  41
#define BTN_UP   1
#define BTN_MID  2
#define BTN_DOWN 42

SPIClass hspi(HSPI);
Adafruit_ST7789 tft = Adafruit_ST7789(&hspi, TFT_CS, TFT_DC, TFT_RST);
Preferences prefs;
WebServer server(80);
DNSServer dnsServer;

String wifiSSID = "";
String wifiPass = "";
String apiUrl = "";
String apiKey = "";
String apiModel = "gpt-4o-mini";
bool sdMounted = false;
bool wifiConnected = false;
bool inViewfinder = true;
String currentAnswer = "";
int currentPage = 0;
int totalPages = 0;
bool isArchiveMode = false;
int archiveIndex = 0;
int maxArchiveIndex = 0;
bool apModeActive = false;
void takePhotoAndSend();

String utf8ToCp1251(const String& input) {
  String result = "";
  result.reserve(input.length());
  for (int i = 0; i < (int)input.length();) {
    uint8_t c = input[i];
    if (c < 0x80) {
      result += (char)c;
      i++;
    } else if ((c & 0xE0) == 0xC0) {
      if (i + 1 < (int)input.length()) {
        uint8_t c2 = input[i + 1];
        uint16_t code = ((c & 0x1F) << 6) | (c2 & 0x3F);
        if (code >= 0x0410 && code <= 0x042F) {
          result += (char)(0xC0 + (code - 0x0410));
        } else if (code >= 0x0430 && code <= 0x044F) {
          result += (char)(0xE0 + (code - 0x0430));
        } else if (code == 0x0401) {
          result += (char)0xA8;
        } else if (code == 0x0451) {
          result += (char)0xB8;
        } else {
          result += '?';
        }
        i += 2;
      } else {
        result += '?';
        i++;
      }
    } else if ((c & 0xF0) == 0xE0) {
      result += '?';
      i += 3;
    } else if ((c & 0xF8) == 0xF0) {
      result += '?';
      i += 4;
    } else {
      result += '?';
      i++;
    }
  }
  return result;
}

void drawTextCp1251(int x, int y, const String& text, uint16_t color, int textSize) {
  tft.setTextColor(color);
  tft.setTextSize(textSize);
  tft.setCursor(x, y);
  tft.print(utf8ToCp1251(text));
}

bool initCamera() {
  camera_config_t config;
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
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = FRAMESIZE_QVGA;
  config.jpeg_quality = 12;
  config.fb_count = 2;
  config.fb_location = CAMERA_FB_IN_DRAM;
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;

  if (psramFound()) {
    config.frame_size = FRAMESIZE_QVGA;
    config.jpeg_quality = 12;
    config.fb_count = 2;
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.grab_mode = CAMERA_GRAB_LATEST;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    return false;
  }

  sensor_t *s = esp_camera_sensor_get();
  if (s) {
    s->set_vflip(s, 1);
    s->set_hmirror(s, 0);
  }
  return true;
}

bool initSD() {
  SD_MMC.setPins(SD_CLK, SD_CMD, SD_D0);
  if (!SD_MMC.begin("/sdcard", true)) {
    return false;
  }
  uint8_t cardType = SD_MMC.cardType();
  if (cardType == CARD_NONE) {
    SD_MMC.end();
    return false;
  }
  return true;
}

bool connectWiFi(int timeoutSec) {
  if (wifiSSID.length() == 0) return false;
  WiFi.mode(WIFI_STA);
  WiFi.begin(wifiSSID.c_str(), wifiPass.c_str());
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < (unsigned long)timeoutSec * 1000) {
    delay(100);
  }
  return WiFi.status() == WL_CONNECTED;
}

void startAPMode() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP("ESP32-AI-Setup", "12345678");
  delay(100);
  dnsServer.start(53, "*", WiFi.softAPIP());

  server.on("/", []() {
    String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width, initial-scale=1'><title>ESP32 AI Setup</title></head><body>";
    html += "<h1>Настройка ESP32-AI</h1>";
    html += "<form method='POST' action='/save'>";
    html += "<label>SSID Wi-Fi:</label><br><input type='text' name='ssid' value='" + wifiSSID + "'><br>";
    html += "<label>Пароль Wi-Fi:</label><br><input type='password' name='pass'><br>";
    html += "<label>URL API:</label><br><input type='text' name='url' value='" + apiUrl + "'><br>";
    html += "<label>API-ключ:</label><br><input type='password' name='key'><br>";
    html += "<label>Модель:</label><br><input type='text' name='model' value='" + apiModel + "'><br><br>";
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
    if (apiModel.length() == 0) apiModel = "gpt-4o-mini";

    prefs.begin("ai_config", false);
    prefs.putString("ssid", wifiSSID);
    prefs.putString("pass", wifiPass);
    prefs.putString("url", apiUrl);
    prefs.putString("key", apiKey);
    prefs.putString("model", apiModel);
    prefs.end();

    server.send(200, "text/html", "<h1>Сохранено. Перезагрузка...</h1>");
    delay(1000);
    ESP.restart();
  });

  server.begin();
}

void drawStatusIcons(int x, int y) {
  if (sdMounted) {
    tft.setTextColor(ST77XX_GREEN);
  } else {
    tft.setTextColor(ST77XX_RED);
  }
  tft.setTextSize(1);
  tft.setCursor(x, y);
  tft.print("SD");

  if (WiFi.status() == WL_CONNECTED) {
    int rssi = WiFi.RSSI();
    int bars = 0;
    if (rssi > -50) bars = 4;
    else if (rssi > -60) bars = 3;
    else if (rssi > -70) bars = 2;
    else if (rssi > -80) bars = 1;

    for (int i = 0; i < 4; i++) {
      if (i < bars) {
        tft.fillRect(x + 20 + i * 4, y + 8 - (i + 1) * 2, 3, (i + 1) * 2, ST77XX_GREEN);
      } else {
        tft.fillRect(x + 20 + i * 4, y + 8 - (i + 1) * 2, 3, (i + 1) * 2, ST77XX_DARKGREY);
      }
    }
  }
}

void drawCrosshair() {
  int cx = 160;
  int cy = 120;
  int cornerSize = 20;
  uint16_t color = ST77XX_GREEN;

  tft.drawLine(cx - cornerSize, cy - cornerSize, cx - cornerSize + 10, cy - cornerSize, color);
  tft.drawLine(cx - cornerSize, cy - cornerSize, cx - cornerSize, cy - cornerSize + 10, color);

  tft.drawLine(cx + cornerSize, cy - cornerSize, cx + cornerSize - 10, cy - cornerSize, color);
  tft.drawLine(cx + cornerSize, cy - cornerSize, cx + cornerSize, cy - cornerSize + 10, color);

  tft.drawLine(cx - cornerSize, cy + cornerSize, cx - cornerSize + 10, cy + cornerSize, color);
  tft.drawLine(cx - cornerSize, cy + cornerSize, cx - cornerSize, cy + cornerSize - 10, color);

  tft.drawLine(cx + cornerSize, cy + cornerSize, cx + cornerSize - 10, cy + cornerSize, color);
  tft.drawLine(cx + cornerSize, cy + cornerSize, cx + cornerSize, cy + cornerSize - 10, color);

  tft.drawLine(cx - 5, cy, cx + 5, cy, color);
  tft.drawLine(cx, cy - 5, cx, cy + 5, color);
}

bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
  if (y >= tft.height()) return 0;
  tft.drawRGBBitmap(x, y, bitmap, w, h);
  return 1;
}

void showFrame(camera_fb_t *fb) {
  TJpgDec.drawJpg(0, 0, fb->buf, fb->len);
}

void drawViewfinderOverlay() {
  tft.fillRect(0, 220, 320, 20, tft.color565(0, 0, 64));
  drawTextCp1251(10, 226, "Ср:Фото | Вверх:Архив SD", ST77XX_WHITE, 1);
  drawCrosshair();
  drawStatusIcons(280, 5);
}

String getLastAnswerFromSD() {
  if (!sdMounted) return "";
  File root = SD_MMC.open("/history");
  if (!root || !root.isDirectory()) {
    root.close();
    return "";
  }

  int maxIdx = -1;
  String lastFile = "";
  File file = root.openNextFile();
  while (file) {
    String name = file.name();
    if (name.startsWith("ans_") && name.endsWith(".txt")) {
      int idx = name.substring(4, name.length() - 4).toInt();
      if (idx > maxIdx) {
        maxIdx = idx;
        lastFile = name;
      }
    }
    file = root.openNextFile();
  }
  root.close();

  if (lastFile.length() == 0) return "";

  File f = SD_MMC.open("/history/" + lastFile);
  if (!f) return "";
  String content = f.readString();
  f.close();
  maxArchiveIndex = maxIdx;
  archiveIndex = maxIdx;
  return content;
}

void saveToSD(camera_fb_t *fb, const String& answer, int photoIndex) {
  if (!sdMounted) return;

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

String sendToAPI(camera_fb_t *fb) {
  if (!wifiConnected || apiUrl.length() == 0 || apiKey.length() == 0) {
    return "Ошибка: нет подключения к сети или не выполнены настройки.";
  }

  String base64Image = base64::encode(fb->buf, fb->len);
  String prompt = "Реши задачу с фото кратко и по шагам.";

  String payload = "{\"model\":\"" + apiModel + "\",\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"" + prompt + "\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64," + base64Image + "\"}}]}],\"max_tokens\":1000}";

  HTTPClient http;
  WiFiClientSecure client;
  client.setInsecure();

  if (!http.begin(client, apiUrl)) {
    return "Ошибка: не удалось подключиться к API.";
  }

  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", "Bearer " + apiKey);
  http.setTimeout(30000);

  int httpCode = http.POST(payload);
  String response = "";

  if (httpCode == HTTP_CODE_OK) {
    String res = http.getString();
    int start = res.indexOf("\"content\":\"");
    if (start != -1) {
      start += 11;
      int end = res.indexOf("\"", start);
      while (end != -1 && res.charAt(end - 1) == '\\') {
        end = res.indexOf("\"", end + 1);
      }
      if (end != -1) {
        response = res.substring(start, end);
        response.replace("\\n", "\n");
        response.replace("\\\"", "\"");
      } else {
        response = "Ошибка парсинга ответа.";
      }
    } else {
      response = "Ошибка парсинга ответа.";
    }
  } else {
    response = "Ошибка HTTP: " + String(httpCode);
  }

  http.end();
  return response;
}

int countLines(const String& text) {
  int lines = 0;
  int x = 0;
  int charWidth = 6;
  int maxWidth = 300;

  for (int i = 0; i < (int)text.length(); i++) {
    if (text[i] == '\n') {
      lines++;
      x = 0;
    } else {
      x += charWidth;
      if (x >= maxWidth) {
        lines++;
        x = charWidth;
      }
    }
  }
  return lines + 1;
}

String getLines(const String& text, int startLine, int endLine) {
  String result = "";
  int currentLine = 0;
  int x = 0;
  int charWidth = 6;
  int maxWidth = 300;

  for (int i = 0; i < (int)text.length(); i++) {
    if (text[i] == '\n') {
      if (currentLine >= startLine && currentLine < endLine) {
        result += '\n';
      }
      currentLine++;
      x = 0;
      if (currentLine >= endLine) break;
    } else {
      if (currentLine >= startLine && currentLine < endLine) {
        result += text[i];
      }
      x += charWidth;
      if (x >= maxWidth) {
        currentLine++;
        x = charWidth;
        if (currentLine >= endLine) break;
        if (currentLine >= startLine) {
          result += '\n';
        }
      }
    }
  }
  return result;
}

void drawScrollbar() {
  int barX = 310;
  int barY = 25;
  int barHeight = 180;
  int thumbHeight = 20;
  if (totalPages > 1) {
    thumbHeight = barHeight / totalPages;
    if (thumbHeight < 10) thumbHeight = 10;
  }
  int thumbY = barY;
  if (totalPages > 1) {
    thumbY = barY + (currentPage * (barHeight - thumbHeight)) / (totalPages - 1);
  }

  tft.fillRect(barX, barY, 5, barHeight, ST77XX_DARKGREY);
  tft.fillRect(barX, thumbY, 5, thumbHeight, ST77XX_WHITE);
}

void drawAnswerPage() {
  tft.fillScreen(ST77XX_BLACK);

  tft.fillRect(0, 0, 320, 20, tft.color565(0, 0, 180));
  drawTextCp1251(5, 6, "Ср:Кам", ST77XX_WHITE, 1);

  String pageText = "Стр. " + String(currentPage + 1) + "/" + String(totalPages);
  drawTextCp1251(120, 6, pageText, ST77XX_WHITE, 1);

  drawStatusIcons(280, 6);

  int y = 25;
  int linesPerPage = 10;
  int startLine = currentPage * linesPerPage;
  int endLine = startLine + linesPerPage;
  int totalLines = countLines(currentAnswer);
  if (endLine > totalLines) endLine = totalLines;

  String textToDisplay = getLines(currentAnswer, startLine, endLine);
  drawTextCp1251(5, y, textToDisplay, ST77XX_WHITE, 1);

  drawScrollbar();
}

int calculatePages(const String& text) {
  int lines = countLines(text);
  int linesPerPage = 10;
  return (lines + linesPerPage - 1) / linesPerPage;
}

void showAnswerScreen(const String& answer, bool archiveMode) {
  inViewfinder = false;
  currentAnswer = answer;
  isArchiveMode = archiveMode;
  currentPage = 0;
  totalPages = calculatePages(answer);
  drawAnswerPage();
}

int getNextPhotoIndex() {
  if (!sdMounted) return 0;
  if (!SD_MMC.exists("/history")) {
    SD_MMC.mkdir("/history");
    return 1;
  }
  File root = SD_MMC.open("/history");
  if (!root || !root.isDirectory()) {
    root.close();
    return 1;
  }

  int maxIdx = 0;
  File file = root.openNextFile();
  while (file) {
    String name = file.name();
    if (name.startsWith("photo_") && name.endsWith(".jpg")) {
      int idx = name.substring(6, name.length() - 4).toInt();
      if (idx > maxIdx) maxIdx = idx;
    }
    file = root.openNextFile();
  }
  root.close();
  return maxIdx + 1;
}

String getAnswerByIndex(int index) {
  if (!sdMounted) return "";
  String path = "/history/ans_" + String(index) + ".txt";
  File f = SD_MMC.open(path);
  if (!f) return "";
  String content = f.readString();
  f.close();
  return content;
}

void onUpButton();
void onDownButton();
void onMidButton();

void handleButtons() {
  static unsigned long lastDebounce = 0;
  static bool upPressed = false;
  static bool midPressed = false;
  static bool downPressed = false;

  bool upState = (digitalRead(BTN_UP) == LOW);
  bool midState = (digitalRead(BTN_MID) == LOW);
  bool downState = (digitalRead(BTN_DOWN) == LOW);

  if (millis() - lastDebounce > 50) {
    if (upState && !upPressed) {
      upPressed = true;
      lastDebounce = millis();
      onUpButton();
    } else if (!upState) {
      upPressed = false;
    }

    if (midState && !midPressed) {
      midPressed = true;
      lastDebounce = millis();
      onMidButton();
    } else if (!midState) {
      midPressed = false;
    }

    if (downState && !downPressed) {
      downPressed = true;
      lastDebounce = millis();
      onDownButton();
    } else if (!downState) {
      downPressed = false;
    }
  }
}

void onUpButton() {
  if (inViewfinder) {
    String lastAns = getLastAnswerFromSD();
    if (lastAns.length() > 0) {
      showAnswerScreen(lastAns, true);
    }
  } else {
    if (currentPage > 0) {
      currentPage--;
      drawAnswerPage();
    } else if (isArchiveMode) {
      archiveIndex--;
      if (archiveIndex < 0) archiveIndex = maxArchiveIndex;
      String ans = getAnswerByIndex(archiveIndex);
      if (ans.length() > 0) {
        currentAnswer = ans;
        currentPage = 0;
        totalPages = calculatePages(ans);
        drawAnswerPage();
      } else {
        archiveIndex++;
        if (archiveIndex > maxArchiveIndex) archiveIndex = 0;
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
      archiveIndex++;
      if (archiveIndex > maxArchiveIndex) archiveIndex = 0;
      String ans = getAnswerByIndex(archiveIndex);
      if (ans.length() > 0) {
        currentAnswer = ans;
        currentPage = 0;
        totalPages = calculatePages(ans);
        drawAnswerPage();
      } else {
        archiveIndex--;
        if (archiveIndex < 0) archiveIndex = maxArchiveIndex;
      }
    }
  }
}

void onMidButton() {
  if (inViewfinder) {
    takePhotoAndSend();
  } else {
    inViewfinder = true;
    tft.fillScreen(ST77XX_BLACK);
  }
}

void takePhotoAndSend() {
  sensor_t *s = esp_camera_sensor_get();
  if (s) {
    s->set_framesize(s, FRAMESIZE_SVGA);
  }
  delay(200);

  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) {
    drawTextCp1251(10, 10, "Ошибка камеры", ST77XX_RED, 1);
    delay(1000);
    return;
  }

  tft.fillScreen(ST77XX_BLACK);
  drawTextCp1251(10, 10, "Обработка...", ST77XX_YELLOW, 1);

  String answer = sendToAPI(fb);

  int photoIndex = getNextPhotoIndex();
  saveToSD(fb, answer, photoIndex);

  esp_camera_fb_return(fb);

  if (s) {
    s->set_framesize(s, FRAMESIZE_QVGA);
  }

  showAnswerScreen(answer, false);
}

void drawAPInfoScreen() {
  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);
  tft.setTextSize(2);

  tft.setTextColor(ST77XX_YELLOW);
  tft.setCursor(10, 15);
  tft.print(utf8ToCp1251("Режим настройки"));

  tft.setTextColor(ST77XX_CYAN);
  tft.setCursor(10, 55);
  tft.print(utf8ToCp1251("SSID:"));
  tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(10, 80);
  tft.print("ESP32-AI-Setup");

  tft.setTextColor(ST77XX_CYAN);
  tft.setCursor(10, 115);
  tft.print(utf8ToCp1251("Пароль:"));
  tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(10, 140);
  tft.print("12345678");

  tft.setTextColor(ST77XX_CYAN);
  tft.setCursor(10, 175);
  tft.print(utf8ToCp1251("Адрес:"));
  tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(10, 200);
  tft.print("192.168.4.1");
}

void setup() {
  Serial.begin(115200);

  pinMode(BTN_GND, OUTPUT);
  digitalWrite(BTN_GND, LOW);
  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_MID, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);

  hspi.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.init(240, 320);
  tft.setRotation(1);
  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);

  drawTextCp1251(10, 10, "Инициализация...", ST77XX_CYAN, 1);

  sdMounted = initSD();

  if (!initCamera()) {
    drawTextCp1251(10, 30, "Ошибка камеры!", ST77XX_RED, 1);
    while (1) {
      delay(100);
    }
  }

  prefs.begin("ai_config", false);
  wifiSSID = prefs.getString("ssid", "");
  wifiPass = prefs.getString("pass", "");
  apiUrl = prefs.getString("url", "");
  apiKey = prefs.getString("key", "");
  apiModel = prefs.getString("model", "gpt-4o-mini");
  prefs.end();

  bool enterSetupMode = false;
  if (wifiSSID.length() == 0) enterSetupMode = true;
  if (digitalRead(BTN_UP) == LOW) enterSetupMode = true;

  if (enterSetupMode) {
    startAPMode();
    apModeActive = true;
    drawAPInfoScreen();
    return;
  }

  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);
  tft.setTextSize(1);
  drawTextCp1251(10, 10, "Подключение к Wi-Fi...", ST77XX_YELLOW, 1);

  if (connectWiFi(10)) {
    wifiConnected = true;
    drawTextCp1251(10, 30, "Wi-Fi подключен", ST77XX_GREEN, 1);
    drawTextCp1251(10, 50, "IP: " + WiFi.localIP().toString(), ST77XX_WHITE, 1);
    delay(800);
  } else {
    drawTextCp1251(10, 30, "Ошибка Wi-Fi", ST77XX_RED, 1);
    drawTextCp1251(10, 50, "Запуск режима настройки...", ST77XX_YELLOW, 1);
    delay(1500);

    startAPMode();
    apModeActive = true;
    drawAPInfoScreen();
    return;
  }

  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  TJpgDec.setCallback(tft_output);

  inViewfinder = true;
  delay(300);
}

void loop() {
  if (apModeActive) {
    dnsServer.processNextRequest();
    server.handleClient();
    delay(1);
    return;
  }

  if (inViewfinder) {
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
