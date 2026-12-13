/*
 * ============================================================
 * ESP32-S3-WROOM-1 N16R8 CAM — AI Camera Device v6
 * Часть 1: Пины, константы, переменные, прототипы, setup, loop
 * ============================================================
 * Display: ST7789 320x240 (HSPI 40MHz) via GFXcanvas16
 * Camera: OV3660 dual-pinout fallback
 * Storage: LittleFS | Memory: 8MB OPI PSRAM
 * ============================================================
 */

#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <U8g2_for_Adafruit_GFX.h>
#include <TJpg_Decoder.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <esp_camera.h>
#include <Preferences.h>
#include <time.h>
#include <esp_wifi.h>
#include <esp_heap_caps.h>
#include <mbedtls/base64.h>
#include <ArduinoJson.h>

#include "soc/soc.h"
#include "soc/rtc_cntl_reg.h"
#include "esp_private/brownout.h"

// ============================================================
// PIN DEFINITIONS
// ============================================================

// Display ST7789 (HSPI)
#define TFT_SCLK  46
#define TFT_MOSI  45
#define TFT_CS    21
#define TFT_DC    47
#define TFT_RST   43

// Buttons
#define BTN_UP    1
#define BTN_MID   2
#define BTN_DOWN  42
#define BTN_GND   41

// NeoPixel
#define NEO_PIN   48

// Battery ADC
#define BAT_PIN   14

// Camera pinout #1 (primary)
#define CAM1_PWDN    -1
#define CAM1_RESET   -1
#define CAM1_XCLK    15
#define CAM1_SIOD    4
#define CAM1_SIOC    5
#define CAM1_D7      16
#define CAM1_D6      17
#define CAM1_D5      18
#define CAM1_D4      12
#define CAM1_D3      10
#define CAM1_D2      8
#define CAM1_D1      9
#define CAM1_D0      11
#define CAM1_VSYNC   6
#define CAM1_HREF    7
#define CAM1_PCLK    13

// Camera pinout #2 (alternate for OV3660)
#define CAM2_PWDN    -1
#define CAM2_RESET   -1
#define CAM2_XCLK    10
#define CAM2_SIOD    40
#define CAM2_SIOC    39
#define CAM2_D7      48
#define CAM2_D6      11
#define CAM2_D5      12
#define CAM2_D4      14
#define CAM2_D3      16
#define CAM2_D2      18
#define CAM2_D1      17
#define CAM2_D0      15
#define CAM2_VSYNC   38
#define CAM2_HREF    47
#define CAM2_PCLK    13

// ============================================================
// CONSTANTS & COLORS
// ============================================================

#define SCREEN_W        320
#define SCREEN_H        240
#define STATUS_BAR_H    20
#define SPI_SPEED       40000000
#define HOLD_THRESHOLD  500
#define TOTAL_PIXELS    (SCREEN_W * SCREEN_H)
#define TAB_INDENT      18
#define BACK_COOLDOWN   600

#define COL_BLACK       0x0000
#define COL_WHITE       0xFFFF
#define COL_CYAN        0x04FF
#define COL_ORANGE      0xFA60
#define COL_DARK_GRAY   0x18E3
#define COL_MID_GRAY    0x4208
#define COL_GREEN       0x07E0
#define COL_RED         0xF800
#define COL_BLUE        0x001F
#define COL_YELLOW      0xFFE0
#define COL_PURPLE      0x780F
#define COL_TEAL        0x0410
#define COL_MINT        0x07F3
#define COL_LIGHT_GRAY  0x7BEF
#define COL_GOLD        0xFBE0
#define COL_PINK        0xF81F
#define COL_DEEP_BG     0x0841

// ============================================================
// ENUMS
// ============================================================

enum AppState {
    STATE_LOCK_SCREEN, STATE_DESKTOP, STATE_CAMERA, STATE_AI_CHAT,
    STATE_SETTINGS, STATE_CUSTOMIZE, STATE_WIFI_SETUP, STATE_LOCK_STYLE,
    STATE_RGB_MENU, STATE_DIAGNOSTICS, STATE_GAMES_MENU,
    STATE_SNAKE, STATE_FLAPPY, STATE_PONG, STATE_BOTTLE
};

enum DesktopLayout { LAYOUT_VERTICAL, LAYOUT_CENTERED, LAYOUT_GRID };

enum RGBMode {
    RGB_OFF, RGB_WHITE, RGB_RED, RGB_GREEN, RGB_BLUE, RGB_YELLOW,
    RGB_PURPLE, RGB_TEAL, RGB_RAINBOW, RGB_BREATHE, RGB_STROBE_MENU,
    RGB_STROBE_IMPULSE, RGB_STROBE_POLICE, RGB_STROBE_DPS,
    RGB_STROBE_AMBULANCE, RGB_STROBE_FSO, RGB_STROBE_CLUB,
    RGB_STROBE_FIRE, RGB_STROBE_CYBER, RGB_STROBE_BEACON,
    RGB_STROBE_MATRIX, RGB_STROBE_RAINBOW
};

// ============================================================
// GLOBAL OBJECTS
// ============================================================

SPIClass hspi(HSPI);
Adafruit_ST7789 tft = Adafruit_ST7789(&hspi, TFT_CS, TFT_DC, TFT_RST);
GFXcanvas16 canvas(SCREEN_W, SCREEN_H);
U8G2_FOR_ADAFRUIT_GFX u8g2;
WebServer server(80);
Preferences prefs;

// ============================================================
// GLOBAL STATE
// ============================================================

AppState currentState = STATE_LOCK_SCREEN;
AppState previousState = STATE_LOCK_SCREEN;

// Time
char timeStr[6] = "00:00";
unsigned long lastTimeUpdate = 0;

// Battery
float batteryVoltage = 4.2;
int batteryPercent = 100;

// Wi-Fi
bool wifiConnected = false;
String wifiSSID = "", wifiPass = "";
String apiKey = "";
String apiModel = "qwen/qwen2.5-vl-72b-instruct:free";
String apiUrl = "https://openrouter.ai";
bool apMode = false;

// Settings
bool ecoMode = false;
uint8_t desktopStyle = 0; // 0=с иконками, 1=компактный без иконок

// Customization
uint16_t colHighlight = COL_CYAN;
uint16_t colText = COL_WHITE;
uint16_t colNeural = COL_ORANGE;
uint8_t fontSize = 1;
DesktopLayout desktopLayout = LAYOUT_VERTICAL;
uint8_t sectionOrder[4] = {0, 1, 2, 3};
bool strobeExpanded = false;

// UI navigation
int menuIndex = 0;
int settingsIndex = 0;
int rgbIndex = 0, rgbScrollOffset = 0;
int gameIndex = 0;
int lastMenuIndex = -1;

// Button handling
unsigned long lastAutoRepeat = 0;
unsigned long btnDownTime[3] = {0, 0, 0};
bool btnHeld[3] = {false, false, false};
bool btnPressed[3] = {false, false, false};
int btnState[3] = {HIGH, HIGH, HIGH};

// Back button cooldown (iron cooldown 600ms)
unsigned long lastBackTime = 0;
bool waitMidRelease = false;

// Personalization accordion
int custIndex = 0;
int custExpandedIdx = -1;
int custSubIdx = 0;
int custScrollOffset = 0;

// RGB
RGBMode currentRGB = RGB_OFF;
unsigned long lastRGBUpdate = 0;

// Camera
bool cameraInitialized = false;

// AI Chat
String aiResponse = "";
uint8_t* aiPhotoBuf = nullptr;
uint32_t aiPhotoLen = 0;
int aiTotalPages = 1, aiCurrentPage = 0;

// AI Keyboard
bool aiBarFocus = false;
bool aiKeyboardActive = false;
int aiBarSelection = 0;
int aiKeyboardType = 0;
int kbCursor = 0;
String aiInputText = "";

// Lock screen / Wallpaper images (in PSRAM)
uint8_t* lockScreenBuf = nullptr;
uint32_t lockScreenLen = 0;
uint8_t* wallpaperBuf = nullptr;
uint32_t wallpaperLen = 0;
bool hasLockScreen = false, hasWallpaper = false;
bool isMjpeg = false;
unsigned long lastFrameTime = 0;
uint32_t mjpegFrameOffset = 0;
uint32_t mjpegNextFrameOffset = 0;

// --- Games state ---

// Snake
#define SNAKE_GRID_W 20
#define SNAKE_GRID_H 13
#define SNAKE_CELL_SIZE 16
int snakeX[200], snakeY[200];
int snakeLen = 3, snakeDir = 0, foodX, foodY, snakeScore = 0;
bool snakeGameOver = false;
unsigned long lastSnakeMove = 0;

// Flappy Bird
float birdY = 120.0f, birdVel = 0.0f;
int pipeX[2] = {320, 480}, pipeGap[2] = {80, 120};
int flappyScore = 0;
bool flappyGameOver = false;
unsigned long lastFlappyUpdate = 0;

// Pong
int paddleY = 100, aiPaddleY = 100;
float ballX = 160, ballY = 120, ballVX = 2.5f, ballVY = 1.5f;
int playerScore = 0, aiScore = 0;
bool pongGameOver = false;
unsigned long lastPongUpdate = 0;

// Bottle Flip
float bottleX, bottleY, bottleVX, bottleVY;
float bottleAngle, bottleAngVel;
bool bottleFlying = false, bottleGameOver = false;
int bottleScore = 0, throwPower = 10;
int currentPlatform = 0, cameraOffsetX = 0;
#define NUM_PLATFORMS 5
int platX[NUM_PLATFORMS], platY[NUM_PLATFORMS], platW[NUM_PLATFORMS];
unsigned long lastBottleUpdate = 0;

// ============================================================
// FORWARD DECLARATIONS
// ============================================================

void pushCanvas();
void setUIFont();
void removeLastUTF8Char(String &s);

void drawStatusBar();
void drawLockScreen();
void drawDesktop();
void drawCamera();
void drawAIChat();
void drawAIChatPage();
void drawAIKeyboard();
void handleKeyInput();
void drawSettings();
void drawCustomize();
void drawWiFiSetup();
void drawLockStyle();
void drawRGBMenu();
void drawDiagnostics();
void drawGamesMenu();
void drawSnake();
void drawFlappy();
void drawPong();
void drawBottle();

void initCamera();
void deinitCamera();
void takePhoto();
void sendToAI();
void sendTextToAI(String text);
void sendRequestToAPI(String jsonPayload);
void cameraStreamLoop();
void findNextMjpegFrame();
void drawMjpegFrame();

void handleButtons();
void handleShortPress(int btn);
void handleLongPress(int btn);
void handleMidLongRelease(unsigned long duration);
void handleStateTransition(AppState newState);
void handleSettingsSelect();
void handleCustomizeSubSelect();
void handleRGBSelect();
void handleGameSelect();
void updateRGB();
void redrawCurrentState();

bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap);
void loadImagesFromLittleFS();
void setupWiFiAP();
void connectToSavedWiFi();
void savePreferences();
void loadPreferences();

// Icons (vector, drawn on canvas)
void drawIconCamera(int cx, int cy, uint16_t color);
void drawIconNeural(int cx, int cy, uint16_t color);
void drawIconSettings(int cx, int cy, uint16_t color);
void drawIconGame(int cx, int cy, uint16_t color);
void drawWifiArcs(int cx, int cy, uint16_t color);
void drawBattery(int x, int y, int percent);

// Games
void initSnake();
void placeFood();
void updateSnake();
void initFlappy();
void updateFlappy();
void initPong();
void updatePong();
void initBottle();
void updateBottle();
void launchBottle();
void drawBottleSprite(float x, float y, float angle);

int getSubItemCount(int idx);

// ============================================================
// SETUP
// ============================================================

void setup() {
    // 1) Disable brownout detector FIRST
    esp_brownout_disable();

    Serial.begin(115200);
    delay(1000);

    // 2) Button pins
    pinMode(BTN_UP, INPUT_PULLUP);
    pinMode(BTN_MID, INPUT_PULLUP);
    pinMode(BTN_DOWN, INPUT_PULLUP);
    pinMode(BTN_GND, OUTPUT);
    digitalWrite(BTN_GND, LOW);

    // 3) Battery ADC
    pinMode(BAT_PIN, INPUT);
    analogSetAttenuation(ADC_11db);
    analogReadResolution(12);

    // 4) NeoPixel
    pinMode(NEO_PIN, OUTPUT);
    neopixelWrite(NEO_PIN, 0, 0, 0);

    // 5) Display init (HSPI)
    hspi.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
    tft.init(240, 320);
    tft.setSPISpeed(SPI_SPEED);
    tft.invertDisplay(true);
    tft.setRotation(1);
    tft.fillScreen(COL_BLACK);

    // 6) U8g2 binds to canvas (not tft!)
    u8g2.begin(canvas);
    u8g2.setFontMode(1);
    u8g2.setFontDirection(0);

    // 7) TJpgDec renders into canvas
    TJpgDec.setJpgScale(1);
    TJpgDec.setSwapBytes(false);
    TJpgDec.setCallback(tft_output);

    // 8) Preferences
    loadPreferences();

    // 9) LittleFS
    if (!LittleFS.begin(true)) {
        Serial.println("LittleFS mount failed");
    }
    loadImagesFromLittleFS();

    // 10) Connect to saved Wi-Fi (before AP)
    connectToSavedWiFi();

    if (wifiConnected) {
        configTime(3 * 3600, 0, "pool.ntp.org", "time.nist.gov");
    }

    // 11) Start AP only if Wi-Fi not configured (first boot)
    if (wifiSSID.length() == 0) {
        setupWiFiAP();
    }
    
    // 12) Initial screen
    currentState = STATE_LOCK_SCREEN;
    drawLockScreen();
    pushCanvas();
}

// ============================================================
// LOOP
// ============================================================

void loop() {
    handleButtons();

    // NTP time update every 10s
    if (millis() - lastTimeUpdate > 10000) {
        struct tm timeinfo;
        if (getLocalTime(&timeinfo, 50)) {
            sprintf(timeStr, "%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
        }
        wifiConnected = (WiFi.status() == WL_CONNECTED);
        if (currentState != STATE_LOCK_SCREEN && currentState != STATE_CAMERA) {
            drawStatusBar();
            pushCanvas();
        }
        lastTimeUpdate = millis();
    }

    // Battery reading
    int raw = analogRead(BAT_PIN);
    batteryVoltage = (raw / 4095.0) * 3.3 * 2.0;
    if (batteryVoltage < 2.0) {
        batteryPercent = 100; // divider not connected
    } else {
        batteryPercent = map((int)(batteryVoltage * 100), 300, 420, 0, 100);
        if (batteryPercent > 100) batteryPercent = 100;
        if (batteryPercent < 0) batteryPercent = 0;
    }

    // RGB update (non-blocking)
    if (currentRGB != RGB_OFF) updateRGB();

    // State-specific updates
    switch (currentState) {
        case STATE_LOCK_SCREEN:
            if (isMjpeg && hasLockScreen && millis() - lastFrameTime > 50) {
                drawMjpegFrame();
                pushCanvas();
                lastFrameTime = millis();
            }
            break;

        case STATE_CAMERA:
            cameraStreamLoop();
            break;

        case STATE_SNAKE:
            if (!snakeGameOver && millis() - lastSnakeMove > 150) {
                updateSnake();
                lastSnakeMove = millis();
            }
            break;

        case STATE_FLAPPY:
            if (!flappyGameOver && millis() - lastFlappyUpdate > 30) {
                updateFlappy();
                lastFlappyUpdate = millis();
            }
            break;

        case STATE_PONG:
            if (!pongGameOver && millis() - lastPongUpdate > 16) {
                updatePong();
                lastPongUpdate = millis();
            }
            break;

        case STATE_BOTTLE:
            if (bottleFlying && !bottleGameOver && millis() - lastBottleUpdate > 16) {
                updateBottle();
                lastBottleUpdate = millis();
            }
            break;

        default:
            break;
    }

    // Web server
    if (apMode) server.handleClient();

    delay(1);
}

// ============================================================
// PUSH CANVAS (double-buffer flush, zero flicker)
// ============================================================

void pushCanvas() {
    tft.startWrite();
    tft.setAddrWindow(0, 0, SCREEN_W, SCREEN_H);
    // writePixels(data, len, block, bigEndian=false)
    tft.writePixels(canvas.getBuffer(), TOTAL_PIXELS, true, false);
    tft.endWrite();
}

// ============================================================
// TJpgDec callback → draws JPEG into canvas
// ============================================================

bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t* bitmap) {
    canvas.drawRGBBitmap(x, y, bitmap, w, h);
    return 1;
}

// ============================================================
// SET UI FONT (applies chosen font size everywhere)
// ============================================================

void setUIFont() {
    switch (fontSize) {
        case 0: u8g2.setFont(u8g2_font_6x12_t_cyrillic); break;
        case 1: u8g2.setFont(u8g2_font_6x13_t_cyrillic); break;
        case 2: u8g2.setFont(u8g2_font_8x13_t_cyrillic); break;
    }
}

// ============================================================
// UTF-8 aware backspace (removes 2 bytes for Cyrillic)
// ============================================================

void removeLastUTF8Char(String &s) {
    if (s.length() == 0) return;
    int len = s.length();
    if (len >= 2) {
        uint8_t b1 = (uint8_t)s[len - 2];
        uint8_t b2 = (uint8_t)s[len - 1];
        // 2-byte UTF-8 sequence: 110xxxxx 10xxxxxx
        if ((b1 & 0xE0) == 0xC0 && (b2 & 0xC0) == 0x80) {
            s.remove(len - 2, 2);
            return;
        }
    }
    s.remove(len - 1, 1);
}
// ============================================================
// BUTTON HANDLING (iron cooldown 600ms + auto-repeat)
// ============================================================

void handleButtons() {
    int pins[3] = {BTN_UP, BTN_MID, BTN_DOWN};

    // Check if MID button physically released AND cooldown passed
    if (waitMidRelease) {
        if (digitalRead(BTN_MID) == HIGH && millis() - lastBackTime > BACK_COOLDOWN) {
            waitMidRelease = false;
        }
    }

    for (int i = 0; i < 3; i++) {
        int reading = digitalRead(pins[i]);

        // Skip MID button entirely while in cooldown
        if (i == 1 && waitMidRelease) continue;

        if (reading == LOW && btnState[i] == HIGH) {
            // Button pressed
            btnState[i] = LOW;
            btnDownTime[i] = millis();
            btnPressed[i] = true;
            btnHeld[i] = false;
        } else if (reading == HIGH && btnState[i] == LOW) {
            // Button released
            btnState[i] = HIGH;
            unsigned long pressDuration = millis() - btnDownTime[i];

            if (pressDuration < HOLD_THRESHOLD && btnPressed[i]) {
                handleShortPress(i);
            } else if (btnHeld[i] && i == 1) {
                handleMidLongRelease(pressDuration);
            }
            btnPressed[i] = false;
            btnHeld[i] = false;
        } else if (reading == LOW && btnState[i] == LOW) {
            // Button held
            unsigned long held = millis() - btnDownTime[i];

            if (!btnHeld[i] && held >= HOLD_THRESHOLD) {
                btnHeld[i] = true;
                // For AI_CHAT, long-press is handled on release (to distinguish 500 vs 1500ms)
                if (i == 1 && currentState != STATE_AI_CHAT) {
                    handleLongPress(i);
                }
            }

            // Auto-repeat for UP/DOWN: start after 350ms, repeat every 120ms
            if ((i == 0 || i == 2) && held > 350) {
                if (millis() - lastAutoRepeat > 120) {
                    lastAutoRepeat = millis();
                    handleShortPress(i);
                }
            }
        }
    }
}

void handleMidLongRelease(unsigned long duration) {
    waitMidRelease = true;
    lastBackTime = millis();

    if (currentState == STATE_AI_CHAT) {
        if (duration >= 1500) {
            // Focus on keyboard selector in status bar
            aiBarFocus = true;
            aiKeyboardActive = false;
            aiBarSelection = 0;
            drawAIChat();
            pushCanvas();
        } else if (duration >= 500) {
            // Back to desktop
            aiBarFocus = false;
            aiKeyboardActive = false;
            handleStateTransition(STATE_DESKTOP);
        }
    } else if (currentState == STATE_CUSTOMIZE && custExpandedIdx >= 0) {
        // Collapse accordion on long press
        custExpandedIdx = -1;
        custSubIdx = 0;
        custScrollOffset = 0;
        drawCustomize();
        pushCanvas();
    } else {
        handleLongPress(1);
    }
}

void handleLongPress(int btn) {
    if (btn == 1) {
        waitMidRelease = true;
        lastBackTime = millis();

        switch (currentState) {
            case STATE_CUSTOMIZE:
            case STATE_RGB_MENU:
            case STATE_LOCK_STYLE:
            case STATE_DIAGNOSTICS:
            case STATE_WIFI_SETUP:
                handleStateTransition(STATE_SETTINGS); break;
            case STATE_CAMERA:
                deinitCamera(); handleStateTransition(STATE_DESKTOP); break;
            case STATE_AI_CHAT:
            case STATE_SETTINGS:
            case STATE_GAMES_MENU:
            case STATE_SNAKE:
            case STATE_FLAPPY:
            case STATE_PONG:
            case STATE_BOTTLE:
                handleStateTransition(STATE_DESKTOP); break;
            case STATE_DESKTOP:
                handleStateTransition(STATE_LOCK_SCREEN); break;
            default: break;
        }
    }
}

// ============================================================
// SHORT PRESS (all states)
// ============================================================

void handleShortPress(int btn) {
    switch (currentState) {
        case STATE_LOCK_SCREEN:
            if (btn == 1) handleStateTransition(STATE_DESKTOP);
            break;

        case STATE_DESKTOP:
            if (btn == 0 && menuIndex > 0) { menuIndex--; drawDesktop(); pushCanvas(); }
            else if (btn == 2 && menuIndex < 3) { menuIndex++; drawDesktop(); pushCanvas(); }
            else if (btn == 1) {
                int sec = sectionOrder[menuIndex];
                if (sec == 0) handleStateTransition(STATE_CAMERA);
                else if (sec == 1) handleStateTransition(STATE_CAMERA);
                else if (sec == 2) handleStateTransition(STATE_SETTINGS);
                else if (sec == 3) handleStateTransition(STATE_GAMES_MENU);
            }
            break;

        case STATE_CAMERA:
            if (btn == 1) {
                takePhoto();
                deinitCamera();
                sendToAI();
                handleStateTransition(STATE_AI_CHAT);
            }
            break;

        case STATE_AI_CHAT:
            if (aiBarFocus) {
                if (btn == 0 || btn == 2) {
                    aiBarSelection = (aiBarSelection == 0) ? 1 : 0;
                    drawAIChat(); pushCanvas();
                } else if (btn == 1) {
                    aiBarFocus = false;
                    aiKeyboardActive = true;
                    aiKeyboardType = aiBarSelection;
                    kbCursor = 0;
                    aiInputText = "";
                    drawAIChat(); pushCanvas();
                }
            } else if (aiKeyboardActive) {
                int totalKeys = (aiKeyboardType == 0) ? 20 : 36;
                if (btn == 0) { kbCursor--; if (kbCursor < 0) kbCursor = totalKeys - 1; drawAIChat(); pushCanvas(); }
                else if (btn == 2) { kbCursor++; if (kbCursor >= totalKeys) kbCursor = 0; drawAIChat(); pushCanvas(); }
                else if (btn == 1) handleKeyInput();
            } else {
                if (btn == 0 && aiCurrentPage > 0) { aiCurrentPage--; drawAIChat(); pushCanvas(); }
                else if (btn == 2 && aiCurrentPage < aiTotalPages - 1) { aiCurrentPage++; drawAIChat(); pushCanvas(); }
            }
            break;

        case STATE_SETTINGS:
            if (btn == 0 && settingsIndex > 0) { settingsIndex--; drawSettings(); pushCanvas(); }
            else if (btn == 2 && settingsIndex < 5) { settingsIndex++; drawSettings(); pushCanvas(); }
            else if (btn == 1) handleSettingsSelect();
            break;

        case STATE_CUSTOMIZE:
            if (custExpandedIdx >= 0) {
                int subCount = getSubItemCount(custExpandedIdx);
                if (btn == 0) { custSubIdx--; if (custSubIdx < 0) custSubIdx = subCount - 1; drawCustomize(); pushCanvas(); }
                else if (btn == 2) { custSubIdx++; if (custSubIdx >= subCount) custSubIdx = 0; drawCustomize(); pushCanvas(); }
                else if (btn == 1) handleCustomizeSubSelect();
            } else {
                if (btn == 0 && custIndex > 0) { custIndex--; drawCustomize(); pushCanvas(); }
                else if (btn == 2 && custIndex < 6) { custIndex++; drawCustomize(); pushCanvas(); }
                else if (btn == 1) {
                    custExpandedIdx = custIndex;
                    custSubIdx = 0;
                    drawCustomize(); pushCanvas();
                }
            }
            break;

        case STATE_RGB_MENU: {
            int totalItems = strobeExpanded ? 22 : 11;
            if (btn == 0 && rgbIndex > 0) { rgbIndex--; drawRGBMenu(); pushCanvas(); }
            else if (btn == 2 && rgbIndex < totalItems - 1) { rgbIndex++; drawRGBMenu(); pushCanvas(); }
            else if (btn == 1) handleRGBSelect();
            break;
        }

        case STATE_GAMES_MENU:
            if (btn == 0 && gameIndex > 0) { gameIndex--; drawGamesMenu(); pushCanvas(); }
            else if (btn == 2 && gameIndex < 3) { gameIndex++; drawGamesMenu(); pushCanvas(); }
            else if (btn == 1) handleGameSelect();
            break;

        case STATE_SNAKE:
            if (btn == 0) snakeDir = (snakeDir + 3) % 4;
            else if (btn == 2) snakeDir = (snakeDir + 1) % 4;
            else if (btn == 1 && snakeGameOver) initSnake();
            break;

        case STATE_FLAPPY:
            if (btn == 1 || btn == 0) { if (flappyGameOver) initFlappy(); else birdVel = -4.5f; }
            break;

        case STATE_PONG:
            if (btn == 0) { paddleY -= 15; if (paddleY < STATUS_BAR_H) paddleY = STATUS_BAR_H; }
            else if (btn == 2) { paddleY += 15; if (paddleY > SCREEN_H - 40) paddleY = SCREEN_H - 40; }
            else if (btn == 1 && pongGameOver) initPong();
            break;

        case STATE_BOTTLE:
            if (btn == 0) { throwPower++; if (throwPower > 15) throwPower = 15; drawBottle(); pushCanvas(); }
            else if (btn == 2) { throwPower--; if (throwPower < 5) throwPower = 5; drawBottle(); pushCanvas(); }
            else if (btn == 1) {
                if (bottleGameOver) initBottle();
                else if (!bottleFlying) launchBottle();
            }
            break;

        default: break;
    }
}

// ============================================================
// STATE TRANSITIONS
// ============================================================

void handleStateTransition(AppState newState) {
    previousState = currentState;
    currentState = newState;
    menuIndex = 0;
    lastMenuIndex = -1;

    switch (newState) {
        case STATE_LOCK_SCREEN: drawLockScreen(); break;
        case STATE_DESKTOP: drawDesktop(); break;
        case STATE_CAMERA: initCamera(); drawCamera(); break;
        case STATE_AI_CHAT: aiBarFocus = false; aiKeyboardActive = false; drawAIChat(); break;
        case STATE_SETTINGS: settingsIndex = 0; drawSettings(); break;
        case STATE_CUSTOMIZE: custIndex = 0; custExpandedIdx = -1; custSubIdx = 0; custScrollOffset = 0; drawCustomize(); break;
        case STATE_WIFI_SETUP: if (!apMode) setupWiFiAP(); drawWiFiSetup(); break;
        case STATE_LOCK_STYLE: drawLockStyle(); break;
        case STATE_RGB_MENU: rgbIndex = 0; strobeExpanded = false; rgbScrollOffset = 0; drawRGBMenu(); break;
        case STATE_DIAGNOSTICS: drawDiagnostics(); break;
        case STATE_GAMES_MENU: gameIndex = 0; drawGamesMenu(); break;
        case STATE_SNAKE: initSnake(); drawSnake(); break;
        case STATE_FLAPPY: initFlappy(); drawFlappy(); break;
        case STATE_PONG: initPong(); drawPong(); break;
        case STATE_BOTTLE: initBottle(); drawBottle(); break;
        default: break;
    }
    pushCanvas();
}

void redrawCurrentState() {
    switch (currentState) {
        case STATE_LOCK_SCREEN: drawLockScreen(); break;
        case STATE_DESKTOP: drawDesktop(); break;
        case STATE_AI_CHAT: drawAIChat(); break;
        case STATE_SETTINGS: drawSettings(); break;
        case STATE_CUSTOMIZE: drawCustomize(); break;
        case STATE_RGB_MENU: drawRGBMenu(); break;
        case STATE_GAMES_MENU: drawGamesMenu(); break;
        case STATE_SNAKE: drawSnake(); break;
        case STATE_FLAPPY: drawFlappy(); break;
        case STATE_PONG: drawPong(); break;
        case STATE_BOTTLE: drawBottle(); break;
        default: break;
    }
    pushCanvas();
}

// ============================================================
// VECTOR ICONS (user reference design)
// ============================================================

// Wi-Fi: dot at bottom + 2 thick arcs above
void drawWifiArcs(int cx, int cy, uint16_t color) {
    canvas.fillCircle(cx, cy, 2, color);
    // Small arc (r=5)
    for (int angle = 225; angle <= 315; angle += 4) {
        float rad = angle * PI / 180.0;
        int px = cx + 5 * cos(rad);
        int py = cy + 5 * sin(rad);
        canvas.drawPixel(px, py, color);
        canvas.drawPixel(px, py - 1, color);
    }
    // Large arc (r=9)
    for (int angle = 225; angle <= 315; angle += 3) {
        float rad = angle * PI / 180.0;
        int px = cx + 9 * cos(rad);
        int py = cy + 9 * sin(rad);
        canvas.drawPixel(px, py, color);
        canvas.drawPixel(px, py - 1, color);
    }
}

// Battery: rounded rect + contact + fill + lightning
void drawBattery(int x, int y, int percent) {
    canvas.drawRoundRect(x, y, 24, 12, 3, COL_WHITE);
    canvas.drawRoundRect(x + 24, y + 3, 3, 6, 1, COL_WHITE);
    if (batteryVoltage < 2.0) {
        canvas.drawLine(x + 10, y + 2, x + 8, y + 6, COL_YELLOW);
        canvas.drawLine(x + 8, y + 6, x + 13, y + 6, COL_YELLOW);
        canvas.drawLine(x + 13, y + 6, x + 11, y + 10, COL_YELLOW);
    } else {
        int fillW = map(percent, 0, 100, 0, 22);
        if (fillW > 0) {
            uint16_t batCol = (percent > 20) ? COL_GREEN : COL_RED;
            canvas.fillRoundRect(x + 1, y + 1, fillW, 10, 2, batCol);
        }
    }
}

// Camera: body + trapezoid flash + double lens ring + viewfinder
void drawIconCamera(int cx, int cy, uint16_t color) {
    canvas.drawRoundRect(cx - 11, cy - 6, 22, 15, 3, color);
    canvas.drawLine(cx - 3, cy - 6, cx - 2, cy - 9, color);
    canvas.drawLine(cx + 3, cy - 6, cx + 2, cy - 9, color);
    canvas.drawLine(cx - 2, cy - 9, cx + 2, cy - 9, color);
    canvas.drawCircle(cx, cy + 1, 5, color);
    canvas.drawCircle(cx, cy + 1, 3, color);
    canvas.fillCircle(cx - 8, cy - 3, 1, color);
}

// Gamepad: rounded body + curved handles + D-pad + 4 diamond buttons
void drawIconGame(int cx, int cy, uint16_t color) {
    canvas.drawRoundRect(cx - 12, cy - 5, 24, 12, 5, color);
    canvas.drawCircle(cx - 11, cy + 3, 3, color);
    canvas.drawCircle(cx + 11, cy + 3, 3, color);
    canvas.fillRect(cx - 8, cy - 1, 6, 2, color);
    canvas.fillRect(cx - 6, cy - 3, 2, 6, color);
    canvas.fillCircle(cx + 5, cy - 3, 1, color);
    canvas.fillCircle(cx + 3, cy, 1, color);
    canvas.fillCircle(cx + 7, cy, 1, color);
    canvas.fillCircle(cx + 5, cy + 3, 1, color);
}

// Neural: chip with "AI" + 3 traces per side with round contacts
void drawIconNeural(int cx, int cy, uint16_t color) {
    canvas.drawRect(cx - 7, cy - 7, 14, 14, color);
    u8g2.setFont(u8g2_font_5x8_t_cyrillic);
    u8g2.setForegroundColor(color);
    u8g2.setCursor(cx - 4, cy + 3);
    u8g2.print("AI");
    // Top
    canvas.drawLine(cx - 4, cy - 7, cx - 4, cy - 10, color);
    canvas.fillCircle(cx - 4, cy - 11, 1, color);
    canvas.drawLine(cx, cy - 7, cx, cy - 10, color);
    canvas.fillCircle(cx, cy - 11, 1, color);
    canvas.drawLine(cx + 4, cy - 7, cx + 4, cy - 10, color);
    canvas.fillCircle(cx + 4, cy - 11, 1, color);
    // Bottom
    canvas.drawLine(cx - 4, cy + 7, cx - 4, cy + 10, color);
    canvas.fillCircle(cx - 4, cy + 11, 1, color);
    canvas.drawLine(cx, cy + 7, cx, cy + 10, color);
    canvas.fillCircle(cx, cy + 11, 1, color);
    canvas.drawLine(cx + 4, cy + 7, cx + 4, cy + 10, color);
    canvas.fillCircle(cx + 4, cy + 11, 1, color);
    // Left
    canvas.drawLine(cx - 7, cy - 4, cx - 10, cy - 4, color);
    canvas.fillCircle(cx - 11, cy - 4, 1, color);
    canvas.drawLine(cx - 7, cy, cx - 10, cy, color);
    canvas.fillCircle(cx - 11, cy, 1, color);
    canvas.drawLine(cx - 7, cy + 4, cx - 10, cy + 4, color);
    canvas.fillCircle(cx - 11, cy + 4, 1, color);
    // Right
    canvas.drawLine(cx + 7, cy - 4, cx + 10, cy - 4, color);
    canvas.fillCircle(cx + 11, cy - 4, 1, color);
    canvas.drawLine(cx + 7, cy, cx + 10, cy, color);
    canvas.fillCircle(cx + 11, cy, 1, color);
    canvas.drawLine(cx + 7, cy + 4, cx + 10, cy + 4, color);
    canvas.fillCircle(cx + 11, cy + 4, 1, color);
}

// Settings: gear with 8 teeth + center hole
void drawIconSettings(int cx, int cy, uint16_t color) {
    canvas.drawCircle(cx, cy, 7, color);
    canvas.drawCircle(cx, cy, 3, color);
    for (int i = 0; i < 8; i++) {
        float a = i * PI / 4.0;
        float a1 = a - 0.2, a2 = a + 0.2;
        int x1 = cx + cos(a1) * 7, y1 = cy + sin(a1) * 7;
        int x2 = cx + cos(a1) * 10, y2 = cy + sin(a1) * 10;
        int x3 = cx + cos(a2) * 7, y3 = cy + sin(a2) * 7;
        int x4 = cx + cos(a2) * 10, y4 = cy + sin(a2) * 10;
        canvas.drawLine(x1, y1, x2, y2, color);
        canvas.drawLine(x3, y3, x4, y4, color);
        canvas.drawLine(x2, y2, x4, y4, color);
    }
}

// ============================================================
// STATUS BAR (fixed coordinates)
// ============================================================

void drawStatusBar() {
    canvas.fillRect(0, 0, SCREEN_W, STATUS_BAR_H, COL_BLACK);

    // Time x=6
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    u8g2.setForegroundColor(COL_WHITE);
    u8g2.setCursor(6, 14);
    u8g2.print(timeStr);

    // Keyboard selector rectangles (AI chat only)
    if (currentState == STATE_AI_CHAT) {
        canvas.fillRect(128, 5, 16, 12, COL_YELLOW);
        canvas.fillRect(150, 5, 16, 12, COL_RED);
        if (aiBarFocus) {
            int sx = (aiBarSelection == 0) ? 128 : 150;
            canvas.drawRect(sx - 1, 4, 18, 14, COL_WHITE);
        }
    }

    // Wi-Fi x=220
    int wx = 220;
    if (wifiConnected) drawWifiArcs(wx, 14, COL_GREEN);
    else canvas.fillCircle(wx, 10, 3, COL_RED);

    // Battery percent x=242
    u8g2.setCursor(242, 14);
    u8g2.printf("%d%%", batteryPercent);

    // Battery icon x=282
    drawBattery(282, 4, batteryPercent);
}

// ============================================================
// LOCK SCREEN
// ============================================================

void drawLockScreen() {
    canvas.fillScreen(COL_DEEP_BG);

    if (hasLockScreen && lockScreenBuf) {
        if (!isMjpeg) {
            TJpgDec.drawJpg(0, 0, lockScreenBuf, lockScreenLen);
        } else {
            mjpegFrameOffset = 0;
            findNextMjpegFrame();
            drawMjpegFrame();
        }
    }

    u8g2.setFont(u8g2_font_5x8_t_cyrillic);
    u8g2.setForegroundColor(COL_WHITE);
    String txt = "Нажмите среднюю";
    int16_t tw = txt.length() * 5;
    u8g2.setCursor((SCREEN_W - tw) / 2, SCREEN_H - 6);
    u8g2.print(txt);
}

void findNextMjpegFrame() {
    uint32_t pos = mjpegFrameOffset + 2;
    while (pos < lockScreenLen - 1) {
        if (lockScreenBuf[pos] == 0xFF && lockScreenBuf[pos + 1] == 0xD8) {
            mjpegNextFrameOffset = pos;
            return;
        }
        pos++;
    }
    mjpegNextFrameOffset = 0;
}

void drawMjpegFrame() {
    uint32_t frameLen = mjpegNextFrameOffset - mjpegFrameOffset;
    if (frameLen > 0 && frameLen < lockScreenLen) {
        TJpgDec.drawJpg(0, 0, lockScreenBuf + mjpegFrameOffset, frameLen);
        mjpegFrameOffset = mjpegNextFrameOffset;
        findNextMjpegFrame();
    }
}

// ============================================================
// DESKTOP (2 styles: with icons / compact without icons)
// ============================================================

const char* sectionNames[4] = {"Камера", "Нейронка", "Настройки", "Игры"};

void drawDesktop() {
    if (hasWallpaper && wallpaperBuf) {
        TJpgDec.drawJpg(0, 0, wallpaperBuf, wallpaperLen);
    } else {
        canvas.fillScreen(COL_DEEP_BG);
    }

    drawStatusBar();
    setUIFont();

    int startY = STATUS_BAR_H + 20;

    if (desktopLayout == LAYOUT_GRID) {
        // 2x2 grid with icons
        for (int i = 0; i < 4; i++) {
            int section = sectionOrder[i];
            int gx = (i % 2) * 150 + 10;
            int gy = (i / 2) * 90 + startY;
            uint16_t fillCol = (i == menuIndex) ? colHighlight : COL_DARK_GRAY;
            canvas.fillRoundRect(gx, gy, 140, 70, 10, fillCol);
            canvas.drawRoundRect(gx, gy, 140, 70, 10, COL_WHITE);
            uint16_t textCol = (section == 1) ? colNeural : COL_WHITE;
            uint16_t iconCol = (i == menuIndex) ? COL_WHITE : textCol;
            int iconX = gx + 25, iconY = gy + 35;
            if (section == 0) drawIconCamera(iconX, iconY, iconCol);
            else if (section == 1) drawIconNeural(iconX, iconY, iconCol);
            else if (section == 2) drawIconSettings(iconX, iconY, iconCol);
            else drawIconGame(iconX, iconY, iconCol);
            u8g2.setForegroundColor(textCol);
            u8g2.setCursor(gx + 50, gy + 40);
            u8g2.print(sectionNames[section]);
        }
    } else if (desktopStyle == 1) {
        // Compact list WITHOUT icons
        int xOff = (desktopLayout == LAYOUT_CENTERED) ? 30 : 10;
        int itemH = 30;
        for (int i = 0; i < 4; i++) {
            int section = sectionOrder[i];
            int y = startY + i * (itemH + 4);
            uint16_t fillCol = (i == menuIndex) ? colHighlight : COL_DARK_GRAY;
            canvas.fillRoundRect(xOff, y, SCREEN_W - xOff * 2, itemH, 6, fillCol);
            uint16_t textCol = (section == 1) ? colNeural : COL_WHITE;
            u8g2.setForegroundColor(textCol);
            u8g2.setCursor(xOff + 12, y + 20);
            u8g2.print(sectionNames[section]);
        }
    } else {
        // List WITH icons (default)
        int xOff = (desktopLayout == LAYOUT_CENTERED) ? 30 : 10;
        int itemH = 42;
        for (int i = 0; i < 4; i++) {
            int section = sectionOrder[i];
            int y = startY + i * (itemH + 6);
            uint16_t fillCol = (i == menuIndex) ? colHighlight : COL_DARK_GRAY;
            canvas.fillRoundRect(xOff, y, SCREEN_W - xOff * 2, itemH, 8, fillCol);
            canvas.drawRoundRect(xOff, y, SCREEN_W - xOff * 2, itemH, 8, COL_WHITE);
            uint16_t textCol = (section == 1) ? colNeural : COL_WHITE;
            uint16_t iconCol = (i == menuIndex) ? COL_WHITE : textCol;
            int iconX = xOff + 22, iconY = y + itemH / 2;
            if (section == 0) drawIconCamera(iconX, iconY, iconCol);
            else if (section == 1) drawIconNeural(iconX, iconY, iconCol);
            else if (section == 2) drawIconSettings(iconX, iconY, iconCol);
            else drawIconGame(iconX, iconY, iconCol);
            u8g2.setForegroundColor(textCol);
            u8g2.setCursor(xOff + 48, y + 26);
            u8g2.print(sectionNames[section]);
        }
    }
}

// ============================================================
// CAMERA (basic draw, full init in Part 3)
// ============================================================

String camErrStr = "";

void drawCamera() {
    canvas.fillScreen(COL_BLACK);
    if (!cameraInitialized) {
        u8g2.setFont(u8g2_font_6x13_t_cyrillic);
        u8g2.setForegroundColor(COL_RED);
        u8g2.setCursor(30, 110);
        u8g2.print("Ошибка камеры:");
        u8g2.setForegroundColor(COL_WHITE);
        u8g2.setCursor(30, 130);
        u8g2.print(camErrStr);
    }
}
// ============================================================
// CAMERA (OV3660 dual pinout)
// ============================================================

void initCamera() {
    if (cameraInitialized) return;

    Wire.begin(CAM1_SIOD, CAM1_SIOC);
    Serial.println("[LOG] Scanning Camera I2C (SDA=4, SCL=5)...");
    byte foundAddr = 0;
    for (byte addr = 1; addr < 127; addr++) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf("[LOG] I2C device found at 0x%02X\n", addr);
            foundAddr = addr;
        }
    }
    Wire.end();
    if (foundAddr == 0) {
        camErrStr = "I2C: нет ответа (шлейф)";
        Serial.println("[LOG] ERROR: No I2C device on pins 4/5!");
        return;
    }

    pinMode(CAM1_SIOD, INPUT_PULLUP);
    pinMode(CAM1_SIOC, INPUT_PULLUP);
    delay(50);


    camera_config_t config;
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer = LEDC_TIMER_0;
    config.pin_d0 = CAM1_D0; config.pin_d1 = CAM1_D1;
    config.pin_d2 = CAM1_D2; config.pin_d3 = CAM1_D3;
    config.pin_d4 = CAM1_D4; config.pin_d5 = CAM1_D5;
    config.pin_d6 = CAM1_D6; config.pin_d7 = CAM1_D7;
    config.pin_xclk = CAM1_XCLK; config.pin_pclk = CAM1_PCLK;
    config.pin_vsync = CAM1_VSYNC; config.pin_href = CAM1_HREF;
    config.pin_sscb_sda = CAM1_SIOD; config.pin_sscb_scl = CAM1_SIOC;
    config.pin_pwdn = CAM1_PWDN; config.pin_reset = CAM1_RESET;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_JPEG;
    config.frame_size = FRAMESIZE_QVGA;
    config.jpeg_quality = 12;
    config.fb_count = 1;
    config.fb_location = CAMERA_FB_IN_PSRAM;
    config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;

    esp_err_t err = esp_camera_init(&config);
    if (err == ESP_OK) {
        cameraInitialized = true;
        sensor_t * s = esp_camera_sensor_get();
        if (s && s->id.PID == OV3660_PID) {
            s->set_vflip(s, 1);
            s->set_brightness(s, 1);
            s->set_saturation(s, -2);
        }
        return;
    }

    camErrStr = String(esp_err_to_name(err));
    Serial.printf("Camera init failed: %s\n", camErrStr.c_str());
}

void deinitCamera() {
    if (cameraInitialized) { esp_camera_deinit(); cameraInitialized = false; }
}

void cameraStreamLoop() {
    if (!cameraInitialized) return;
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) return;
    if (fb->format == PIXFORMAT_JPEG) {
        canvas.fillScreen(COL_BLACK);
        TJpgDec.drawJpg(0, 0, fb->buf, fb->len);
        canvas.drawRect(4, 4, 25, 25, COL_WHITE);
        canvas.drawRect(SCREEN_W - 29, 4, 25, 25, COL_WHITE);
        canvas.drawRect(4, SCREEN_H - 29, 25, 25, COL_WHITE);
        canvas.drawRect(SCREEN_W - 29, SCREEN_H - 29, 25, 25, COL_WHITE);
        pushCanvas();
    }
    esp_camera_fb_return(fb);
}

void takePhoto() {
    if (!cameraInitialized) return;
    sensor_t *s = esp_camera_sensor_get();
    if (s) { s->set_framesize(s, FRAMESIZE_SVGA); s->set_quality(s, 10); }
    for (int i = 0; i < 4; i++) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb) esp_camera_fb_return(fb);
    }
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb && fb->format == PIXFORMAT_JPEG) {
        if (aiPhotoBuf) free(aiPhotoBuf);
        aiPhotoLen = fb->len;
        aiPhotoBuf = (uint8_t*)ps_malloc(aiPhotoLen);
        if (aiPhotoBuf) memcpy(aiPhotoBuf, fb->buf, aiPhotoLen);
    }
    if (fb) esp_camera_fb_return(fb);
}

// ============================================================
// AI CHAT (photo + text, keyboard on y=124..238)
// ============================================================

void sendToAI() {
    if (!wifiConnected && wifiSSID.length() > 0) {
        WiFi.mode(WIFI_STA);
        WiFi.begin(wifiSSID.c_str(), wifiPass.c_str());
        unsigned long start = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) delay(100);
        wifiConnected = (WiFi.status() == WL_CONNECTED);
    }
    if (!wifiConnected || !aiPhotoBuf || aiPhotoLen == 0) {
        aiResponse = "Нет Wi-Fi или фото.";
        aiTotalPages = 1; aiCurrentPage = 0;
        return;
    }

    size_t b64_len = 0;
    int estimated = aiPhotoLen * 4 / 3 + 16;
    unsigned char* b64_buf = (unsigned char*)ps_malloc(estimated);
    if (!b64_buf) { aiResponse = "Ошибка памяти"; return; }
    int ret = mbedtls_base64_encode(b64_buf, estimated, &b64_len, aiPhotoBuf, aiPhotoLen);
    if (ret != 0) { free(b64_buf); aiResponse = "Ошибка base64"; return; }
    b64_buf[b64_len] = '\0';

    DynamicJsonDocument payload(131072);
    payload["model"] = apiModel;
    JsonArray messages = payload.createNestedArray("messages");
    JsonObject msg = messages.createNestedObject();
    msg["role"] = "user";
    JsonArray content = msg.createNestedArray("content");
    JsonObject textPart = content.createNestedObject();
    textPart["type"] = "text";
    textPart["text"] = "Реши задачу с фото кратко и по шагам на русском языке.";
    JsonObject imagePart = content.createNestedObject();
    imagePart["type"] = "image_url";
    JsonObject imageUrl = imagePart.createNestedObject("image_url");
    imageUrl["url"] = "data:image/jpeg;base64," + String((char*)b64_buf);
    free(b64_buf);

    String jsonPayload;
    serializeJson(payload, jsonPayload);
    sendRequestToAPI(jsonPayload);
}

void sendTextToAI(String text) {
    if (!wifiConnected && wifiSSID.length() > 0) {
        WiFi.mode(WIFI_STA);
        WiFi.begin(wifiSSID.c_str(), wifiPass.c_str());
        unsigned long start = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) delay(100);
        wifiConnected = (WiFi.status() == WL_CONNECTED);
    }
    if (!wifiConnected) { aiResponse = "Нет Wi-Fi."; return; }
    text.replace("\"", "\\\"");
    text.replace("\n", " ");
    String jsonPayload = "{\"model\":\"" + apiModel + "\","
        "\"messages\":[{\"role\":\"user\",\"content\":\"" + text + "\"}]}";
    sendRequestToAPI(jsonPayload);
}

void sendRequestToAPI(String jsonPayload) {
    WiFiClientSecure client;
    client.setInsecure();

    HTTPClient https;
    https.begin(client, apiUrl);
    https.addHeader("Content-Type", "application/json");
    https.addHeader("Authorization", "Bearer " + apiKey);
    https.setTimeout(30000);

    int httpCode = https.POST(jsonPayload);
    Serial.printf("[LOG] HTTP POST -> %s | Code: %d\n", apiUrl.c_str(), httpCode);
    if (httpCode != 200) {
        Serial.println("[LOG] HTTP Error Body: " + https.getString());
    }

    if (httpCode == HTTP_CODE_OK || httpCode == 200) {

        String resp = https.getString();
        DynamicJsonDocument doc(8192);
        DeserializationError error = deserializeJson(doc, resp);
        if (!error) {
            JsonArray choices = doc["choices"];
            if (choices.size() > 0) {
                const char* content = choices[0]["message"]["content"];
                if (content) {
                    aiResponse = String(content);
                    aiResponse.replace("\\n", "\n");
                } else aiResponse = "Пустой ответ";
            }
        } else aiResponse = "Ошибка JSON";
    } else {
        aiResponse = "Ошибка HTTP: " + String(httpCode);
    }
    https.end();

    int linesPer = (105 - 24) / 14;
    int totalLines = aiResponse.length() / 38;
    for (int i = 0; i < (int)aiResponse.length(); i++) if (aiResponse[i] == '\n') totalLines++;
    aiTotalPages = (totalLines / linesPer) + 1;
    if (aiTotalPages < 1) aiTotalPages = 1;
    aiCurrentPage = 0;
}

void drawAIChat() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();

    if (aiKeyboardActive) {
        // Answer in top half y=22..105
        int startY = STATUS_BAR_H + 2;
        int lineH = 14;
        int maxLines = (105 - startY) / lineH;
        setUIFont();
        u8g2.setForegroundColor(colText);
        int startChar = aiCurrentPage * maxLines * 38;
        if (startChar > (int)aiResponse.length()) startChar = 0;
        String pageText = aiResponse.substring(startChar);
        if ((int)pageText.length() > maxLines * 38) pageText = pageText.substring(0, maxLines * 38);
        u8g2.setCursor(4, startY + lineH);
        u8g2.print(pageText);

        drawAIKeyboard();
        return;
    }

    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(colNeural);
    u8g2.setCursor(4, STATUS_BAR_H + 16);
    u8g2.print("Нейронка:");
    drawAIChatPage();
}

void drawAIChatPage() {
    int startY = STATUS_BAR_H + 24;
    int lineH = 14;
    int maxLines = (SCREEN_H - startY - 20) / lineH;
    canvas.fillRect(0, startY, SCREEN_W, SCREEN_H - startY, COL_BLACK);
    setUIFont();
    u8g2.setForegroundColor(colText);
    int startChar = aiCurrentPage * maxLines * 38;
    if (startChar > (int)aiResponse.length()) startChar = 0;
    String pageText = aiResponse.substring(startChar);
    if ((int)pageText.length() > maxLines * 38) pageText = pageText.substring(0, maxLines * 38);
    u8g2.setCursor(4, startY + lineH);
    u8g2.print(pageText);
    u8g2.setFont(u8g2_font_5x8_t_cyrillic);
    u8g2.setForegroundColor(COL_LIGHT_GRAY);
    u8g2.setCursor(SCREEN_W - 40, SCREEN_H - 6);
    u8g2.printf("%d/%d", aiCurrentPage + 1, aiTotalPages);
}

void drawAIKeyboard() {
    // Input line at y=104..122
    int inputY = 104;
    canvas.fillRect(0, inputY, SCREEN_W, 18, COL_DEEP_BG);
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    u8g2.setForegroundColor(COL_YELLOW);
    u8g2.setCursor(4, inputY + 13);
    String displayText = aiInputText.length() > 30 ? aiInputText.substring(aiInputText.length() - 30) : aiInputText;
    u8g2.print(">" + displayText);

    // Keyboard y=124..238 (height 114)
    int kbStartY = 124;
    int kbH = 114;

    if (aiKeyboardType == 0) {
        const char* keys[] = {"0","1","2","3","4","5","6","7","8","9","+","-","*","/","=",".","(",")","<-","OK"};
        int cols = 4, rows = 5;
        int cellW = SCREEN_W / cols;
        int cellH = kbH / rows;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                int idx = r * cols + c;
                int x = c * cellW;
                int y = kbStartY + r * cellH;
                uint16_t bgCol = (idx == kbCursor) ? COL_CYAN : COL_DARK_GRAY;
                canvas.fillRoundRect(x + 1, y + 1, cellW - 2, cellH - 2, 3, bgCol);
                if (idx == kbCursor) canvas.drawRect(x, y, cellW, cellH, COL_WHITE);
                u8g2.setFont(u8g2_font_6x12_t_cyrillic);
                u8g2.setForegroundColor(COL_WHITE);
                int tw = strlen(keys[idx]) * 6;
                u8g2.setCursor(x + (cellW - tw) / 2, y + cellH / 2 + 4);
                u8g2.print(keys[idx]);
            }
        }
    } else {
        // 33 Russian letters + space + <- + OK = 36 keys
        const char* keys[] = {"А","Б","В","Г","Д","Е","Ж","З","И","К","Л","М","Н","О","П","Р","С","Т","У","Ф","Х","Ц","Ч","Ш","Щ","Ы","Ь","Э","Ю","Я"," ","<-","OK","","",""};
        int cols = 6, rows = 6;
        int cellW = SCREEN_W / cols;
        int cellH = kbH / rows;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                int idx = r * cols + c;
                if (idx >= 36) break;
                int x = c * cellW;
                int y = kbStartY + r * cellH;
                uint16_t bgCol = (idx == kbCursor) ? COL_CYAN : COL_DARK_GRAY;
                canvas.fillRoundRect(x + 1, y + 1, cellW - 2, cellH - 2, 3, bgCol);
                if (idx == kbCursor) canvas.drawRect(x, y, cellW, cellH, COL_WHITE);
                u8g2.setFont(u8g2_font_5x8_t_cyrillic);
                u8g2.setForegroundColor(COL_WHITE);
                int tw = strlen(keys[idx]) * 5;
                u8g2.setCursor(x + (cellW - tw) / 2, y + cellH / 2 + 3);
                u8g2.print(keys[idx]);
            }
        }
    }
}

void handleKeyInput() {
    if (aiKeyboardType == 0) {
        const char* keys[] = {"0","1","2","3","4","5","6","7","8","9","+","-","*","/","=",".","(",")","<-","OK"};
        String key = keys[kbCursor];
        if (key == "<-") { removeLastUTF8Char(aiInputText); }
        else if (key == "OK") {
            if (aiInputText.length() > 0) {
                aiKeyboardActive = false;
                sendTextToAI(aiInputText);
                aiInputText = "";
            }
        } else aiInputText += key;
    } else {
        const char* keys[] = {"А","Б","В","Г","Д","Е","Ж","З","И","К","Л","М","Н","О","П","Р","С","Т","У","Ф","Х","Ц","Ч","Ш","Щ","Ы","Ь","Э","Ю","Я"," ","<-","OK","","",""};
        if (kbCursor < 36) {
            String key = keys[kbCursor];
            if (key == "<-") { removeLastUTF8Char(aiInputText); }
            else if (key == "OK") {
                if (aiInputText.length() > 0) {
                    aiKeyboardActive = false;
                    sendTextToAI(aiInputText);
                    aiInputText = "";
                }
            } else aiInputText += key;
        }
    }
    drawAIChat();
    pushCanvas();
}

// ============================================================
// SETTINGS (Эконом-режим: ВКЛ/ВЫКЛ)
// ============================================================

void drawSettings() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(colNeural);
    u8g2.setCursor(4, STATUS_BAR_H + 16);
    u8g2.print("Настройки");
    setUIFont();
    int startY = STATUS_BAR_H + 26;
    int itemH = 30;
    for (int i = 0; i < 6; i++) {
        int y = startY + i * (itemH + 4);
        uint16_t col = (i == settingsIndex) ? colHighlight : COL_DARK_GRAY;
        canvas.fillRoundRect(6, y, SCREEN_W - 12, itemH, 6, col);
        u8g2.setForegroundColor(colText);
        u8g2.setCursor(14, y + 20);
        if (i == 4) {
            String ecoText = ecoMode ? "Эконом-режим: ВКЛ" : "Эконом-режим: ВЫКЛ";
            u8g2.print(ecoText);
        } else {
            const char* settingsItems[] = {"Персонализация", "Wi-Fi, API и Загрузка",
                "Стиль блокировки и обои", "RGB подсветка", "Эконом-режим", "Диагностика"};
            u8g2.print(settingsItems[i]);
        }
    }
}

void handleSettingsSelect() {
    switch (settingsIndex) {
        case 0: handleStateTransition(STATE_CUSTOMIZE); break;
        case 1: handleStateTransition(STATE_WIFI_SETUP); break;
        case 2: handleStateTransition(STATE_LOCK_STYLE); break;
        case 3: handleStateTransition(STATE_RGB_MENU); break;
        case 4: {
            ecoMode = !ecoMode;
            prefs.begin("settings", false);
            prefs.putBool("eco_mode", ecoMode);
            prefs.end();
            if (ecoMode) WiFi.setTxPower(WIFI_POWER_11dBm);
            else WiFi.setTxPower(WIFI_POWER_15dBm);
            drawSettings();
            pushCanvas();
            break;
        }
        case 5: handleStateTransition(STATE_DIAGNOSTICS); break;
    }
}

// ============================================================
// PERSONALIZATION (accordion with scroll + «Стиль главного >»)
// ============================================================

const char* custMainItems[] = {
    "Цвет выделения >", "Цвет текста >", "Цвет Нейронки >",
    "Размер шрифта >", "Макет рабочего стола >",
    "Порядок разделов >", "Стиль главного >"
};
const char* custSubItems[7][6] = {
    {"Голубой", "Оранжевый", "Зелёный", "Фиолетовый", "Красный", "Белый"},
    {"Белый", "Светло-серый", "Мятный", "Жёлтый", "Голубой"},
    {"Тёмно-оранжевый", "Золотой", "Бирюзовый", "Розовый", "Зелёный"},
    {"Компактный", "Стандартный", "Крупный"},
    {"Список слева", "Список по центру", "Сетка 2x2"},
    {"Камера", "Нейронка", "Настройки", "Игры"},
    {"С иконками", "Компактный без иконок"}
};

int getSubItemCount(int idx) {
    int counts[] = {6, 5, 5, 3, 3, 4, 2};
    return counts[idx];
}

void drawCustomize() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(colNeural);
    u8g2.setCursor(4, STATUS_BAR_H + 16);
    u8g2.print("Персонализация");

    setUIFont();
    int startY = STATUS_BAR_H + 26;
    int mainH = 28;
    int subH = 20;
    int maxBottom = SCREEN_H - 5;

    // Total height
    int totalH = 0;
    for (int i = 0; i < 7; i++) {
        totalH += mainH + 3;
        if (custExpandedIdx == i) totalH += getSubItemCount(i) * (subH + 2);
    }

    int visibleH = maxBottom - startY;
    if (totalH > visibleH) {
        int selY = 0;
        for (int i = 0; i < 7; i++) {
            if (custExpandedIdx < 0 && i == custIndex) break;
            if (custExpandedIdx == i) {
                selY += mainH + 3 + custSubIdx * (subH + 2);
                break;
            }
            selY += mainH + 3;
            if (custExpandedIdx == i) selY += getSubItemCount(i) * (subH + 2);
        }
        if (selY - custScrollOffset > visibleH - subH) {
            custScrollOffset = selY - visibleH + subH + 5;
        }
        if (selY - custScrollOffset < 0) custScrollOffset = selY;
        if (custScrollOffset < 0) custScrollOffset = 0;
        if (custScrollOffset > totalH - visibleH) custScrollOffset = totalH - visibleH;
    } else {
        custScrollOffset = 0;
    }

    int y = startY - custScrollOffset;
    for (int i = 0; i < 7; i++) {
        if (y > maxBottom) break;
        if (y + mainH > startY) {
            uint16_t col = (custExpandedIdx < 0 && i == custIndex) ? colHighlight : COL_DARK_GRAY;
            canvas.fillRoundRect(6, y, SCREEN_W - 12, mainH, 5, col);
            u8g2.setForegroundColor(colText);
            u8g2.setCursor(12, y + 19);
            u8g2.print(custMainItems[i]);
        }
        y += mainH + 3;

        if (custExpandedIdx == i) {
            int subCount = getSubItemCount(i);
            for (int s = 0; s < subCount; s++) {
                if (y > maxBottom) break;
                if (y + subH > startY) {
                    uint16_t subCol = (s == custSubIdx) ? colHighlight : COL_MID_GRAY;
                    canvas.fillRoundRect(6 + TAB_INDENT, y, SCREEN_W - 12 - TAB_INDENT, subH, 4, subCol);
                    u8g2.setFont(u8g2_font_5x8_t_cyrillic);
                    u8g2.setForegroundColor(colText);
                    u8g2.setCursor(12 + TAB_INDENT, y + 14);
                    u8g2.print(custSubItems[i][s]);
                }
                y += subH + 2;
            }
        }
    }
}

void handleCustomizeSubSelect() {
    if (custExpandedIdx < 0) return;
    int idx = custExpandedIdx;
    int sub = custSubIdx;

    prefs.begin("settings", false);
    switch (idx) {
        case 0: {
            uint16_t colors[] = {COL_CYAN, COL_ORANGE, COL_GREEN, COL_PURPLE, COL_RED, COL_WHITE};
            colHighlight = colors[sub];
            prefs.putInt("hl_color", sub);
            break;
        }
        case 1: {
            uint16_t colors[] = {COL_WHITE, COL_LIGHT_GRAY, COL_MINT, COL_YELLOW, COL_CYAN};
            colText = colors[sub];
            prefs.putInt("txt_color", sub);
            break;
        }
        case 2: {
            uint16_t colors[] = {COL_ORANGE, COL_GOLD, COL_TEAL, COL_PINK, COL_GREEN};
            colNeural = colors[sub];
            prefs.putInt("neu_color", sub);
            break;
        }
        case 3:
            fontSize = sub;
            prefs.putInt("font_sz", fontSize);
            break;
        case 4:
            desktopLayout = (DesktopLayout)sub;
            prefs.putInt("layout", desktopLayout);
            break;
        case 5: {
            if (sub > 0) {
                uint8_t temp = sectionOrder[sub];
                sectionOrder[sub] = sectionOrder[sub - 1];
                sectionOrder[sub - 1] = temp;
                for (int i = 0; i < 4; i++) {
                    String key = "sec_" + String(i);
                    prefs.putInt(key.c_str(), sectionOrder[i]);
                }
            }
            break;
        }
        case 6:
            desktopStyle = sub;
            prefs.putInt("desk_style", desktopStyle);
            break;
    }
    prefs.end();

    // DO NOT close — keep expanded
    drawCustomize();
    pushCanvas();
}

// ============================================================
// WI-FI SETUP (web portal)
// ============================================================

void connectToSavedWiFi() {
    if (wifiSSID.length() == 0) return;
    WiFi.mode(WIFI_STA);
    WiFi.begin(wifiSSID.c_str(), wifiPass.c_str());
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) delay(200);
    wifiConnected = (WiFi.status() == WL_CONNECTED);
}

void setupWiFiAP() {
    if (!wifiConnected) {
        WiFi.mode(WIFI_AP_STA);
        WiFi.softAP("ESP32-AI-Setup", "12345678");
    }
    server.on("/", HTTP_GET, []() {
        String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>ESP32-AI Setup</title>";
        html += "<style>body{font-family:sans-serif;background:#1a1a2e;color:#eee;padding:20px;}input,button{padding:10px;margin:5px 0;width:100%;border-radius:6px;border:none;box-sizing:border-box;}button{background:#04FF;color:#000;font-weight:bold;}</style></head><body>";
        html += "<h2>Настройка</h2><form action='/save' method='POST'>";
        html += "<input name='ssid' placeholder='SSID' value='" + wifiSSID + "'>";
        html += "<input name='pass' type='password' placeholder='Пароль' value='" + wifiPass + "'>";
        html += "<input name='key' placeholder='API Key' value='" + apiKey + "'>";
        html += "<input name='model' placeholder='Модель' value='" + apiModel + "'>";
        html += "<input name='url' placeholder='URL' value='" + apiUrl + "'>";
        html += "<button type='submit'>Сохранить</button></form>";
        html += "<h3>Заставка</h3><form action='/upload' method='POST' enctype='multipart/form-data'><input type='file' name='file' accept='.jpg,.mjpeg,.avi'><input type='hidden' name='type' value='lock'><button>Загрузить заставку</button></form>";
        html += "<h3>Обои</h3><form action='/upload' method='POST' enctype='multipart/form-data'><input type='file' name='file' accept='.jpg'><input type='hidden' name='type' value='wall'><button>Загрузить обои</button></form>";
        html += "<form action='/delete' method='POST'><button style='background:#F800'>Удалить</button></form></body></html>";
        server.send(200, "text/html", html);
    });

    server.on("/save", HTTP_POST, []() {
        prefs.begin("settings", false);
        if (server.arg("ssid").length() > 0) { wifiSSID = server.arg("ssid"); prefs.putString("wifi_ssid", wifiSSID); }
        if (server.arg("pass").length() > 0) { wifiPass = server.arg("pass"); prefs.putString("wifi_pass", wifiPass); }
        if (server.arg("key").length() > 0) { apiKey = server.arg("key"); prefs.putString("api_key", apiKey); }
        if (server.arg("model").length() > 0) { apiModel = server.arg("model"); prefs.putString("api_model", apiModel); }
        if (server.arg("url").length() > 0) { apiUrl = server.arg("url"); prefs.putString("api_url", apiUrl); }
        prefs.end();
        server.send(200, "text/html", "<html><head><meta charset='UTF-8'></head><body><h2>OK</h2><script>setTimeout(()=>location.href='/',2000)</script></body></html>");
        delay(2000);
        ESP.restart();
    });

    server.on("/upload", HTTP_POST, []() {
        server.send(200, "text/html", "<html><head><meta charset='UTF-8'></head><body><h2>OK</h2><script>setTimeout(()=>location.href='/',2000)</script></body></html>");
    }, []() {
        HTTPUpload& upload = server.upload();
        static String fileType = "", fileName = "";
        if (upload.status == UPLOAD_FILE_START) {
            fileType = server.arg("type");
            fileName = upload.filename;
        } else if (upload.status == UPLOAD_FILE_WRITE) {
            File f = LittleFS.open("/upload.tmp", FILE_APPEND);
            if (f) { f.write(upload.buf, upload.currentSize); f.close(); }
        } else if (upload.status == UPLOAD_FILE_END) {
            String finalPath;
            if (fileType == "lock") {
                if (fileName.endsWith(".mjpeg") || fileName.endsWith(".MJPEG") || fileName.endsWith(".avi") || fileName.endsWith(".AVI")) finalPath = "/lock.mjpeg";
                else finalPath = "/lock.jpg";
            } else finalPath = "/wall.jpg";
            LittleFS.remove(finalPath);
            LittleFS.rename("/upload.tmp", finalPath);
            loadImagesFromLittleFS();
        }
    });

    server.on("/delete", HTTP_POST, []() {
        LittleFS.remove("/lock.jpg");
        LittleFS.remove("/lock.mjpeg");
        LittleFS.remove("/wall.jpg");
        hasLockScreen = false;
        hasWallpaper = false;
        server.send(200, "text/html", "<html><head><meta charset='UTF-8'></head><body><h2>OK</h2></body></html>");
    });

    server.begin();
    apMode = true;
}

void drawWiFiSetup() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(colNeural);
    u8g2.setCursor(4, STATUS_BAR_H + 16);
    u8g2.print("Wi-Fi и API");
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    u8g2.setForegroundColor(colText);
       int y = STATUS_BAR_H + 34;
    if (wifiConnected) {
        u8g2.setCursor(4, y); u8g2.print("Сеть: " + wifiSSID); y += 16;
        u8g2.setForegroundColor(COL_GREEN);
        u8g2.setCursor(4, y); u8g2.print("Сайт: http://" + WiFi.localIP().toString()); y += 16;
        u8g2.setForegroundColor(colText);
    } else {
        u8g2.setCursor(4, y); u8g2.print("AP: ESP32-AI-Setup"); y += 14;
        u8g2.setCursor(4, y); u8g2.print("Пароль: 12345678"); y += 14;
        u8g2.setCursor(4, y); u8g2.print("Сайт: http://192.168.4.1"); y += 14;
    }
}

void drawLockStyle() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(colNeural);
    u8g2.setCursor(4, STATUS_BAR_H + 16);
    u8g2.print("Стиль блокировки");
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    u8g2.setForegroundColor(colText);
    int y = STATUS_BAR_H + 36;
    u8g2.setCursor(4, y);
    u8g2.print(hasLockScreen ? "Заставка: есть" : "Заставка: нет"); y += 14;
    u8g2.setCursor(4, y);
    u8g2.print(hasWallpaper ? "Обои: есть" : "Обои: нет");
}

// ============================================================
// RGB MENU (с Полиция Импульс)
// ============================================================

const char* rgbMainItems[] = {
    "Выкл", "Белый фонарик", "Красный", "Зелёный", "Синий",
    "Жёлтый", "Фиолетовый", "Бирюзовый", "Плавная радуга", "Дыхание", "Стробоскопы >"
};
const char* rgbStrobeItems[] = {
    "Полиция Импульс", "Полиция Классика", "ДПС Двойной", "Скорая помощь",
    "Спецсигнал ФСО", "Белый Клубный", "Огненный Импульс",
    "Неоновый Киберпанк", "Янтарный Маяк", "Матрица", "Радужный Строб"
};

void drawRGBMenu() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(colNeural);
    u8g2.setCursor(4, STATUS_BAR_H + 16);
    u8g2.print("RGB подсветка");
    int startY = STATUS_BAR_H + 26;
    int itemH = 20, gap = 3, visibleCount = 8;
    int totalItems = strobeExpanded ? 22 : 11;
    if (rgbIndex < rgbScrollOffset) rgbScrollOffset = rgbIndex;
    if (rgbIndex >= rgbScrollOffset + visibleCount) rgbScrollOffset = rgbIndex - visibleCount + 1;
    if (rgbScrollOffset < 0) rgbScrollOffset = 0;
    if (rgbScrollOffset > totalItems - visibleCount) rgbScrollOffset = totalItems - visibleCount;
    for (int i = 0; i < visibleCount; i++) {
        int idx = rgbScrollOffset + i;
        if (idx >= totalItems) break;
        int y = startY + i * (itemH + gap);
        uint16_t col = (idx == rgbIndex) ? colHighlight : COL_DARK_GRAY;
        if (idx < 11) {
            canvas.fillRoundRect(6, y, SCREEN_W - 12, itemH, 4, col);
            u8g2.setFont(u8g2_font_6x12_t_cyrillic);
            u8g2.setForegroundColor(colText);
            u8g2.setCursor(12, y + 14);
            u8g2.print(rgbMainItems[idx]);
        } else {
            int subIdx = idx - 11;
            canvas.fillRoundRect(6 + TAB_INDENT, y, SCREEN_W - 12 - TAB_INDENT, itemH, 4, col);
            u8g2.setFont(u8g2_font_5x8_t_cyrillic);
            u8g2.setForegroundColor(colText);
            u8g2.setCursor(12 + TAB_INDENT, y + 14);
            u8g2.print(rgbStrobeItems[subIdx]);
        }
    }
}

void handleRGBSelect() {
    if (!strobeExpanded) {
        if (rgbIndex == 10) { strobeExpanded = true; drawRGBMenu(); pushCanvas(); return; }
        currentRGB = (RGBMode)rgbIndex;
    } else {
        if (rgbIndex < 11) {
            if (rgbIndex == 10) { strobeExpanded = false; drawRGBMenu(); pushCanvas(); return; }
            currentRGB = (RGBMode)rgbIndex;
        } else {
            currentRGB = (RGBMode)(RGB_STROBE_IMPULSE + (rgbIndex - 11));
        }
    }
}

void updateRGB() {
    unsigned long now = millis();
    if (now - lastRGBUpdate < 30) return;
    lastRGBUpdate = now;
    uint8_t r = 0, g = 0, b = 0;
    switch (currentRGB) {
        case RGB_OFF: break;
        case RGB_WHITE: r = g = b = 128; break;
        case RGB_RED: r = 128; break;
        case RGB_GREEN: g = 128; break;
        case RGB_BLUE: b = 128; break;
        case RGB_YELLOW: r = 128; g = 128; break;
        case RGB_PURPLE: r = 128; b = 128; break;
        case RGB_TEAL: g = 64; b = 128; break;
        case RGB_RAINBOW: {
            uint8_t hue = (now / 20) % 256;
            uint8_t region = hue / 43;
            uint8_t rem = (hue - region * 43) * 6;
            switch (region) {
                case 0: r = 128; g = rem * 3; break;
                case 1: r = 128 - rem * 3; g = 128; break;
                case 2: g = 128; b = rem * 3; break;
                case 3: g = 128 - rem * 3; b = 128; break;
                case 4: r = rem * 3; b = 128; break;
                default: r = 128; b = 128 - rem * 3; break;
            }
            break;
        }
        case RGB_BREATHE: {
            uint8_t bright = (sin(now / 500.0) + 1) * 64;
            r = g = b = bright; break;
        }
        case RGB_STROBE_IMPULSE: {
            uint16_t phase = now % 1000;
            if (phase < 500) { if ((phase % 125) < 60) r = 255; }
            else { uint16_t p2 = phase - 500; if ((p2 % 125) < 60) b = 255; }
            break;
        }
        case RGB_STROBE_POLICE: {
            uint8_t phase = (now / 125) % 8;
            if (phase < 4) r = 255; else b = 255;
            break;
        }
        case RGB_STROBE_DPS: {
            uint8_t phase = (now / 100) % 6;
            if (phase < 2) r = 255; else if (phase >= 4) b = 255;
            break;
        }
        case RGB_STROBE_AMBULANCE: {
            uint8_t phase = (now / 80) % 6;
            if (phase < 3) { b = 255; if (phase % 2) g = 128; }
            break;
        }
        case RGB_STROBE_FSO: {
            uint8_t speed = 50 + (now / 2000) % 50;
            uint8_t phase = (now / speed) % 4;
            if (phase < 2) r = 255; else b = 255;
            break;
        }
        case RGB_STROBE_CLUB: if ((now / 25) % 2) r = g = b = 255; break;
        case RGB_STROBE_FIRE: if ((now / 60) % 3 == 0) { r = 255; g = 80; } break;
        case RGB_STROBE_CYBER: if ((now / 50) % 2) { r = 128; b = 128; } else { g = 128; b = 128; } break;
        case RGB_STROBE_BEACON: if ((now / 80) % 4 < 2) { r = 255; g = 200; } break;
        case RGB_STROBE_MATRIX: if ((now / 40) % 3 == 0) g = 255; break;
        case RGB_STROBE_RAINBOW: {
            if ((now / 50) % 2) {
                uint8_t hue = (now / 30) % 256;
                uint8_t region = hue / 43;
                uint8_t rem = (hue - region * 43) * 6;
                switch (region) {
                    case 0: r = 255; g = rem * 6; break;
                    case 1: r = 255 - rem * 6; g = 255; break;
                    case 2: g = 255; b = rem * 6; break;
                    case 3: g = 255 - rem * 6; b = 255; break;
                    case 4: r = rem * 6; b = 255; break;
                    default: r = 255; b = 255 - rem * 6; break;
                }
            }
            break;
        }
        default: break;
    }
    neopixelWrite(NEO_PIN, r, g, b);
}

// ============================================================
// DIAGNOSTICS
// ============================================================

void drawDiagnostics() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(colNeural);
    u8g2.setCursor(4, STATUS_BAR_H + 16);
    u8g2.print("Диагностика");
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    u8g2.setForegroundColor(colText);
    int y = STATUS_BAR_H + 36;
    u8g2.setCursor(4, y);
    u8g2.printf("LittleFS: %.1f/%.1f MB", LittleFS.usedBytes() / 1048576.0, LittleFS.totalBytes() / 1048576.0);
    y += 14;
    sensor_t *s = esp_camera_sensor_get();
    u8g2.setCursor(4, y);
    u8g2.print("Camera: "); u8g2.print(s ? "OK" : "N/A"); y += 14;
    u8g2.setCursor(4, y);
    u8g2.printf("PSRAM: %d KB", ESP.getFreePsram() / 1024); y += 14;
    u8g2.setCursor(4, y);
    u8g2.printf("Wi-Fi: %d dBm", WiFi.RSSI());
}
// ============================================================
// GAMES MENU
// ============================================================

const char* gameItems[] = {"Змейка", "Flappy Bird", "Пинг-Понг", "Bottle Flip"};

void drawGamesMenu() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    u8g2.setFont(u8g2_font_6x13_t_cyrillic);
    u8g2.setForegroundColor(colNeural);
    u8g2.setCursor(4, STATUS_BAR_H + 16);
    u8g2.print("Игры");
    int startY = STATUS_BAR_H + 30;
    int itemH = 32;
    for (int i = 0; i < 4; i++) {
        int y = startY + i * (itemH + 6);
        uint16_t col = (i == gameIndex) ? colHighlight : COL_DARK_GRAY;
        canvas.fillRoundRect(10, y, SCREEN_W - 20, itemH, 6, col);
        u8g2.setFont(u8g2_font_6x13_t_cyrillic);
        u8g2.setForegroundColor(colText);
        u8g2.setCursor(20, y + 22);
        u8g2.print(gameItems[i]);
    }
}

void handleGameSelect() {
    switch (gameIndex) {
        case 0: handleStateTransition(STATE_SNAKE); break;
        case 1: handleStateTransition(STATE_FLAPPY); break;
        case 2: handleStateTransition(STATE_PONG); break;
        case 3: handleStateTransition(STATE_BOTTLE); break;
    }
}

// ============================================================
// SNAKE
// ============================================================

void initSnake() {
    snakeLen = 3; snakeDir = 0; snakeScore = 0; snakeGameOver = false;
    for (int i = 0; i < 3; i++) { snakeX[i] = 5 - i; snakeY[i] = 7; }
    placeFood();
}

void placeFood() {
    foodX = random(0, SNAKE_GRID_W);
    foodY = random(1, SNAKE_GRID_H);
}

void updateSnake() {
    int newX = snakeX[0], newY = snakeY[0];
    switch (snakeDir) {
        case 0: newX++; break;
        case 1: newY++; break;
        case 2: newX--; break;
        case 3: newY--; break;
    }
    if (newX < 0 || newX >= SNAKE_GRID_W || newY < 1 || newY >= SNAKE_GRID_H) { snakeGameOver = true; return; }
    for (int i = 0; i < snakeLen; i++) if (snakeX[i] == newX && snakeY[i] == newY) { snakeGameOver = true; return; }
    for (int i = snakeLen - 1; i > 0; i--) { snakeX[i] = snakeX[i-1]; snakeY[i] = snakeY[i-1]; }
    snakeX[0] = newX; snakeY[0] = newY;
    if (newX == foodX && newY == foodY) { snakeLen++; snakeScore += 10; placeFood(); }
    drawSnake();
    pushCanvas();
}

void drawSnake() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    canvas.fillCircle(foodX * SNAKE_CELL_SIZE + 8, foodY * SNAKE_CELL_SIZE + 8 + STATUS_BAR_H, 5, COL_RED);
    for (int i = 0; i < snakeLen; i++) {
        uint16_t col = (i == 0) ? COL_GREEN : COL_TEAL;
        canvas.fillRect(snakeX[i] * SNAKE_CELL_SIZE, snakeY[i] * SNAKE_CELL_SIZE + STATUS_BAR_H, SNAKE_CELL_SIZE - 1, SNAKE_CELL_SIZE - 1, col);
    }
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    u8g2.setForegroundColor(COL_WHITE);
    u8g2.setCursor(SCREEN_W - 50, STATUS_BAR_H + 12);
    u8g2.printf("%d", snakeScore);
    if (snakeGameOver) {
        u8g2.setFont(u8g2_font_8x13_t_cyrillic);
        u8g2.setForegroundColor(COL_RED);
        u8g2.setCursor(100, 130);
        u8g2.print("GAME OVER");
    }
}

// ============================================================
// FLAPPY BIRD
// ============================================================

void initFlappy() {
    birdY = 120; birdVel = 0;
    pipeX[0] = 320; pipeX[1] = 480;
    pipeGap[0] = random(60, 140);
    pipeGap[1] = random(60, 140);
    flappyScore = 0; flappyGameOver = false;
}

void updateFlappy() {
    birdVel += 0.3f; birdY += birdVel;
    for (int i = 0; i < 2; i++) {
        pipeX[i] -= 3;
        if (pipeX[i] < -40) {
            pipeX[i] = 320;
            pipeGap[i] = random(60, 140);
            flappyScore++;
        }
        if (birdY > SCREEN_H - 10 || birdY < STATUS_BAR_H + 10) flappyGameOver = true;
        if (60 > pipeX[i] - 10 && 60 < pipeX[i] + 30)
            if (birdY < pipeGap[i] || birdY > pipeGap[i] + 60) flappyGameOver = true;
    }
    drawFlappy();
    pushCanvas();
}

void drawFlappy() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    canvas.fillCircle(60, (int)birdY, 8, COL_YELLOW);
    for (int i = 0; i < 2; i++) {
        canvas.fillRect(pipeX[i], STATUS_BAR_H, 30, pipeGap[i] - STATUS_BAR_H, COL_GREEN);
        canvas.fillRect(pipeX[i], pipeGap[i] + 60, 30, SCREEN_H - pipeGap[i] - 60, COL_GREEN);
    }
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    u8g2.setForegroundColor(COL_WHITE);
    u8g2.setCursor(SCREEN_W - 40, STATUS_BAR_H + 12);
    u8g2.printf("%d", flappyScore);
    if (flappyGameOver) {
        u8g2.setFont(u8g2_font_8x13_t_cyrillic);
        u8g2.setForegroundColor(COL_RED);
        u8g2.setCursor(100, 130);
        u8g2.print("GAME OVER");
    }
}

// ============================================================
// PONG
// ============================================================

void initPong() {
    paddleY = 100; aiPaddleY = 100;
    ballX = 160; ballY = 120;
    ballVX = 2.5f; ballVY = 1.5f;
    playerScore = 0; aiScore = 0; pongGameOver = false;
}

void updatePong() {
    ballX += ballVX; ballY += ballVY;
    if (ballY <= STATUS_BAR_H + 5 || ballY >= SCREEN_H - 5) ballVY = -ballVY;
    if (aiPaddleY + 20 < ballY) aiPaddleY += 2;
    else if (aiPaddleY + 20 > ballY) aiPaddleY -= 2;
    if (ballX <= 20 && ballY >= paddleY && ballY <= paddleY + 40) ballVX = -ballVX;
    if (ballX >= SCREEN_W - 20 && ballY >= aiPaddleY && ballY <= aiPaddleY + 40) ballVX = -ballVX;
    if (ballX < 0) { aiScore++; ballX = 160; ballY = 120; ballVX = 2.5f; }
    if (ballX > SCREEN_W) { playerScore++; ballX = 160; ballY = 120; ballVX = -2.5f; }
    if (playerScore >= 5 || aiScore >= 5) pongGameOver = true;
    drawPong();
    pushCanvas();
}

void drawPong() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    for (int i = STATUS_BAR_H; i < SCREEN_H; i += 10) canvas.fillRect(SCREEN_W/2 - 1, i, 2, 5, COL_WHITE);
    canvas.fillRect(10, paddleY, 6, 40, COL_CYAN);
    canvas.fillRect(SCREEN_W - 16, aiPaddleY, 6, 40, COL_RED);
    canvas.fillCircle((int)ballX, (int)ballY, 4, COL_WHITE);
    u8g2.setFont(u8g2_font_8x13_t_cyrillic);
    u8g2.setForegroundColor(COL_WHITE);
    u8g2.setCursor(SCREEN_W/2 - 30, STATUS_BAR_H + 16);
    u8g2.printf("%d:%d", playerScore, aiScore);
    if (pongGameOver) {
        u8g2.setForegroundColor(playerScore >= 5 ? COL_GREEN : COL_RED);
        u8g2.setCursor(110, 130);
        u8g2.print(playerScore >= 5 ? "ПОБЕДА!" : "ПРОИГРЫШ");
    }
}

// ============================================================
// BOTTLE FLIP
// ============================================================

void initBottle() {
    bottleScore = 0; bottleGameOver = false; bottleFlying = false;
    currentPlatform = 0; cameraOffsetX = 0; throwPower = 10;
    platX[0] = 40; platY[0] = SCREEN_H - 60; platW[0] = 50;
    for (int i = 1; i < NUM_PLATFORMS; i++) {
        platX[i] = platX[i-1] + random(60, 130);
        platY[i] = platY[i-1] + random(-40, 20);
        if (platY[i] < 80) platY[i] = 80;
        if (platY[i] > SCREEN_H - 40) platY[i] = SCREEN_H - 40;
        platW[i] = random(35, 65);
    }
    bottleX = platX[0] + platW[0] / 2.0f;
    bottleY = platY[0];
    bottleAngle = 0; bottleAngVel = 0;
}

void launchBottle() {
    bottleFlying = true;
    bottleVX = throwPower * 0.7f;
    bottleVY = -throwPower * 0.9f;
    bottleAngVel = throwPower * 0.25f;
}

void updateBottle() {
    if (!bottleFlying) return;
    bottleVY += 0.5f;
    bottleX += bottleVX;
    bottleY += bottleVY;
    bottleAngle += bottleAngVel * 0.05f;

    int nextPlat = currentPlatform + 1;
    if (nextPlat < NUM_PLATFORMS) {
        float platLeft = platX[nextPlat] - cameraOffsetX;
        float platRight = platLeft + platW[nextPlat];
        if (bottleY >= platY[nextPlat] - 5 && bottleY <= platY[nextPlat] + 10 &&
            bottleX > platLeft && bottleX < platRight && bottleVY > 0) {
            float normAngle = fmod(bottleAngle, 2.0f * 3.14159f);
            if (normAngle < 0) normAngle += 2.0f * 3.14159f;
            if (normAngle < 0.6f || normAngle > 2.0f * 3.14159f - 0.6f) {
                bottleScore++;
                bottleFlying = false;
                currentPlatform = nextPlat;
                bottleX = platLeft + platW[nextPlat] / 2.0f;
                bottleY = platY[nextPlat];
                bottleAngle = 0;
                cameraOffsetX += platX[nextPlat] - platX[currentPlatform - 1];
                bottleX = platX[nextPlat] - cameraOffsetX + platW[nextPlat] / 2.0f;
                if (nextPlat + 1 < NUM_PLATFORMS) {
                    platX[nextPlat + 1] = platX[nextPlat] + random(60, 130);
                    platY[nextPlat + 1] = platY[nextPlat] + random(-40, 20);
                    platW[nextPlat + 1] = random(35, 65);
                }
            }
        }
    }
    if (bottleY > SCREEN_H + 30) {
        bottleGameOver = true;
        bottleFlying = false;
    }
    drawBottle();
    pushCanvas();
}

void drawBottleSprite(float x, float y, float angle) {
    float cosA = cos(angle), sinA = sin(angle);
    int hw = 4, hh = 12;
    int x1 = x + (-hw * cosA - (-hh) * sinA), y1 = y + (-hw * sinA + (-hh) * cosA);
    int x2 = x + (hw * cosA - (-hh) * sinA), y2 = y + (hw * sinA + (-hh) * cosA);
    int x3 = x + (hw * cosA - hh * sinA), y3 = y + (hw * sinA + hh * cosA);
    int x4 = x + (-hw * cosA - hh * sinA), y4 = y + (-hw * sinA + hh * cosA);
    canvas.drawLine(x1, y1, x2, y2, COL_GREEN);
    canvas.drawLine(x2, y2, x3, y3, COL_GREEN);
    canvas.drawLine(x3, y3, x4, y4, COL_GREEN);
    canvas.drawLine(x4, y4, x1, y1, COL_GREEN);
}

void drawBottle() {
    canvas.fillScreen(COL_BLACK);
    drawStatusBar();
    for (int i = 0; i < NUM_PLATFORMS; i++) {
        int px = platX[i] - cameraOffsetX;
        if (px > -60 && px < SCREEN_W + 60) {
            canvas.fillRoundRect(px, platY[i], platW[i], 12, 3, COL_DARK_GRAY);
            canvas.drawRoundRect(px, platY[i], platW[i], 12, 3, COL_WHITE);
        }
    }
    drawBottleSprite(bottleX, bottleY - 12, bottleAngle);
    u8g2.setFont(u8g2_font_6x12_t_cyrillic);
    u8g2.setForegroundColor(COL_WHITE);
    u8g2.setCursor(4, SCREEN_H - 5);
    u8g2.printf("Сила: %d  Очки: %d", throwPower, bottleScore);
    if (bottleGameOver) {
        u8g2.setFont(u8g2_font_8x13_t_cyrillic);
        u8g2.setForegroundColor(COL_RED);
        u8g2.setCursor(100, 120);
        u8g2.print("GAME OVER");
        u8g2.setCursor(100, 140);
        u8g2.print("MID: заново");
    }
}

// ============================================================
// LITTLEFS & PREFERENCES
// ============================================================

void loadImagesFromLittleFS() {
    hasLockScreen = false; isMjpeg = false;
    if (LittleFS.exists("/lock.mjpeg")) {
        File f = LittleFS.open("/lock.mjpeg", "r");
        if (f) {
            lockScreenLen = f.size();
            if (lockScreenBuf) free(lockScreenBuf);
            lockScreenBuf = (uint8_t*)ps_malloc(lockScreenLen);
            if (lockScreenBuf) {
                f.read(lockScreenBuf, lockScreenLen);
                hasLockScreen = true;
                isMjpeg = true;
            }
            f.close();
        }
    } else if (LittleFS.exists("/lock.jpg")) {
        File f = LittleFS.open("/lock.jpg", "r");
        if (f) {
            lockScreenLen = f.size();
            if (lockScreenBuf) free(lockScreenBuf);
            lockScreenBuf = (uint8_t*)ps_malloc(lockScreenLen);
            if (lockScreenBuf) {
                f.read(lockScreenBuf, lockScreenLen);
                hasLockScreen = true;
            }
            f.close();
        }
    }

    hasWallpaper = false;
    if (LittleFS.exists("/wall.jpg")) {
        File f = LittleFS.open("/wall.jpg", "r");
        if (f) {
            wallpaperLen = f.size();
            if (wallpaperBuf) free(wallpaperBuf);
            wallpaperBuf = (uint8_t*)ps_malloc(wallpaperLen);
            if (wallpaperBuf) {
                f.read(wallpaperBuf, wallpaperLen);
                hasWallpaper = true;
            }
            f.close();
        }
    }
}

void loadPreferences() {
    prefs.begin("settings", false);
    wifiSSID = prefs.getString("wifi_ssid", "");
    wifiPass = prefs.getString("wifi_pass", "");
    apiKey = prefs.getString("api_key", "");
    apiModel = prefs.getString("api_model", "google/gemma-4-31b-it:free");
    apiUrl = prefs.getString("api_url", "https://openrouter.ai/api/v1/chat/completions");
    ecoMode = prefs.getBool("eco_mode", false);
    desktopStyle = prefs.getInt("desk_style", 0);

    int hlIdx = prefs.getInt("hl_color", 0);
    uint16_t hlColors[] = {COL_CYAN, COL_ORANGE, COL_GREEN, COL_PURPLE, COL_RED, COL_WHITE};
    colHighlight = hlColors[hlIdx];

    int tIdx = prefs.getInt("txt_color", 0);
    uint16_t txtColors[] = {COL_WHITE, COL_LIGHT_GRAY, COL_MINT, COL_YELLOW, COL_CYAN};
    colText = txtColors[tIdx];

    int nIdx = prefs.getInt("neu_color", 0);
    uint16_t neuColors[] = {COL_ORANGE, COL_GOLD, COL_TEAL, COL_PINK, COL_GREEN};
    colNeural = neuColors[nIdx];

    fontSize = prefs.getInt("font_sz", 1);
    desktopLayout = (DesktopLayout)prefs.getInt("layout", 0);

    for (int i = 0; i < 4; i++) {
        String key = "sec_" + String(i);
        sectionOrder[i] = prefs.getInt(key.c_str(), i);
    }
    prefs.end();
}

void savePreferences() {
    prefs.begin("settings", false);
    prefs.putString("wifi_ssid", wifiSSID);
    prefs.putString("wifi_pass", wifiPass);
    prefs.putString("api_key", apiKey);
    prefs.putString("api_model", apiModel);
    prefs.putString("api_url", apiUrl);
    prefs.putBool("eco_mode", ecoMode);
    prefs.putInt("desk_style", desktopStyle);
    prefs.putInt("hl_color", colHighlight);
    prefs.putInt("txt_color", colText);
    prefs.putInt("neu_color", colNeural);
    prefs.putInt("font_sz", fontSize);
    prefs.putInt("layout", desktopLayout);
    for (int i = 0; i < 4; i++) {
        String key = "sec_" + String(i);
        prefs.putInt(key.c_str(), sectionOrder[i]);
    }
    prefs.end();
}
