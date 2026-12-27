#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <math.h>
#include "pin_config.h"

static constexpr const char *FIRMWARE_VERSION = "1.0.0";
static constexpr uint8_t BL_PWM_CHANNEL = 0;
static constexpr uint32_t BL_PWM_FREQ = 5000;
static constexpr uint8_t BL_PWM_RES = 8;

static constexpr size_t MAX_TEXT_LEN = 120;
static constexpr size_t NUM_SPARKLES = 22;

enum class AnimMode : uint8_t {
    Scroll = 0,
    Flash,
    Rainbow,
    Pulse,
    Bounce,
    Sparkle,
    COUNT
};

struct ClipConfig {
    String text = "HELLO WORLD!";
    AnimMode mode = AnimMode::Scroll;
    uint32_t fgRgb = 0xFF2E97;
    uint32_t bgRgb = 0x000000;
    uint8_t speed = 55;       // 1..100
    uint8_t size = 2;         // 1=small, 2=medium, 3=large
    uint8_t brightness = 220; // 10..255
    uint8_t rotation = 1;     // 1 or 3 (landscape normal / flipped 180)
};

struct Sparkle {
    int16_t x;
    int16_t y;
    uint8_t phase;
    uint8_t speed;
    uint8_t radius;
};

TFT_eSPI tft = TFT_eSPI();
TFT_eSprite sprite = TFT_eSprite(&tft);
Preferences prefs;
ClipConfig cfg;

Sparkle sparkles[NUM_SPARKLES];
String serialLineBuf;

// Animation state
float scrollX = SCREEN_WIDTH;
float bounceX = 0.0f;
float bounceDir = 1.0f;
uint32_t lastFrameMs = 0;
uint32_t animStartMs = 0;

// Button debounce state
bool lastBtn1 = HIGH;
bool lastBtn2 = HIGH;
uint32_t lastBtn1Ms = 0;
uint32_t lastBtn2Ms = 0;

// ---------- Color & Mode Helpers ----------

const char *modeToString(AnimMode m) {
    switch (m) {
        case AnimMode::Scroll:  return "scroll";
        case AnimMode::Flash:   return "flash";
        case AnimMode::Rainbow: return "rainbow";
        case AnimMode::Pulse:   return "pulse";
        case AnimMode::Bounce:  return "bounce";
        case AnimMode::Sparkle: return "sparkle";
        default:                return "scroll";
    }
}

AnimMode stringToMode(const char *s) {
    if (!s) return AnimMode::Scroll;
    if (strcmp(s, "flash") == 0)   return AnimMode::Flash;
    if (strcmp(s, "rainbow") == 0) return AnimMode::Rainbow;
    if (strcmp(s, "pulse") == 0)   return AnimMode::Pulse;
    if (strcmp(s, "bounce") == 0)  return AnimMode::Bounce;
    if (strcmp(s, "sparkle") == 0) return AnimMode::Sparkle;
    return AnimMode::Scroll;
}

uint16_t rgb888To565(uint32_t rgb) {
    uint8_t r = (rgb >> 16) & 0xFF;
    uint8_t g = (rgb >> 8) & 0xFF;
    uint8_t b = rgb & 0xFF;
    return tft.color565(r, g, b);
}

uint16_t lerpColor565(uint32_t rgbA, uint32_t rgbB, float t) {
    t = constrain(t, 0.0f, 1.0f);
    uint8_t rA = (rgbA >> 16) & 0xFF, gA = (rgbA >> 8) & 0xFF, bA = rgbA & 0xFF;
    uint8_t rB = (rgbB >> 16) & 0xFF, gB = (rgbB >> 8) & 0xFF, bB = rgbB & 0xFF;
    uint8_t r = (uint8_t)(rA + (rB - rA) * t);
    uint8_t g = (uint8_t)(gA + (gB - gA) * t);
    uint8_t b = (uint8_t)(bA + (bB - bA) * t);
    return tft.color565(r, g, b);
}

uint16_t hsvTo565(float hDeg, float s, float v) {
    while (hDeg < 0.0f) hDeg += 360.0f;
    while (hDeg >= 360.0f) hDeg -= 360.0f;
    float c = v * s;
    float x = c * (1.0f - fabsf(fmodf(hDeg / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0, g = 0, b = 0;
    if (hDeg < 60)       { r = c; g = x; b = 0; }
    else if (hDeg < 120) { r = x; g = c; b = 0; }
    else if (hDeg < 180) { r = 0; g = c; b = x; }
    else if (hDeg < 240) { r = 0; g = x; b = c; }
    else if (hDeg < 300) { r = x; g = 0; b = c; }
    else                 { r = c; g = 0; b = x; }
    return tft.color565(
        (uint8_t)((r + m) * 255.0f),
        (uint8_t)((g + m) * 255.0f),
        (uint8_t)((b + m) * 255.0f)
    );
}

bool parseHexColor(const char *hex, uint32_t &outRgb) {
    if (!hex) return false;
    if (hex[0] == '#') hex++;
    if (strlen(hex) != 6) return false;
    char *endPtr = nullptr;
    unsigned long val = strtoul(hex, &endPtr, 16);
    if (!endPtr || *endPtr != '\0') return false;
    outRgb = (uint32_t)(val & 0xFFFFFF);
    return true;
}

String rgbToHex(uint32_t rgb) {
    char buf[8];
    snprintf(buf, sizeof(buf), "#%06X", (unsigned int)(rgb & 0xFFFFFF));
    return String(buf);
}

float readBatteryVoltage() {
    uint32_t mv = analogReadMilliVolts(PIN_BAT_VOLT);
    // T-Display-S3 uses a 1:2 voltage divider on GPIO 4
    return (mv * 2.0f) / 1000.0f;
}

// ---------- Persistence (NVS) ----------

void loadConfig() {
    prefs.begin("hairclip", true);
    cfg.text = prefs.getString("text", "HELLO WORLD!");
    cfg.mode = static_cast<AnimMode>(
        constrain(prefs.getUChar("mode", 0), 0, static_cast<uint8_t>(AnimMode::COUNT) - 1)
    );
    cfg.fgRgb = prefs.getUInt("fg", 0xFF2E97);
    cfg.bgRgb = prefs.getUInt("bg", 0x000000);
    cfg.speed = constrain(prefs.getUChar("speed", 55), 1, 100);
    cfg.size = constrain(prefs.getUChar("size", 2), 1, 3);
    cfg.brightness = constrain(prefs.getUChar("bright", 220), 10, 255);
    uint8_t rot = prefs.getUChar("rot", 1);
    cfg.rotation = (rot == 3) ? 3 : 1;
    prefs.end();
}

void saveConfig() {
    prefs.begin("hairclip", false);
    prefs.putString("text", cfg.text);
    prefs.putUChar("mode", static_cast<uint8_t>(cfg.mode));
    prefs.putUInt("fg", cfg.fgRgb);
    prefs.putUInt("bg", cfg.bgRgb);
    prefs.putUChar("speed", cfg.speed);
    prefs.putUChar("size", cfg.size);
    prefs.putUChar("bright", cfg.brightness);
    prefs.putUChar("rot", cfg.rotation);
    prefs.end();
}

// ---------- Display Helpers ----------

void applyFontToSprite() {
    switch (cfg.size) {
        case 1:
            sprite.setFreeFont(&FreeSansBold12pt7b);
            sprite.setTextSize(1);
            break;
        case 2:
            sprite.setFreeFont(&FreeSansBold24pt7b);
            sprite.setTextSize(1);
            break;
        case 3:
        default:
            sprite.setFreeFont(&FreeSansBold24pt7b);
            sprite.setTextSize(2);
            break;
    }
}

void resetAnimationState() {
    scrollX = SCREEN_WIDTH + 10;
    bounceX = 12.0f;
    bounceDir = 1.0f;
    animStartMs = millis();
}

void applyHardwareConfig() {
    tft.setRotation(cfg.rotation);
    ledcWrite(BL_PWM_CHANNEL, cfg.brightness);
}

void initSparkles() {
    for (size_t i = 0; i < NUM_SPARKLES; i++) {
        sparkles[i].x = random(8, SCREEN_WIDTH - 8);
        sparkles[i].y = random(8, SCREEN_HEIGHT - 8);
        sparkles[i].phase = random(0, 255);
        sparkles[i].speed = random(2, 7);
        sparkles[i].radius = random(2, 6);
    }
}

// ---------- Rendering ----------

void renderFrame(float dtSec) {
    uint16_t bg565 = rgb888To565(cfg.bgRgb);
    uint16_t fg565 = rgb888To565(cfg.fgRgb);

    sprite.fillSprite(bg565);
    applyFontToSprite();
    sprite.setTextWrap(false);

    const String &txt = cfg.text.length() > 0 ? cfg.text : String(" ");
    int16_t textW = sprite.textWidth(txt);
    int16_t centerY = SCREEN_HEIGHT / 2;
    uint32_t now = millis();
    float elapsed = (now - animStartMs) / 1000.0f;
    float speedNorm = cfg.speed / 100.0f; // 0.01 .. 1.0

    switch (cfg.mode) {
        case AnimMode::Scroll: {
            float pxPerSec = 40.0f + speedNorm * 280.0f;
            scrollX -= pxPerSec * dtSec;
            if (scrollX < -(textW + 24)) {
                scrollX = SCREEN_WIDTH + 16;
            }
            sprite.setTextDatum(ML_DATUM);
            sprite.setTextColor(fg565, bg565);
            sprite.drawString(txt, (int32_t)scrollX, centerY);
            break;
        }

        case AnimMode::Flash: {
            float hz = 0.7f + speedNorm * 5.3f;
            bool on = fmodf(elapsed * hz, 1.0f) < 0.55f;
            if (on) {
                sprite.setTextDatum(MC_DATUM);
                sprite.setTextColor(fg565, bg565);
                sprite.drawString(txt, SCREEN_WIDTH / 2, centerY);
            }
            break;
        }

        case AnimMode::Rainbow: {
            float pxPerSec = 35.0f + speedNorm * 240.0f;
            bool shouldScroll = (textW > SCREEN_WIDTH - 16);
            int32_t drawX = (SCREEN_WIDTH - textW) / 2;
            if (shouldScroll) {
                scrollX -= pxPerSec * dtSec;
                if (scrollX < -(textW + 24)) {
                    scrollX = SCREEN_WIDTH + 16;
                }
                drawX = (int32_t)scrollX;
            }

            sprite.setTextDatum(ML_DATUM);
            float baseHue = fmodf(elapsed * (60.0f + speedNorm * 220.0f), 360.0f);
            int32_t cursorX = drawX;
            for (size_t i = 0; i < txt.length(); i++) {
                char chBuf[2] = { txt[i], '\0' };
                uint16_t c565 = hsvTo565(baseHue + i * 24.0f, 1.0f, 1.0f);
                sprite.setTextColor(c565, bg565);
                sprite.drawString(chBuf, cursorX, centerY);
                cursorX += sprite.textWidth(chBuf);
            }
            break;
        }

        case AnimMode::Pulse: {
            float hz = 0.4f + speedNorm * 2.6f;
            float wave = 0.5f + 0.5f * sinf(elapsed * hz * 2.0f * PI);
            uint16_t pulseCol = lerpColor565(cfg.bgRgb, cfg.fgRgb, 0.12f + 0.88f * wave);
            sprite.setTextDatum(MC_DATUM);
            sprite.setTextColor(pulseCol, bg565);
            sprite.drawString(txt, SCREEN_WIDTH / 2, centerY);
            break;
        }

        case AnimMode::Bounce: {
            float pxPerSec = 35.0f + speedNorm * 220.0f;
            if (textW <= SCREEN_WIDTH - 16) {
                float minX = 8.0f;
                float maxX = (float)(SCREEN_WIDTH - textW - 8);
                bounceX += bounceDir * pxPerSec * dtSec;
                if (bounceX >= maxX) {
                    bounceX = maxX;
                    bounceDir = -1.0f;
                } else if (bounceX <= minX) {
                    bounceX = minX;
                    bounceDir = 1.0f;
                }
                float yOff = sinf(elapsed * (2.0f + speedNorm * 5.0f)) * 18.0f;
                sprite.setTextDatum(ML_DATUM);
                sprite.setTextColor(fg565, bg565);
                sprite.drawString(txt, (int32_t)bounceX, (int32_t)(centerY + yOff));
            } else {
                // Text wider than screen: pan back and forth
                float minX = (float)(SCREEN_WIDTH - textW - 12);
                float maxX = 12.0f;
                bounceX += bounceDir * pxPerSec * dtSec;
                if (bounceX >= maxX) {
                    bounceX = maxX;
                    bounceDir = -1.0f;
                } else if (bounceX <= minX) {
                    bounceX = minX;
                    bounceDir = 1.0f;
                }
                sprite.setTextDatum(ML_DATUM);
                sprite.setTextColor(fg565, bg565);
                sprite.drawString(txt, (int32_t)bounceX, centerY);
            }
            break;
        }

        case AnimMode::Sparkle: {
            // Draw twinkling 4-point star sparkles behind/around text
            uint8_t step = (uint8_t)(1 + speedNorm * 8.0f);
            for (size_t i = 0; i < NUM_SPARKLES; i++) {
                uint16_t nextPhase = sparkles[i].phase + sparkles[i].speed + step;
                if (nextPhase > 255) {
                    sparkles[i].x = random(6, SCREEN_WIDTH - 6);
                    sparkles[i].y = random(6, SCREEN_HEIGHT - 6);
                    sparkles[i].radius = random(2, 7);
                    nextPhase = 0;
                }
                sparkles[i].phase = (uint8_t)nextPhase;
                float intensity = sinf((sparkles[i].phase / 255.0f) * PI);
                if (intensity > 0.1f) {
                    uint16_t sCol = lerpColor565(cfg.bgRgb, 0xFFFFFF, intensity);
                    int16_t r = (int16_t)(sparkles[i].radius * intensity);
                    if (r < 1) r = 1;
                    sprite.drawFastHLine(sparkles[i].x - r, sparkles[i].y, 2 * r + 1, sCol);
                    sprite.drawFastVLine(sparkles[i].x, sparkles[i].y - r, 2 * r + 1, sCol);
                }
            }

            if (textW > SCREEN_WIDTH - 16) {
                float pxPerSec = 35.0f + speedNorm * 220.0f;
                scrollX -= pxPerSec * dtSec;
                if (scrollX < -(textW + 24)) scrollX = SCREEN_WIDTH + 16;
                sprite.setTextDatum(ML_DATUM);
                sprite.setTextColor(fg565);
                sprite.drawString(txt, (int32_t)scrollX, centerY);
            } else {
                sprite.setTextDatum(MC_DATUM);
                sprite.setTextColor(fg565);
                sprite.drawString(txt, SCREEN_WIDTH / 2, centerY);
            }
            break;
        }

        default:
            break;
    }

    sprite.pushSprite(0, 0);
}

// ---------- Serial JSON Protocol ----------

void sendJsonLine(const JsonDocument &doc) {
    String out;
    serializeJson(doc, out);
    out += '\n';
    Serial.write(reinterpret_cast<const uint8_t *>(out.c_str()), out.length());
    Serial.flush();
}

void sendConfigJson(const char *type) {
    JsonDocument doc;
    doc["type"] = type;
    doc["version"] = FIRMWARE_VERSION;
    doc["text"] = cfg.text;
    doc["mode"] = modeToString(cfg.mode);
    doc["fg"] = rgbToHex(cfg.fgRgb);
    doc["bg"] = rgbToHex(cfg.bgRgb);
    doc["speed"] = cfg.speed;
    doc["size"] = cfg.size;
    doc["brightness"] = cfg.brightness;
    doc["rotation"] = cfg.rotation;
    doc["battery_v"] = roundf(readBatteryVoltage() * 100.0f) / 100.0f;
    sendJsonLine(doc);
}

void sendErrorJson(const char *message) {
    JsonDocument doc;
    doc["type"] = "error";
    doc["message"] = message;
    sendJsonLine(doc);
}

void handleSerialCommand(const String &line) {
    if (line.length() == 0) return;

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, line);
    if (err) {
        sendErrorJson("Invalid JSON");
        return;
    }

    const char *cmd = doc["cmd"] | "";
    if (strcmp(cmd, "ping") == 0) {
        JsonDocument res;
        res["type"] = "pong";
        res["version"] = FIRMWARE_VERSION;
        sendJsonLine(res);
        return;
    }

    if (strcmp(cmd, "get") == 0) {
        sendConfigJson("config");
        return;
    }

    if (strcmp(cmd, "set") == 0) {
        bool animResetNeeded = false;

        if (doc["text"].is<const char *>()) {
            String newText = doc["text"].as<const char *>();
            if (newText.length() > MAX_TEXT_LEN) {
                newText = newText.substring(0, MAX_TEXT_LEN);
            }
            if (newText != cfg.text) {
                cfg.text = newText;
                animResetNeeded = true;
            }
        }

        if (doc["mode"].is<const char *>()) {
            AnimMode newMode = stringToMode(doc["mode"].as<const char *>());
            if (newMode != cfg.mode) {
                cfg.mode = newMode;
                animResetNeeded = true;
            }
        }

        if (doc["fg"].is<const char *>()) {
            uint32_t parsed = 0;
            if (parseHexColor(doc["fg"].as<const char *>(), parsed)) {
                cfg.fgRgb = parsed;
            }
        }

        if (doc["bg"].is<const char *>()) {
            uint32_t parsed = 0;
            if (parseHexColor(doc["bg"].as<const char *>(), parsed)) {
                cfg.bgRgb = parsed;
            }
        }

        if (doc["speed"].is<int>()) {
            cfg.speed = (uint8_t)constrain(doc["speed"].as<int>(), 1, 100);
        }

        if (doc["size"].is<int>()) {
            uint8_t newSize = (uint8_t)constrain(doc["size"].as<int>(), 1, 3);
            if (newSize != cfg.size) {
                cfg.size = newSize;
                animResetNeeded = true;
            }
        }

        if (doc["brightness"].is<int>()) {
            cfg.brightness = (uint8_t)constrain(doc["brightness"].as<int>(), 10, 255);
        }

        if (doc["rotation"].is<int>()) {
            int rot = doc["rotation"].as<int>();
            cfg.rotation = (rot == 3) ? 3 : 1;
        }

        applyHardwareConfig();
        if (animResetNeeded) {
            resetAnimationState();
        }
        saveConfig();
        sendConfigJson("ok");
        return;
    }

    sendErrorJson("Unknown command");
}

void pollSerial() {
    while (Serial.available() > 0) {
        char c = (char)Serial.read();
        if (c == '\r') continue;
        if (c == '\n') {
            serialLineBuf.trim();
            if (serialLineBuf.length() > 0) {
                handleSerialCommand(serialLineBuf);
            }
            serialLineBuf = "";
        } else if (serialLineBuf.length() < 512) {
            serialLineBuf += c;
        }
    }
}

// ---------- Physical Buttons ----------

void pollButtons() {
    uint32_t now = millis();
    bool b1 = digitalRead(PIN_BUTTON_1);
    bool b2 = digitalRead(PIN_BUTTON_2);

    // Button 1 (GPIO 0): cycle animation mode
    if (lastBtn1 == HIGH && b1 == LOW && (now - lastBtn1Ms > 220)) {
        lastBtn1Ms = now;
        uint8_t next = (static_cast<uint8_t>(cfg.mode) + 1) % static_cast<uint8_t>(AnimMode::COUNT);
        cfg.mode = static_cast<AnimMode>(next);
        resetAnimationState();
        saveConfig();
        sendConfigJson("config");
    }
    lastBtn1 = b1;

    // Button 2 (GPIO 14): flip screen 180 degrees (left/right hair clip)
    if (lastBtn2 == HIGH && b2 == LOW && (now - lastBtn2Ms > 220)) {
        lastBtn2Ms = now;
        cfg.rotation = (cfg.rotation == 1) ? 3 : 1;
        applyHardwareConfig();
        saveConfig();
        sendConfigJson("config");
    }
    lastBtn2 = b2;
}

// ---------- Arduino Lifecycle ----------

void setup() {
    // Keep power on when running from LiPo battery
    pinMode(PIN_POWER_ON, OUTPUT);
    digitalWrite(PIN_POWER_ON, HIGH);

    pinMode(PIN_BUTTON_1, INPUT_PULLUP);
    pinMode(PIN_BUTTON_2, INPUT_PULLUP);
    analogReadResolution(12);

    Serial.begin(115200);
    Serial.setTimeout(50);

    loadConfig();

    tft.init();
    tft.setRotation(cfg.rotation);
    tft.fillScreen(TFT_BLACK);

    // PWM backlight brightness
    ledcSetup(BL_PWM_CHANNEL, BL_PWM_FREQ, BL_PWM_RES);
    ledcAttachPin(PIN_LCD_BL, BL_PWM_CHANNEL);
    ledcWrite(BL_PWM_CHANNEL, cfg.brightness);

    // Allocate full-screen 16-bit sprite (uses PSRAM if available)
    sprite.setColorDepth(16);
    sprite.createSprite(SCREEN_WIDTH, SCREEN_HEIGHT);

    randomSeed(esp_random());
    initSparkles();
    resetAnimationState();
    lastFrameMs = millis();

    sendConfigJson("ready");
}

void loop() {
    pollSerial();
    pollButtons();

    uint32_t now = millis();
    uint32_t dtMs = now - lastFrameMs;
    if (dtMs >= 16) { // ~60 FPS cap
        lastFrameMs = now;
        float dtSec = min(dtMs, (uint32_t)100) / 1000.0f;
        renderFrame(dtSec);
    }
}
