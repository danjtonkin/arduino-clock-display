// ============================================================
// Rainbow Clock: a fun dial clock for a round GC9A01 display
// on an ESP32-C3 Super Mini. Gets the time from the internet
// (NTP) over WiFi and every 30 seconds flips over to show a
// big digital clock for a few seconds.
// ============================================================
#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include <sys/time.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include "secrets.h"

// ============================================================
// Settings
// ============================================================
// POSIX timezone string. US Central (CST/CDT with daylight saving).
// Eastern: "EST5EDT,M3.2.0,M11.1.0"  Mountain: "MST7MDT,M3.2.0,M11.1.0"
// Pacific: "PST8PDT,M3.2.0,M11.1.0"  UK: "GMT0BST,M3.5.0/1,M10.5.0"
const char* TZ_INFO = "CST6CDT,M3.2.0,M11.1.0";

// In each 30-second block the dial shows for ANALOG_SECONDS,
// then the digital clock shows for the rest.
const int ANALOG_SECONDS = 22;          // digital at :22-:29 and :52-:59

// Night look (dark face, moon and stars) between these hours.
const int NIGHT_START_HOUR = 19;        // 7 pm
const int NIGHT_END_HOUR   = 7;         // 7 am

const bool USE_24_HOUR = false;

// Which picture to draw (declared up here for Arduino's auto-prototypes)
enum Face { FACE_ANALOG, FACE_DIGITAL, FACE_WAITING };

// ============================================================
// Display configuration (same wiring as statusled)
// ============================================================
class LGFX : public lgfx::LGFX_Device
{
    lgfx::Panel_GC9A01 _panel_instance;
    lgfx::Bus_SPI _bus_instance;

public:
    LGFX(void)
    {
        {
            auto cfg = _bus_instance.config();
            cfg.spi_host = SPI2_HOST;
            cfg.spi_mode = 0;
            cfg.freq_write = 40000000;
            cfg.freq_read  = 16000000;
            cfg.spi_3wire = false;
            cfg.use_lock = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk = 4;
            cfg.pin_mosi = 6;
            cfg.pin_miso = -1;
            cfg.pin_dc   = 3;
            _bus_instance.config(cfg);
            _panel_instance.setBus(&_bus_instance);
        }
        {
            auto cfg = _panel_instance.config();
            cfg.pin_cs   = 7;
            cfg.pin_rst  = 2;
            cfg.pin_busy = -1;
            cfg.panel_width  = 240;
            cfg.panel_height = 240;
            cfg.memory_width  = 240;
            cfg.memory_height = 240;
            cfg.offset_x = 0;
            cfg.offset_y = 0;
            cfg.offset_rotation = 0;
            cfg.dummy_read_pixel = 8;
            cfg.dummy_read_bits = 1;
            cfg.readable = false;
            cfg.invert = false;
            cfg.rgb_order = 1;
            cfg.dlen_16bit = false;
            cfg.bus_shared = false;
            _panel_instance.config(cfg);
        }
        setPanel(&_panel_instance);
    }
};

LGFX display;
// Half-screen frame buffer (240x120, 16-bit = 57 KB). Each frame is drawn
// twice, once per half, because a full 115 KB buffer doesn't fit in one
// block of RAM next to WiFi.
LGFX_Sprite fb(&display);

const int W  = 240;
const int CX = 120;
const int BAND = 120;   // height of one half-screen strip
int CY = 120;           // centre y inside the strip being drawn

// ============================================================
// Colors
// ============================================================
static inline uint16_t C(uint8_t r, uint8_t g, uint8_t b) { return lgfx::color565(r, g, b); }

const uint16_t BLACK = 0x0000;
const uint16_t WHITE = 0xFFFF;

// One candy color per hour, 1 o'clock .. 12 o'clock
uint16_t hourColor[12];
// Dark ink used for numbers and outlines
uint16_t INK;

uint16_t hsv(float h, float s, float v)
{
    h = fmodf(h, 360.0f);
    if (h < 0) h += 360.0f;
    float c = v * s;
    float x = c * (1 - fabsf(fmodf(h / 60.0f, 2) - 1));
    float m = v - c;
    float r, g, b;
    if      (h < 60)  { r = c; g = x; b = 0; }
    else if (h < 120) { r = x; g = c; b = 0; }
    else if (h < 180) { r = 0; g = c; b = x; }
    else if (h < 240) { r = 0; g = x; b = c; }
    else if (h < 300) { r = x; g = 0; b = c; }
    else              { r = c; g = 0; b = x; }
    return C((r + m) * 255, (g + m) * 255, (b + m) * 255);
}

void initColors()
{
    INK = C(40, 30, 70);
    const uint8_t pal[12][3] = {
        {255, 160,  60},   // 1  orange
        {255, 215,  60},   // 2  yellow
        {170, 230,  80},   // 3  lime
        { 90, 215, 120},   // 4  green
        { 70, 215, 200},   // 5  teal
        { 90, 185, 255},   // 6  sky
        {120, 150, 255},   // 7  blue
        {170, 125, 255},   // 8  purple
        {220, 115, 245},   // 9  violet
        {255, 120, 200},   // 10 pink
        {255, 110, 140},   // 11 rose
        {255,  95,  95},   // 12 red
    };
    for (int i = 0; i < 12; i++)
        hourColor[i] = C(pal[i][0], pal[i][1], pal[i][2]);
}

// ============================================================
// Geometry helpers. Angles are clock degrees: 0 = 12 o'clock,
// increasing clockwise.
// ============================================================
static inline float px(float deg, float r) { return CX + r * sinf(deg * DEG_TO_RAD); }
static inline float py(float deg, float r) { return CY - r * cosf(deg * DEG_TO_RAD); }

// LovyanGFX arcs use 0 = 3 o'clock
static inline float arcDeg(float clockDeg) { return clockDeg - 90.0f; }

void hand(float deg, float len, float tail, float radius, uint16_t color, uint16_t outline)
{
    int x0 = px(deg + 180, tail), y0 = py(deg + 180, tail);
    int x1 = px(deg, len),        y1 = py(deg, len);
    fb.drawWideLine(x0, y0, x1, y1, radius + 2, outline);
    fb.drawWideLine(x0, y0, x1, y1, radius, color);
}

// A heart centred at radius r on the given angle, point facing the middle.
void heart(float deg, float r, float s, uint16_t color)
{
    float ux = sinf(deg * DEG_TO_RAD), uy = -cosf(deg * DEG_TO_RAD);   // outward
    float vx = -uy, vy = ux;                                          // sideways
    float cx = px(deg, r), cy = py(deg, r);

    float lx = cx + ux * s * 0.25f + vx * s * 0.48f;
    float ly = cy + uy * s * 0.25f + vy * s * 0.48f;
    float rx = cx + ux * s * 0.25f - vx * s * 0.48f;
    float ry = cy + uy * s * 0.25f - vy * s * 0.48f;
    float tx = cx - ux * s * 0.95f, ty = cy - uy * s * 0.95f;

    fb.fillSmoothCircle(lx, ly, s * 0.52f, color);
    fb.fillSmoothCircle(rx, ry, s * 0.52f, color);
    fb.fillTriangle(tx, ty,
                    cx + ux * s * 0.05f + vx * s * 0.98f, cy + uy * s * 0.05f + vy * s * 0.98f,
                    cx + ux * s * 0.05f - vx * s * 0.98f, cy + uy * s * 0.05f - vy * s * 0.98f,
                    color);
}

// Five-pointed star
void star(float x, float y, float r, uint16_t color)
{
    float pts[10][2];
    for (int i = 0; i < 10; i++)
    {
        float a = (i * 36.0f) * DEG_TO_RAD;
        float rr = (i % 2 == 0) ? r : r * 0.45f;
        pts[i][0] = x + rr * sinf(a);
        pts[i][1] = y - rr * cosf(a);
    }
    for (int i = 0; i < 10; i++)
    {
        int j = (i + 1) % 10;
        fb.fillTriangle(x, y, pts[i][0], pts[i][1], pts[j][0], pts[j][1], color);
    }
}

void sun(int x, int y, int r, float spin)
{
    uint16_t ray = C(255, 170, 40);
    for (int i = 0; i < 8; i++)
    {
        float a = (i * 45 + spin) * DEG_TO_RAD;
        fb.drawWideLine(x + (r + 3) * sinf(a), y - (r + 3) * cosf(a),
                        x + (r + 8) * sinf(a), y - (r + 8) * cosf(a), 1.6f, ray);
    }
    fb.fillSmoothCircle(x, y, r, C(255, 210, 50));
    // little smiley face
    fb.fillCircle(x - 3, y - 2, 1, INK);
    fb.fillCircle(x + 3, y - 2, 1, INK);
    fb.drawArc(x, y + 1, 4, 3, 20, 160, INK);
}

void moon(int x, int y, int r, uint16_t faceColor)
{
    fb.fillSmoothCircle(x, y, r, C(255, 236, 150));
    fb.fillSmoothCircle(x + r * 0.55f, y - r * 0.35f, r * 0.85f, faceColor);
}

// ============================================================
// Time
// ============================================================
bool timeValid()
{
    return time(nullptr) > 1700000000;   // after Nov 2023 = NTP has synced
}

void getNow(struct tm& t, int& ms)
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    localtime_r(&tv.tv_sec, &t);
    ms = tv.tv_usec / 1000;
}

bool isNight(const struct tm& t)
{
    return t.tm_hour >= NIGHT_START_HOUR || t.tm_hour < NIGHT_END_HOUR;
}

// ============================================================
// Analog dial
// ============================================================
// Fixed star positions for the night sky (x, y offsets from centre)
const int8_t STARS[][2] = {
    {-55, -40}, {48, -52}, {-30, -68}, {62, -10}, {-66, 8},
    {-42, 45},  {50, 40},  {20, -75},  {-15, 62}, {72, 22},
    {-70, -22}, {30, 66},
};

void drawAnalog(const struct tm& t, int ms)
{
    bool night = isNight(t);
    uint16_t face    = night ? C(22, 26, 70)  : C(255, 248, 225);
    uint16_t dots    = night ? C(150, 160, 220) : C(190, 170, 200);
    uint16_t outline = night ? WHITE : INK;

    fb.fillScreen(BLACK);

    // Rainbow ring with one candy wedge per hour
    int curHour12 = t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
    for (int h = 1; h <= 12; h++)
    {
        float a = h * 30.0f;
        uint16_t col = (h == curHour12) ? WHITE : hourColor[h - 1];
        fb.fillArc(CX, CY, 96, 119, arcDeg(a - 14), arcDeg(a + 14), col);
    }

    // Face
    fb.fillSmoothCircle(CX, CY, 93, face);

    // Night sky: twinkling stars
    if (night)
    {
        int n = sizeof(STARS) / sizeof(STARS[0]);
        for (int i = 0; i < n; i++)
        {
            bool bright = ((t.tm_sec + i) % 4) != 0;
            uint16_t sc = bright ? C(255, 240, 170) : C(120, 120, 170);
            star(CX + STARS[i][0], CY + STARS[i][1], bright ? 4 : 3, sc);
        }
        moon(CX, CY + 45, 13, face);
    }
    else
    {
        sun(CX, CY + 45, 10, (t.tm_sec * 1000 + ms) * 0.006f);
    }

    // Minute dots
    for (int i = 0; i < 60; i++)
    {
        float a = i * 6.0f;
        if (i % 5 == 0)
            fb.fillSmoothCircle(px(a, 86), py(a, 86), 3, dots);
        else
            fb.fillCircle(px(a, 86), py(a, 86), 1, dots);
    }

    // Numbers on the wedges
    fb.setFont(&fonts::FreeSansBold12pt7b);
    fb.setTextDatum(middle_center);
    for (int h = 1; h <= 12; h++)
    {
        float a = h * 30.0f;
        fb.setTextColor(h == curHour12 ? hourColor[h - 1] : INK);
        char buf[3];
        snprintf(buf, sizeof(buf), "%d", h);
        // nudge down a pixel: FreeFont digits sit slightly high
        fb.drawString(buf, px(a, 107.5f), py(a, 107.5f) + 1);
    }

    // Hands
    float sec  = t.tm_sec + ms / 1000.0f;
    float minA = (t.tm_min + sec / 60.0f) * 6.0f;
    float hrA  = ((t.tm_hour % 12) + t.tm_min / 60.0f + sec / 3600.0f) * 30.0f;
    float secA = sec * 6.0f;

    hand(hrA,  50, 10, 5.0f, C(240, 60, 140), outline);   // pink hour hand
    hand(minA, 74, 12, 3.6f, C(40, 150, 235), outline);   // blue minute hand

    // Second hand with a heart on the end
    uint16_t secCol = C(255, 120, 0);
    fb.drawWideLine(px(secA + 180, 18), py(secA + 180, 18),
                    px(secA, 66), py(secA, 66), 1.3f, secCol);
    heart(secA, 72, 7, secCol);

    // Smiley centre cap
    fb.fillSmoothCircle(CX, CY, 10, outline);
    fb.fillSmoothCircle(CX, CY, 8, C(255, 215, 60));
    fb.fillCircle(CX - 3, CY - 2, 1, INK);
    fb.fillCircle(CX + 3, CY - 2, 1, INK);
    fb.drawArc(CX, CY + 1, 4, 3, 20, 160, INK);
}

// ============================================================
// Digital clock
// ============================================================
const char* DAY_NAMES[] = { "Sunday", "Monday", "Tuesday", "Wednesday",
                            "Thursday", "Friday", "Saturday" };
const char* MONTH_NAMES[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                              "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

const char* greeting(const struct tm& t)
{
    int h = t.tm_hour;
    if (h >= 5 && h < 12)  return "Good morning!";
    if (h >= 12 && h < 17) return "Good afternoon!";
    if (h >= 17 && h < 20) return "Good evening!";
    return "Sweet dreams!";
}

void drawDigital(const struct tm& t, int ms)
{
    fb.fillScreen(BLACK);

    // Seconds ring: rainbow ticks fill up as the minute goes by
    for (int i = 0; i < 60; i++)
    {
        float a = i * 6.0f;
        uint16_t col = (i <= t.tm_sec) ? hsv(i * 6.0f, 0.65f, 1.0f) : C(45, 45, 70);
        fb.fillArc(CX, CY, 106, 118, arcDeg(a - 2.2f), arcDeg(a + 2.2f), col);
    }

    fb.setTextDatum(middle_center);

    // Day of the week
    fb.setFont(&fonts::FreeSansBold12pt7b);
    fb.setTextColor(C(255, 215, 60));
    fb.drawString(DAY_NAMES[t.tm_wday], CX, CY - 58);

    // Big time, each character its own color
    int hour = t.tm_hour;
    if (!USE_24_HOUR)
    {
        hour %= 12;
        if (hour == 0) hour = 12;
    }
    char timeStr[6];
    snprintf(timeStr, sizeof(timeStr), USE_24_HOUR ? "%02d:%02d" : "%d:%02d", hour, t.tm_min);

    fb.setFont(&fonts::Font7);
    fb.setTextSize(1.35f);
    fb.setTextDatum(middle_left);
    int total = fb.textWidth(timeStr);
    int x = CX - total / 2;
    const uint16_t digitColors[] = {
        C(255, 110, 140), C(255, 170, 60), C(90, 215, 120), C(90, 185, 255), C(200, 125, 255)
    };
    bool colonOn = ms < 500;
    for (int i = 0; timeStr[i]; i++)
    {
        char ch[2] = { timeStr[i], 0 };
        if (timeStr[i] == ':')
            fb.setTextColor(colonOn ? WHITE : C(60, 60, 90));
        else
            fb.setTextColor(digitColors[i % 5]);
        fb.drawString(ch, x, CY);
        x += fb.textWidth(ch);
    }
    fb.setTextSize(1);
    fb.setTextDatum(middle_center);

    // AM/PM and date
    char line[24];
    if (USE_24_HOUR)
        snprintf(line, sizeof(line), "%s %d", MONTH_NAMES[t.tm_mon], t.tm_mday);
    else
        snprintf(line, sizeof(line), "%s  %s %d", t.tm_hour < 12 ? "AM" : "PM",
                 MONTH_NAMES[t.tm_mon], t.tm_mday);
    fb.setFont(&fonts::FreeSansBold9pt7b);
    fb.setTextColor(C(255, 140, 200));
    fb.drawString(line, CX, CY + 44);

    // Friendly greeting
    fb.setFont(&fonts::FreeSans9pt7b);
    fb.setTextColor(C(140, 220, 255));
    fb.drawString(greeting(t), CX, CY + 69);
}

// ============================================================
// Waiting-for-time screen
// ============================================================
const char* waitMsg = "";

void drawWaiting()
{
    uint32_t now = millis();
    fb.fillScreen(BLACK);
    // spinning rainbow dots
    for (int i = 0; i < 12; i++)
    {
        float a = i * 30.0f + now * 0.18f;
        fb.fillSmoothCircle(px(a, 95), py(a, 95), 6 + (i % 3 == 0 ? 2 : 0), hourColor[i]);
    }
    fb.setTextDatum(middle_center);
    fb.setFont(&fonts::FreeSansBold12pt7b);
    fb.setTextColor(WHITE);
    fb.drawString("Setting", CX, CY - 20);
    fb.drawString("the clock...", CX, CY + 8);
    fb.setFont(&fonts::FreeSans9pt7b);
    fb.setTextColor(C(255, 140, 200));
    fb.drawString(waitMsg, CX, CY + 45);
}

// ============================================================
// Screen rendering: draw the top half, push it, then the bottom.
// zx < 1 squashes the picture sideways for the flip animation.
// ============================================================

void drawBand(Face face, const struct tm& t, int ms, int band)
{
    CY = 120 - band * BAND;
    switch (face)
    {
        case FACE_ANALOG:  drawAnalog(t, ms);  break;
        case FACE_DIGITAL: drawDigital(t, ms); break;
        case FACE_WAITING: drawWaiting();      break;
    }
    CY = 120;
}

void renderScreen(Face face, const struct tm& t, int ms, float zx = 1.0f)
{
    bool squashed = zx < 0.999f;
    if (zx < 0.02f) zx = 0.02f;

    display.startWrite();
    for (int band = 0; band < 2; band++)
    {
        drawBand(face, t, ms, band);
        if (squashed)
            fb.pushRotateZoom(fb.getPivotX(), band * BAND + fb.getPivotY(), 0, zx, 1.0f);
        else
            fb.pushSprite(0, band * BAND);
    }

    if (squashed)
    {
        int half = (int)(W * zx / 2) + 1;
        display.fillRect(0, 0, CX - half, W, BLACK);
        display.fillRect(CX + half, 0, W - (CX + half), W, BLACK);
    }
    display.endWrite();
}

// Flip animation: squash the current picture to a sliver, then
// stretch the new one back out, like turning over a card.
void flipTo(bool digital, const struct tm& before, int beforeMs)
{
    const int STEPS = 8;
    Face from = digital ? FACE_ANALOG : FACE_DIGITAL;
    Face to   = digital ? FACE_DIGITAL : FACE_ANALOG;

    for (int i = 1; i <= STEPS; i++)
        renderScreen(from, before, beforeMs, cosf((float)i / STEPS * HALF_PI));

    for (int i = STEPS - 1; i >= 1; i--)
    {
        struct tm t; int ms;
        getNow(t, ms);
        renderScreen(to, t, ms, cosf((float)i / STEPS * HALF_PI));
    }
}

// ============================================================
// Screenshots over USB serial. Send 'a' (dial) or 'd' (digital)
// at 115200 baud; the board replies with
//   SHOT <w> <h>\n  then w*h RGB565 pixels (big-endian), then \nEND\n
// tools/screenshot.js turns that into a PNG.
// ============================================================
void sendScreenshot(Face face)
{
    struct tm t; int ms;
    getNow(t, ms);
    Serial.printf("\nSHOT %d %d\n", W, W);
    for (int band = 0; band < 2; band++)
    {
        drawBand(face, t, ms, band);
        // The sprite stores RGB565 byte-swapped (big-endian), as sent to the panel
        Serial.write((const uint8_t*)fb.getBuffer(), W * BAND * 2);
    }
    Serial.flush();
    Serial.print("\nEND\n");
}

void checkSerialCommands()
{
    while (Serial.available())
    {
        int c = Serial.read();
        if (c == 'a') sendScreenshot(FACE_ANALOG);
        else if (c == 'd') sendScreenshot(FACE_DIGITAL);
    }
}

// ============================================================
// WiFi / NTP
// ============================================================
void onWiFiEvent(WiFiEvent_t event, WiFiEventInfo_t info)
{
    if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP)
        Serial.printf("WiFi connected, IP %s\n", WiFi.localIP().toString().c_str());
    else if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED)
        Serial.printf("WiFi disconnected, reason %u\n", info.wifi_sta_disconnected.reason);
}

void startNetwork()
{
    WiFi.onEvent(onWiFiEvent);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(SECRET_WIFI_SSID, SECRET_WIFI_PASSWORD);
    WiFi.setTxPower(WIFI_POWER_8_5dBm);   // Super Mini antenna fix

    // SNTP keeps re-syncing in the background (about once an hour)
    configTzTime(TZ_INFO, "pool.ntp.org", "time.nist.gov", "time.google.com");
}

// ============================================================
// Setup / loop
// ============================================================
bool showingDigital = false;
bool haveShownClock = false;

void setup()
{
    Serial.begin(115200);
    delay(300);
    Serial.println("\n=== Rainbow Clock ===");

    initColors();

    display.init();
    display.setRotation(0);
    display.fillScreen(BLACK);

    // Allocate the frame buffer before WiFi takes its share of RAM
    fb.setColorDepth(16);
    if (!fb.createSprite(W, BAND))
        Serial.println("Frame buffer allocation failed!");
    Serial.printf("Free heap after frame buffer: %u\n", ESP.getFreeHeap());

    startNetwork();
}

void loop()
{
    if (!timeValid())
    {
        waitMsg = WiFi.status() == WL_CONNECTED ? "Asking the internet" : "Finding WiFi";
        struct tm t = {};
        renderScreen(FACE_WAITING, t, 0);
        delay(20);
        return;
    }

    checkSerialCommands();

    static struct tm lastT;
    static int lastMs = 0;

    struct tm t; int ms;
    getNow(t, ms);

    bool wantDigital = (t.tm_sec % 30) >= ANALOG_SECONDS;

    if (!haveShownClock)
    {
        Serial.printf("Time set: %02d:%02d:%02d\n", t.tm_hour, t.tm_min, t.tm_sec);
        haveShownClock = true;
        showingDigital = wantDigital;
    }
    else if (wantDigital != showingDigital)
    {
        showingDigital = wantDigital;
        flipTo(showingDigital, lastT, lastMs);
        getNow(t, ms);
    }

    renderScreen(showingDigital ? FACE_DIGITAL : FACE_ANALOG, t, ms);
    lastT = t;
    lastMs = ms;

    delay(10);
}
