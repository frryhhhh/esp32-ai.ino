#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <TJpg_Decoder.h>
#include "esp_camera.h"
#include "mbedtls/base64.h"

// === ПИНЫ ЭКРАНА ST7789 ===
#define TFT_CS   21
#define TFT_DC   47
#define TFT_RST  48
#define TFT_MOSI 38
#define TFT_SCLK 39

// === ПИНЫ КНОПОК ===
#define BTN_UP   1
#define BTN_MID  2
#define BTN_DOWN 42
#define BTN_GND  41 // Виртуальный GND для кнопок

// === ПИНЫ КАМЕРЫ (ESP32-S3 WROOM N16R8 CAM) ===
#define PWDN_GPIO_NUM  -1
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM  15
#define SIOD_GPIO_NUM  4
#define SIOC_GPIO_NUM  5
#define Y9_GPIO_NUM    16
#define Y8_GPIO_NUM    17
#define Y7_GPIO_NUM    18
#define Y6_GPIO_NUM    12
#define Y5_GPIO_NUM    10
#define Y4_GPIO_NUM    8
#define Y3_GPIO_NUM    9
#define Y2_GPIO_NUM    11
#define VSYNC_GPIO_NUM 6
#define HREF_GPIO_NUM  7
#define PCLK_GPIO_NUM  13

SPIClass spi = SPIClass(HSPI);
Adafruit_ST7789 tft = Adafruit_ST7789(&spi, TFT_CS, TFT_DC, TFT_RST);
Preferences prefs;
WebServer server(80);

String cfg_ssid, cfg_pass, cfg_url, cfg_key, cfg_model;
String answerText = "";
int scrollPos = 0;
bool previewMode = true;
bool configMode = false;

String utf8rus(String source) {
  int i, k;
  String target;
  unsigned char n;
  char m[2] = { '0', '\0' };
  k = source.length(); i = 0;
  while (i < k) {
    n = source[i]; i++;
    if (n >= 0xC0) {
      switch (n) {
        case 0xD0: {
          n = source[i]; i++;
          if (n == 0x81) { n = 0xA8; break; }
          if (n >= 0x90 && n <= 0xBF) n = n + 0x30;
          break;
        }
        case 0xD1: {
          n = source[i]; i++;
          if (n == 0x91) { n = 0xB8; break; }
          if (n >= 0x80 && n <= 0x8F) n = n + 0x70;
          break;
        }
      }
    }
    m[0] = n; target = target + String(m);
  }
  return target;
}

bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
  if (y >= tft.height()) return 0;
  tft.drawRGBBitmap(x, y, bitmap, w, h);
  return 1;
}

void showStatus(String msg, uint16_t color = ST77XX_WHITE) {
  Serial.println("[STATUS] " + msg);
  tft.fillScreen(ST77XX_BLACK);
  tft.setCursor(6, 10);
  tft.setTextColor(color);
  tft.setTextSize(2);
  tft.cp437(true);
  tft.println(utf8rus(msg));
}

void drawAnswer() {
  tft.fillScreen(ST77XX_BLACK);
  tft.cp437(true);
  tft.setTextSize(2);
  tft.fillRect(0, 0, 320, 22, ST77XX_BLUE);
  tft.setCursor(4, 3);
  tft.setTextColor(ST77XX_WHITE);
  tft.print(utf8rus("Ср:Камера | Вверх/Вниз:Текст"));

  tft.setCursor(4, 28);
  String rus = utf8rus(answerText);
  if (scrollPos >= (int)rus.length()) scrollPos = 0;
  tft.println(rus.substring(scrollPos));
}

void handleRoot() {
  String html = "<!DOCTYPE html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
  html += "<style>body{font-family:sans-serif;background:#111;color:#fff;padding:20px}input,button{width:100%;padding:10px;margin:6px 0;border-radius:6px;border:none;box-sizing:border-box}button{background:#28a745;color:#fff;font-size:16px}</style></head><body>";
  html += "<h2>Настройка ИИ-камеры</h2><form action='/save' method='POST'>";
  html += "Имя Wi-Fi (точка доступа):<input name='ssid' value='" + cfg_ssid + "'>";
  html += "Пароль Wi-Fi:<input name='pass' type='password' value='" + cfg_pass + "'>";
  html += "URL API:<input name='url' value='" + cfg_url + "'>";
  html += "API Ключ:<input name='key' value='" + cfg_key + "'>";
  html += "Модель:<input name='model' value='" + cfg_model + "'>";
  html += "<button type='submit'>Сохранить и перезагрузить</button></form></body></html>";
  server.send(200, "text/html", html);
}

void handleSave() {
  prefs.putString("ssid", server.arg("ssid"));
  prefs.putString("pass", server.arg("pass"));
  prefs.putString("url", server.arg("url"));
  prefs.putString("key", server.arg("key"));
  prefs.putString("model", server.arg("model"));
  server.send(200, "text/html; charset=utf-8", "<h3>Сохранено! Перезагрузка...</h3>");
  delay(1000);
  ESP.restart();
}

void startPortal() {
  configMode = true;
  WiFi.mode(WIFI_AP);
  WiFi.softAP("ESP32-AI-Setup", "12345678");
  server.on("/", handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.begin();
  Serial.println("AP Started: ESP32-AI-Setup / Pass: 12345678 / IP: 192.168.4.1");
  showStatus("Режим настройки!\n\nWi-Fi: ESP32-AI-Setup\nПароль: 12345678\nСайт: 192.168.4.1", ST77XX_YELLOW);
}

void setupCamera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM; config.pin_d1 = Y3_GPIO_NUM; config.pin_d2 = Y4_GPIO_NUM; config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM; config.pin_d5 = Y7_GPIO_NUM; config.pin_d6 = Y8_GPIO_NUM; config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM; config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM; config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM; config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM; config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = FRAMESIZE_QVGA;
  config.jpeg_quality = 10;
  config.fb_count = 2;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.grab_mode = CAMERA_GRAB_LATEST;
  esp_camera_init(&config);
}

String askAI(camera_fb_t* fb) {
  size_t outLen = 0;
  mbedtls_base64_encode(NULL, 0, &outLen, fb->buf, fb->len);
  unsigned char* b64 = (unsigned char*)ps_malloc(outLen + 1);
  if (!b64) return "Ошибка PSRAM";
  mbedtls_base64_encode(b64, outLen + 1, &outLen, fb->buf, fb->len);
  b64[outLen] = 0;

  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.begin(client, cfg_url);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", "Bearer " + cfg_key);
  http.setTimeout(30000);

  String payload = "{\"model\":\"" + cfg_model + "\",\"messages\":[{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"Реши задачу с фото кратко, по шагам и без лишнего текста.\"},{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:image/jpeg;base64," + String((char*)b64) + "\"}}]}],\"max_tokens\":500}";
  free(b64);

  int code = http.POST(payload);
  String res = "Ошибка сети: " + String(code);
  if (code == 200) {
    DynamicJsonDocument doc(12288);
    deserializeJson(doc, http.getString());
    res = doc["choices"][0]["message"]["content"].as<String>();
  }
  http.end();
  return res;
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println("\n=== ESP32-S3 AI CAM STARTING ===");

  pinMode(BTN_GND, OUTPUT);
  digitalWrite(BTN_GND, LOW);

  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_MID, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);

  spi.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  tft.init(240, 320);
  tft.setRotation(1);

  TJpgDec.setJpgScale(1);
  TJpgDec.setSwapBytes(true);
  TJpgDec.setCallback(tft_output);

  prefs.begin("ai_cam", false);
  cfg_ssid = prefs.getString("ssid", "");
  cfg_pass = prefs.getString("pass", "");
  cfg_url  = prefs.getString("url", "https://proxyapi.ru");
  cfg_key  = prefs.getString("key", "");
  cfg_model = prefs.getString("model", "gpt-4o-mini");

  if (digitalRead(BTN_UP) == LOW || cfg_ssid == "") {
    startPortal();
    return;
  }

  showStatus("Подключение к Wi-Fi:\n" + cfg_ssid);
  WiFi.begin(cfg_ssid.c_str(), cfg_pass.c_str());
  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 30) {
    delay(400);
    tries++;
  }

  if (WiFi.status() != WL_CONNECTED) {
    startPortal();
    return;
  }

  setupCamera();
}

void loop() {
  if (configMode) {
    server.handleClient();
    return;
  }

  if (previewMode) {
    camera_fb_t* fb = esp_camera_fb_get();
    if (fb) {
      TJpgDec.drawJpg(0, 0, fb->buf, fb->len);
      esp_camera_fb_return(fb);
    }
    tft.fillRect(0, 218, 320, 22, ST77XX_BLACK);
    tft.setCursor(10, 221);
    tft.setTextColor(ST77XX_GREEN);
    tft.setTextSize(2);
    tft.cp437(true);
    tft.print(utf8rus("Средняя кнопка: Снять фото"));

    if (digitalRead(BTN_MID) == LOW) {
      previewMode = false;
      scrollPos = 0;
      sensor_t* s = esp_camera_sensor_get();
      s->set_framesize(s, FRAMESIZE_SVGA);
      delay(150);

      camera_fb_t* hq = esp_camera_fb_get();
      showStatus("Отправка фото в ИИ...", ST77XX_CYAN);
      if (hq) {
        answerText = askAI(hq);
        esp_camera_fb_return(hq);
      } else {
        answerText = "Ошибка камеры";
      }
      s->set_framesize(s, FRAMESIZE_QVGA);
      drawAnswer();
      delay(400);
    }
  } else {
    if (digitalRead(BTN_MID) == LOW) {
      previewMode = true;
      delay(350);
    }
    if (digitalRead(BTN_DOWN) == LOW) {
      scrollPos += 140;
      drawAnswer();
      delay(250);
    }
    if (digitalRead(BTN_UP) == LOW && scrollPos > 0) {
      scrollPos = max(0, scrollPos - 140);
      drawAnswer();
      delay(250);
    }
  }
}
