#include <lvgl.h>

#include <TFT_eSPI.h>

// Install the "XPT2046_Touchscreen" library by Paul Stoffregen to use the Touchscreen - https://github.com/PaulStoffregen/XPT2046_Touchscreen
#include <XPT2046_Touchscreen.h>

// Install WireGuard library
#include <WireGuard-ESP32.h>
#include "esp_log.h"
#if ESP_IDF_VERSION_MAJOR >= 5
#include "lwip/ip.h"
#include "lwip/tcpip.h"
extern "C" {
#include "wireguardif.h"
#include "wireguard-platform.h"
}
#endif

// Inlcude WiFi and UDP librariers
#include "WiFi.h"
#include "WiFiUDP.h"
#include <ArduinoJson.h>
#include "coap.h"
#include "hn_content.h"
#include "backlight.h"

// Use LittleFS for config file
#include <SD.h>
#include <LittleFS.h>

/// D E F I N E S

// LittleFS is used to store configuration on-device (no SD card required).

// Touchscreen pins
#define XPT2046_IRQ 36   // T_IRQ
#define XPT2046_MOSI 32  // T_DIN
#define XPT2046_MISO 39  // T_OUT
#define XPT2046_CLK 25   // T_CLK
#define XPT2046_CS 33    // T_CS

#define SCREEN_WIDTH 240
#define SCREEN_HEIGHT 320

#define DRAW_BUF_SIZE (SCREEN_WIDTH * SCREEN_HEIGHT / 10 * (LV_COLOR_DEPTH / 8))

#define LCD_BACK_LIGHT_PIN 21

// use first channel of 16 channels (started from zero)
#define LEDC_CHANNEL_0     0

// use 12 bit precission for LEDC timer
#define LEDC_TIMER_12_BIT  12

// use 5000 Hz as a LEDC base frequency
#define LEDC_BASE_FREQ     5000

// analog pin for the light dependent resistor
#define LDR_PIN            34

// UDP and sensor settings
#define UDP_BUFFER_SIZE 1024
#define SENSOR_READ_DELAY 20

// device state tracking

#define STATE_INIT 0
#define STATE_CONFIG_LOADED 5
#define STATE_WIFI_BEGIN 10
#define STATE_WIFI_CONNECTED 15
#define STATE_TIME_CONFIG 20
#define STATE_TIME_CONFIGURED 25
#define STATE_WIREGUARD_BEGIN 30
#define STATE_WIREGUARD_CONNECTED 35
#define STATE_UDP_BEGIN 40
#define STATE_UDP_CONNECTED 45
#define STATE_READY 50
#define STATE_ERROR -1

/// S T A T I C S

String ssid = "********";
String psk = "********";

// wireguard
String wg_private_key = "*******************************************=";
IPAddress wg_local_vpn_ip(10, 0, 0, 2);
int local_vpn_port = 10101;

String wg_peer_public_key = "*******************************************=";
String wg_peer_endpoint = "endpoint.example.tld";
int wg_peer_port = 1234;
 
IPAddress remote_vpn_ip(10, 10, 10, 10);
int remote_vpn_port = 1010;

bool wg_connected = false;

String public_ntp_server = "pool.ntp.org";
String wg_ntp_server = "10.10.10.10";

unsigned long last_ntp_sync = millis();
unsigned long ntp_sync_interval = 15 * 60 * 1000; // 15 minutes

// Touchscreen coordinates: (x, y) and pressure (z)
int x, y, z;

uint32_t draw_buf[DRAW_BUF_SIZE / 4];

unsigned long last_send = millis();
unsigned long last_tick = millis();

uint8_t buffer[UDP_BUFFER_SIZE];
String error_msg;

struct ItemSummary {
  uint32_t id;
  uint64_t time;
};
constexpr size_t QUEUE_SIZE = 40;
ItemSummary item_queue[QUEUE_SIZE];
size_t queue_head = 0;
size_t queue_count = 0;
char prefetched_content[UDP_BUFFER_SIZE];
bool content_prefetched = false;
uint32_t metadata_cursor = 0;
uint64_t displayed_time = 0;
unsigned long displayed_at = 0;
bool has_displayed = false;
bool more_metadata = false;
bool metadata_started = false;
unsigned long last_metadata = 0;
unsigned long retry_after = 0;
bool retry_wait = false;
constexpr unsigned long POLL_INTERVAL_MS = 10000;
constexpr unsigned long KEEPALIVE_INTERVAL_MS = 15000;

enum RequestKind { REQUEST_NONE, REQUEST_METADATA, REQUEST_CONTENT };
void begin_request(RequestKind kind);
RequestKind pending_request = REQUEST_NONE;
uint8_t request_bytes[128];
size_t request_length = 0;
uint16_t message_id = 0;
uint16_t next_message_id = 0;
uint32_t request_token = 0;
unsigned long request_sent = 0;
unsigned long retry_interval = 0;
uint8_t retransmits = 0;
bool request_acknowledged = false;
uint16_t keepalive_id = 0;

unsigned long last_brightness_update = millis();
bool backlight_initialized = false;
backlight::ReadingAverage ldr_average;

LV_IMG_DECLARE(y18); // Declare the image file

SPIClass touchscreenSPI = SPIClass(VSPI);
XPT2046_Touchscreen touchscreen(XPT2046_CS, XPT2046_IRQ);

#if ESP_IDF_VERSION_MAJOR >= 5
static netif wg_netif = {};
static bool wg_initialized = false;
static uint8_t wg_peer_index = WIREGUARDIF_INVALID_INDEX;
#else
WireGuard wg;
#endif
WiFiUDP Udp;

int state = STATE_INIT;

// L V G L

// thermo
static lv_obj_t * subject_label = NULL;
static lv_obj_t * text_label = NULL;
static lv_obj_t * time_label = NULL;
static lv_obj_t * qr_overlay = NULL;
static const char repository_url[] = "https://github.com/mlhpdx/hacker-news-cyd";

/// M E T H O D S

void ledcAnalogWrite(uint32_t value, uint32_t valueMax = 255) {
  uint32_t duty = (4095 / valueMax) * min(value, valueMax);
#if ESP_IDF_VERSION_MAJOR >= 5
  ledcWrite(LCD_BACK_LIGHT_PIN, duty);
#else
  ledcWrite(LEDC_CHANNEL_0, duty);
#endif
}

static void clock_cb(lv_timer_t * timer)
{
    LV_UNUSED(timer);

    if (state < STATE_READY) 
      return;

    struct tm timeinfo;
    if(!getLocalTime(&timeinfo)){
      Serial.println("Failed to obtain time in clock_cb");
      return;
    }
    char time_str[9];
    strftime(time_str, sizeof(time_str), "%H:%M:%S", &timeinfo);
    lv_label_set_text(time_label, time_str);
}

void touchscreen_read(lv_indev_t * indev, lv_indev_data_t * data) {
  // Checks if Touchscreen was touched, and prints X, Y and Pressure (Z)
  if(touchscreen.tirqTouched() && touchscreen.touched()) {
    // Get Touchscreen points
    TS_Point p = touchscreen.getPoint();
    // Calibrate Touchscreen points with map function to the correct width and height
    x = map(p.x, 200, 3700, 1, SCREEN_WIDTH);
    y = map(p.y, 240, 3800, 1, SCREEN_HEIGHT);
    z = p.z;

    data->state = LV_INDEV_STATE_PRESSED;

    // Set the coordinates
    data->point.x = x;
    data->point.y = y;
  }
  else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

static void show_repository_qr(lv_event_t * event) {
  LV_UNUSED(event);
  lv_obj_move_foreground(qr_overlay);
  lv_obj_set_hidden(qr_overlay, false);
}

static void hide_repository_qr(lv_event_t * event) {
  LV_UNUSED(event);
  lv_obj_set_hidden(qr_overlay, true);
}

static void add_qr_icon_block(lv_obj_t * parent, int32_t x, int32_t y,
                              int32_t width, int32_t height,
                              lv_color_t color) {
  lv_obj_t * block = lv_obj_create(parent);
  lv_obj_set_size(block, width, height);
  lv_obj_set_pos(block, x, y);
  lv_obj_set_style_bg_color(block, color, 0);
  lv_obj_set_style_bg_opa(block, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(block, 0, 0);
  lv_obj_set_style_radius(block, 0, 0);
  lv_obj_set_style_pad_all(block, 0, 0);
  lv_obj_set_scrollable(block, false);
  lv_obj_set_clickable(block, true);
  lv_obj_set_event_bubble(block, true);
}

static void add_qr_icon_finder(lv_obj_t * parent, int32_t x, int32_t y) {
  add_qr_icon_block(parent, x, y, 4, 4, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(parent, x + 1, y + 1, 2, 2, lv_color_hex(0xFF6600));
}

void lv_create_main_gui(void) {
  lv_obj_t * header = lv_obj_create(lv_screen_active());

  /* 2. Set size (full width of 320x240 display, height e.g. 40px) */
  lv_obj_set_size(header, 320, 32);
  lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 0);

  /* 3. Style: Color and remove borders/rounding */
  lv_obj_set_style_bg_color(header, lv_color_hex(0xFF6600), 0);
  lv_obj_set_style_bg_opa(header, LV_OPA_COVER, 0); // Make it solid
  lv_obj_set_style_radius(header, 0, 0);           // Square corners
  lv_obj_set_style_border_width(header, 0, 0);     // Remove default border

  /* 4. Layering: Send to the very back of the current screen */
  lv_obj_move_background(header);

  lv_obj_t * icon_img = lv_image_create(lv_screen_active());
  lv_image_set_src(icon_img, &y18);
  lv_obj_align(icon_img, LV_ALIGN_TOP_RIGHT, -6, 6);  // 6px from right edge, 6px from top
  lv_obj_set_style_border_width(icon_img, 1, 0);     // add white border
  lv_obj_set_style_border_color(icon_img, lv_color_hex(0xFFFFFF), 0);

  lv_obj_t * qr_icon = lv_obj_create(lv_screen_active());
  lv_obj_set_size(qr_icon, 18, 18);
  lv_obj_align(qr_icon, LV_ALIGN_TOP_RIGHT, -30, 6);
  lv_obj_set_style_bg_opa(qr_icon, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(qr_icon, 0, 0);
  lv_obj_set_style_pad_all(qr_icon, 0, 0);
  lv_obj_set_scrollable(qr_icon, false);
  lv_obj_set_clickable(qr_icon, true);
  lv_obj_add_event_cb(qr_icon, show_repository_qr, LV_EVENT_CLICKED, NULL);
  add_qr_icon_block(qr_icon, 1, 1, 6, 1, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(qr_icon, 1, 1, 1, 6, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(qr_icon, 11, 1, 6, 1, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(qr_icon, 16, 1, 1, 6, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(qr_icon, 1, 11, 1, 6, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(qr_icon, 1, 16, 6, 1, lv_color_hex(0xFFFFFF));
  add_qr_icon_finder(qr_icon, 3, 4);
  add_qr_icon_finder(qr_icon, 10, 4);
  add_qr_icon_finder(qr_icon, 3, 10);
  add_qr_icon_block(qr_icon, 10, 11, 1, 1, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(qr_icon, 13, 11, 1, 2, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(qr_icon, 11, 14, 2, 1, lv_color_hex(0xFFFFFF));
  add_qr_icon_block(qr_icon, 14, 14, 1, 2, lv_color_hex(0xFFFFFF));

  subject_label = lv_label_create(lv_screen_active());
  lv_obj_set_style_text_color(subject_label, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(subject_label, &lv_font_montserrat_16, 0);  // if available
  lv_label_set_long_mode(subject_label, LV_LABEL_LONG_WRAP);    // Breaks the long lines
  lv_label_set_text(subject_label, "Hacker News Comments");
  lv_obj_set_style_text_align(subject_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(subject_label, LV_ALIGN_TOP_LEFT, 6, 6);

  lv_obj_t * header_touch = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(header_touch);
  lv_obj_set_size(header_touch, 320, 32);
  lv_obj_align(header_touch, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_scrollable(header_touch, false);
  lv_obj_set_clickable(header_touch, true);
  lv_obj_add_event_cb(header_touch, show_repository_qr, LV_EVENT_CLICKED, NULL);

  // Create a scrollable container for the text
  lv_obj_t * text_container = lv_obj_create(lv_screen_active());
  lv_obj_set_size(text_container, SCREEN_HEIGHT - 12, SCREEN_WIDTH - 66);
  lv_obj_align(text_container, LV_ALIGN_TOP_LEFT, 6, 36);
  lv_obj_set_style_border_width(text_container, 0, 0);  // Remove border
  lv_obj_set_style_pad_all(text_container, 0, 0);  // Remove padding
  lv_obj_set_style_bg_opa(text_container, LV_OPA_TRANSP, 0);  // Transparent background
  lv_obj_set_scrollbar_mode(text_container, LV_SCROLLBAR_MODE_AUTO);  // Show scrollbar when needed

  text_label = lv_label_create(text_container);
  lv_label_set_long_mode(text_label, LV_LABEL_LONG_WRAP);    // Breaks the long lines
  lv_label_set_text(text_label, "...");
  lv_obj_set_style_text_align(text_label, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_style_bg_opa(text_label, LV_OPA_TRANSP, 0);  // Transparent background
  lv_obj_set_width(text_label, lv_pct(100));  // Fill container width

  time_label = lv_label_create(lv_screen_active());
  lv_label_set_long_mode(time_label, LV_LABEL_LONG_WRAP);    // Breaks the long lines
  lv_label_set_text(time_label, "--:--:--");
  lv_obj_set_style_text_align(time_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(time_label, LV_ALIGN_BOTTOM_LEFT, 6, -6);
  lv_obj_set_style_text_color(time_label, lv_color_hex(0x777777), 0);

  qr_overlay = lv_obj_create(lv_screen_active());
  lv_obj_set_size(qr_overlay, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(qr_overlay, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(qr_overlay, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(qr_overlay, 0, 0);
  lv_obj_set_style_radius(qr_overlay, 0, 0);
  lv_obj_set_style_pad_all(qr_overlay, 0, 0);
  lv_obj_set_scrollable(qr_overlay, false);
  lv_obj_set_clickable(qr_overlay, true);
  lv_obj_add_event_cb(qr_overlay, hide_repository_qr, LV_EVENT_CLICKED, NULL);
  lv_obj_set_hidden(qr_overlay, true);

  lv_obj_t * qr_title = lv_label_create(qr_overlay);
  lv_label_set_text(qr_title, "Scan to visit GitHub");
  lv_obj_set_style_text_color(qr_title, lv_color_hex(0x000000), 0);
  lv_obj_align(qr_title, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_set_clickable(qr_title, true);
  lv_obj_set_event_bubble(qr_title, true);

  lv_obj_t * qr_code = lv_qrcode_create(qr_overlay);
  lv_qrcode_set_size(qr_code, 184);
  lv_qrcode_set_dark_color(qr_code, lv_color_hex(0x000000));
  lv_qrcode_set_light_color(qr_code, lv_color_hex(0xFFFFFF));
  lv_qrcode_set_quiet_zone(qr_code, true);
  if (lv_qrcode_update(qr_code, repository_url, sizeof(repository_url) - 1) != LV_RESULT_OK) {
    Serial.println("Failed to generate repository QR code.");
  }
  lv_obj_align(qr_code, LV_ALIGN_CENTER, 0, -2);
  lv_obj_set_clickable(qr_code, true);
  lv_obj_set_event_bubble(qr_code, true);

  lv_obj_t * qr_hint = lv_label_create(qr_overlay);
  lv_label_set_text(qr_hint, "Tap anywhere to return");
  lv_obj_set_style_text_color(qr_hint, lv_color_hex(0x000000), 0);
  lv_obj_align(qr_hint, LV_ALIGN_BOTTOM_MID, 0, -5);
  lv_obj_set_clickable(qr_hint, true);
  lv_obj_set_event_bubble(qr_hint, true);

  lv_timer_t * timer = lv_timer_create(clock_cb, 333, NULL);
  lv_timer_ready(timer);
}

void read_config() {
  if (!LittleFS.begin()) {
  Serial.println(error_msg = "LittleFS initialization failed!");
    state = STATE_ERROR;
    return;
  }

  // Open config file
  File configFile = LittleFS.open("/config.txt");
  if (!configFile) {
    Serial.println(error_msg = "Failed to open file /config.txt.");
    state = STATE_ERROR;
    return;
  }

  String line, key, value;
  while (configFile.available()) {
    line = configFile.readStringUntil('\n');
    line.trim();
    if (line.startsWith("#") || line.length() == 0) continue; // comments, empty lines
    int colonIndex = line.indexOf(':');
    if (colonIndex != -1) {
      key = line.substring(0, colonIndex);
      key.trim();
      
      value = line.substring(colonIndex + 1);
      value.trim();

      Serial.println("CONFIG: Found key " + key);
      if (key == "ssid_name") {
          ssid = value;
      } else if (key == "ssid_psk") {
          psk = value;
      } else if (key == "wg_private_key") {
        wg_private_key = value;
      } else if (key == "wg_peer_public_key") {
        wg_peer_public_key = value;
      } else if (key == "wg_peer_endpoint") {
        wg_peer_endpoint = value;
      } else if (key == "wg_peer_port") {
        wg_peer_port = value.toInt();
      } else Serial.println("Skipping bad config key: " + key);
    } else Serial.println("Skiping bad config line: " + line);
  }
  configFile.close();
  LittleFS.end();
  Serial.println("Config loaded, LittleFS ended.");
}

void start_wifi() {
  WiFi.mode(WIFI_STA);
  delay(200);
  if (WiFi.status() != WL_CONNECTED) {
    lv_label_set_text_fmt(subject_label, "Connecting to %s...", ssid.c_str());
    WiFi.begin(ssid, psk);
  }
  state = STATE_WIFI_BEGIN;
}

void wifi_connected() {
  Serial.println("WiFi connected");
  Serial.print("IP address: ");
  Serial.println(WiFi.localIP());
  
  // Set the text label to show the connected WiFi SSID
  lv_label_set_text_fmt(subject_label, "Connected to %s.", ssid.c_str());
  
  // Set the state to indicate WiFi is connected
  state = STATE_WIFI_CONNECTED;
}

void synchronize_time() {
  if (wg_connected) {
    configTime(0, 0, wg_ntp_server.c_str());
  } else {
    configTime(0, 0, public_ntp_server.c_str());
  }
  setenv("TZ","PST8PDT,M3.2.0,M11.1.0",1);
  tzset();

  struct tm timeinfo;
  if(!getLocalTime(&timeinfo)){
    Serial.println("Failed to obtain time in clock_cb");
  }
  last_ntp_sync = millis();
}

void configure_time() {
  synchronize_time();

  lv_label_set_text(subject_label, "Time synchronized.");

  state = STATE_TIME_CONFIGURED;
}

void start_wireguard() {
#if ESP_IDF_VERSION_MAJOR >= 5
  if (wg_initialized) {
    state = STATE_WIREGUARD_BEGIN;
    return;
  }
  IPAddress endpoint_ip;
  if (!WiFi.hostByName(wg_peer_endpoint.c_str(), endpoint_ip)) {
    Serial.println(error_msg = "Failed to resolve WireGuard endpoint.");
    state = STATE_ERROR;
    return;
  }
  wireguardif_init_data init = {wg_private_key.c_str(), static_cast<u16_t>(wg_peer_port), nullptr};
  wireguardif_peer peer;
  wireguardif_peer_init(&peer);
  peer.public_key = wg_peer_public_key.c_str();
  peer.endpoint_ip = IPADDR4_INIT(static_cast<uint32_t>(endpoint_ip));
  peer.endport_port = wg_peer_port;
  ip4_addr_t ip;
  ip4_addr_t mask;
  ip4_addr_t gateway;
  ip4_addr_set_u32(&ip, static_cast<uint32_t>(wg_local_vpn_ip));
  IP4_ADDR(&mask, 255, 255, 255, 255);
  IP4_ADDR(&gateway, 0, 0, 0, 0);
  uint8_t peer_index = WIREGUARDIF_INVALID_INDEX;

  // The fork's Arduino wrapper calls lwIP raw APIs without the required core lock.
  LOCK_TCPIP_CORE();
  netif *iface = netif_add(&wg_netif, &ip, &mask, &gateway, &init, wireguardif_init, ip_input);
  bool started = false;
  if (iface) {
    netif_set_up(iface);
    wireguard_platform_init();
    err_t result = wireguardif_add_peer(iface, &peer, &peer_index);
    if (result == ERR_OK) {
      result = wireguardif_connect(iface, peer_index);
    }
    if (result == ERR_OK) {
      netif_set_default(iface);
      started = true;
      wg_initialized = true;
      wg_peer_index = peer_index;
    } else {
      if (peer_index != WIREGUARDIF_INVALID_INDEX) {
        wireguardif_remove_peer(iface, peer_index);
      }
      wireguardif_shutdown(iface);
      netif_remove(iface);
    }
  }
  UNLOCK_TCPIP_CORE();
#else
  bool started = wg.begin(
    wg_local_vpn_ip,     // IP address of the local VPN interface
    wg_private_key.c_str(),        // Private key of the local interface
    wg_peer_endpoint.c_str(),   // Address of the endpoint peer.
    wg_peer_public_key.c_str(), // Public key of the endpoint peer.
    wg_peer_port);
#endif
  if (started) {
    Serial.println("WireGuard setup began.");
    state = STATE_WIREGUARD_BEGIN;
  } else {
    Serial.println(error_msg = "WireGuard failed to begin.");
    state = STATE_ERROR;
  }
}

void wireguard_connected() {
  lv_label_set_text_fmt(subject_label, "WireGuard on %s.", ssid.c_str());
  wg_connected = true;
  state = STATE_WIREGUARD_CONNECTED;
}

void start_udp() {
  while (Udp.begin(local_vpn_port) != 1) {
#if ESP_IDF_VERSION_MAJOR >= 5
    if (!wg_initialized) {
#else
    if (!wg.is_initialized()) {
#endif
      Serial.println(error_msg = "WireGuard disconnected, cannot start UDP.");
      state = STATE_ERROR;
    } else if (Udp.getWriteError() != 0) {
      Serial.print(error_msg = "UDP failed to start (write error).");
      Serial.println(Udp.getWriteError());
    } else {
      Serial.println(error_msg = "UDP failed to start.");
    }
    delay(2000);
    state = STATE_ERROR;
  }

  Serial.print("UDP started on port ");
  Serial.println(local_vpn_port);
  
  // Set the state to indicate UDP is ready
  state = STATE_UDP_BEGIN;
}

void ready() {
  lv_label_set_text(subject_label, "Hacker News");
  next_message_id = uint16_t(esp_random());
  request_token = esp_random();
  pending_request = REQUEST_NONE;
  retry_wait = false;
  state = STATE_READY;
}

bool send_packet(const uint8_t* bytes, size_t length) {
  if (Udp.beginPacket(remote_vpn_ip, remote_vpn_port) != 1 ||
      Udp.write(bytes, length) != length || Udp.endPacket() != 1) {
    Serial.printf("UDP send failed: %d\n", Udp.getWriteError());
    Udp.stop();
    wg_connected = false;
    pending_request = REQUEST_NONE;
    state = STATE_TIME_CONFIGURED;
    return false;
  }
  last_send = millis();
  return true;
}

void defer_request() {
  pending_request = REQUEST_NONE;
  retry_after = millis();
  retry_wait = true;
}

bool accept_metadata(const uint8_t* payload, size_t length) {
  JsonDocument document;
  auto error = deserializeJson(document, payload, length);
  if (error) {
    Serial.printf("Invalid metadata JSON: %s\n", error.c_str());
    return false;
  }
  if (!document["items"].is<JsonArray>() || !document["next"].is<uint32_t>() ||
      !document["more"].is<bool>()) return false;
  JsonArray items = document["items"].as<JsonArray>();
  uint32_t next = document["next"].as<uint32_t>();
  if (items.size() > 20 || items.size() > QUEUE_SIZE - queue_count || next < metadata_cursor ||
      (metadata_cursor != 0 && next - metadata_cursor > 20)) return false;
  uint32_t previous = metadata_cursor;
  for (JsonObject item : items) {
    if (!item["id"].is<uint32_t>() || !item["time"].is<uint64_t>()) return false;
    uint32_t id = item["id"].as<uint32_t>();
    if (id <= previous || id > next || item["time"].as<uint64_t>() == 0) return false;
    previous = id;
  }
  if (items.size() > 0 && previous == metadata_cursor) return false;
  for (JsonObject item : items) {
    item_queue[(queue_head + queue_count++) % QUEUE_SIZE] =
      {item["id"].as<uint32_t>(), item["time"].as<uint64_t>()};
  }
  more_metadata = document["more"].as<bool>() && next > metadata_cursor;
  metadata_cursor = next;
  metadata_started = true;
  last_metadata = millis();
  return true;
}

void display_prefetched_content() {
  lv_label_set_text(text_label, prefetched_content);
  displayed_time = item_queue[queue_head].time;
  displayed_at = millis();
  has_displayed = true;
  queue_head = (queue_head + 1) % QUEUE_SIZE;
  --queue_count;
  content_prefetched = false;
}

void skip_unavailable_item() {
  if (has_displayed && item_queue[queue_head].time > displayed_time)
    displayed_time = item_queue[queue_head].time;
  queue_head = (queue_head + 1) % QUEUE_SIZE;
  --queue_count;
}

void receive_udp() {
  int size;
  while ((size = Udp.parsePacket()) > 0) {
    if (Udp.remoteIP() != remote_vpn_ip || Udp.remotePort() != remote_vpn_port || size >= UDP_BUFFER_SIZE) {
      Serial.println("Discarding unexpected or oversized UDP packet.");
      while (Udp.available()) Udp.read();
      continue;
    }
    int length = Udp.read(buffer, size);
    coap::Message message;
    if (length != size || !coap::decode(buffer, length, message)) {
      Serial.println("Discarding malformed CoAP response.");
      continue;
    }
    if (message.type == 3 && message.code == 0 && message.id == keepalive_id) continue;
    if (pending_request == REQUEST_NONE) continue;
    if (message.type == 2 && message.code == 0 && message.id == message_id) {
      request_acknowledged = true;
      request_sent = millis();
      continue;
    }
    if (message.type == 3 && message.id == message_id) {
      Serial.println("CoAP request reset by server.");
      defer_request();
      continue;
    }
    uint8_t token[4];
    for (int i = 0; i < 4; ++i) token[i] = request_token >> (24 - 8 * i);
    if (message.tokenLength != 4 || memcmp(message.token, token, 4) != 0 ||
        (message.type == 2 && message.id != message_id) || message.type == 3) continue;
    if (message.type == 0) {
      uint8_t ack[] = {0x60, 0, uint8_t(message.id >> 8), uint8_t(message.id)};
      if (!send_packet(ack, sizeof(ack))) return;
    }
    if (message.code != 69) {
      Serial.printf("CoAP error: %u.%02u\n", message.code >> 5, message.code & 31);
      defer_request();
      continue;
    }
    bool accepted = false;
    if (pending_request == REQUEST_METADATA && message.contentFormat == 50) {
      accepted = accept_metadata(message.payload, message.payloadLength);
    } else if (pending_request == REQUEST_CONTENT && message.contentFormat == 0 &&
               message.payloadLength > 0 && queue_count > 0 &&
               !memchr(message.payload, 0, message.payloadLength)) {
      if (hn::isUnavailableContent(message.payload, message.payloadLength)) {
        Serial.printf("Skipping unavailable HN item %lu.\n",
                      (unsigned long)item_queue[queue_head].id);
        skip_unavailable_item();
      } else {
        memmove(prefetched_content, message.payload, message.payloadLength);
        prefetched_content[message.payloadLength] = 0;
        content_prefetched = true;
      }
      accepted = true;
    }
    if (accepted) pending_request = REQUEST_NONE;
    else {
      Serial.println("CoAP response has invalid content; retaining cursor and queue.");
      defer_request();
    }
  }
}

void begin_request(RequestKind kind) {
  char argument[16];
  char query[32];
  message_id = ++next_message_id;
  ++request_token;
  if (kind == REQUEST_METADATA) {
    snprintf(query, sizeof(query), "since=%lu", (unsigned long)metadata_cursor);
    request_length = coap::get(request_bytes, sizeof(request_bytes), message_id, request_token,
                               "items", nullptr, query, 50);
  } else {
    Serial.printf("Playback: queued=%u, delayMs=%lu\n", unsigned(queue_count),
                  (unsigned long)(has_displayed
                    ? coap::displayDelay(displayed_time, item_queue[queue_head].time, queue_count) : 0));
    snprintf(argument, sizeof(argument), "%lu", (unsigned long)item_queue[queue_head].id);
    request_length = coap::get(request_bytes, sizeof(request_bytes), message_id, request_token,
                               "items", argument, nullptr, 0);
  }
  if (request_length == 0) {
    Serial.println("Failed to encode CoAP GET.");
    defer_request();
    return;
  }
  pending_request = kind;
  retransmits = 0;
  request_acknowledged = false;
  retry_interval = 2000 + esp_random() % 1001;
  request_sent = millis();
  send_packet(request_bytes, request_length);
}

void service_coap() {
  unsigned long now = millis();
  if (now - last_send >= KEEPALIVE_INTERVAL_MS) {
    // Empty CON is a CoAP ping; the server's RST does not fetch any HN data.
    keepalive_id = ++next_message_id;
    uint8_t ping[] = {0x40, 0, uint8_t(keepalive_id >> 8), uint8_t(keepalive_id)};
    if (!send_packet(ping, sizeof(ping))) return;
  }
  if (content_prefetched && queue_count > 0 && (!has_displayed ||
      now - displayed_at >= coap::displayDelay(displayed_time, item_queue[queue_head].time, queue_count))) {
    display_prefetched_content();
  }
  if (pending_request != REQUEST_NONE) {
    unsigned long timeout = request_acknowledged ? 30000 : retry_interval;
    if (now - request_sent >= timeout) {
      if (request_acknowledged || retransmits == 4) {
        Serial.println("CoAP request timed out; retaining cursor and queue.");
        defer_request();
      } else {
        ++retransmits;
        request_sent = now;
        retry_interval *= 2;
        send_packet(request_bytes, request_length);
      }
    }
    return;
  }
  if (retry_wait) {
    if (now - retry_after < POLL_INTERVAL_MS) return;
    retry_wait = false;
  }
  if (queue_count > 0 && !content_prefetched) {
    begin_request(REQUEST_CONTENT);
  } else if (QUEUE_SIZE - queue_count >= 20 &&
             (!metadata_started || more_metadata || now - last_metadata >= POLL_INTERVAL_MS)) {
    begin_request(REQUEST_METADATA);
  }
}

void adjust_brightness() {
  if (millis() - last_brightness_update < SENSOR_READ_DELAY) {
    return;
  }

  // read LDR and adjust the backlight
  int raw_ldr = analogRead(LDR_PIN);
  uint32_t smooth_ldr = ldr_average.update(raw_ldr);
  uint32_t brightness = backlight::dutyForReading(smooth_ldr);
  ledcAnalogWrite(brightness, 4095);

  static unsigned long last_brightness_log = 0;
  if (millis() - last_brightness_log >= 2000) {
#if ESP_IDF_VERSION_MAJOR >= 5
    uint32_t duty = ledcRead(LCD_BACK_LIGHT_PIN);
#else
    uint32_t duty = ledcRead(LEDC_CHANNEL_0);
#endif
    Serial.printf("Backlight: raw=%d, averaged=%lu, requested=%lu, duty=%lu\n",
                  raw_ldr, (unsigned long)smooth_ldr, (unsigned long)brightness, (unsigned long)duty);
    last_brightness_log = millis();
  }

  last_brightness_update = millis();
}

void setup() {
  Serial.begin(115200);
  while (!Serial) delay(100);
  Serial.setDebugOutput(true);

  Serial.println("Loading config...)");
  read_config();

  String LVGL_Arduino = String("LVGL Library Version: ") + lv_version_major() + "." + lv_version_minor() + "." + lv_version_patch();
  Serial.println(LVGL_Arduino);
  
  // Start LVGL
  lv_init();

  // // Register print function for debugging
  // lv_log_register_print_cb(log_print);

  // Start the SPI for the touchscreen and init the touchscreen
  touchscreenSPI.begin(XPT2046_CLK, XPT2046_MISO, XPT2046_MOSI, XPT2046_CS);
  touchscreen.begin(touchscreenSPI);
  
  // Set the Touchscreen rotation in landscape mode
  // Note: in some displays, the touchscreen might be upside down, so you might need to set the rotation to 0: touchscreen.setRotation(0);
  touchscreen.setRotation(2);

  // Create a display object
  lv_display_t * disp;
  // Initialize the TFT display using the TFT_eSPI library
  disp = lv_tft_espi_create(SCREEN_WIDTH, SCREEN_HEIGHT, draw_buf, sizeof(draw_buf));
  lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_90);
    
  // Initialize an LVGL input device object (Touchscreen)
  lv_indev_t * indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  // Set the callback function to read Touchscreen input
  lv_indev_set_read_cb(indev, touchscreen_read);

  // Function to draw the GUI (text, buttons and sliders)
  lv_create_main_gui();

  // Setting up the LEDC and configuring the Back light pin
  // NOTE: this needs to be done after tft.init()
#if ESP_IDF_VERSION_MAJOR >= 5
  if (!ledcAttach(LCD_BACK_LIGHT_PIN, LEDC_BASE_FREQ, LEDC_TIMER_12_BIT)) {
    Serial.println(error_msg = "Failed to configure display backlight.");
    state = STATE_ERROR;
    return;
  }
#else
  ledcSetup(LEDC_CHANNEL_0, LEDC_BASE_FREQ, LEDC_TIMER_12_BIT);
  ledcAttachPin(LCD_BACK_LIGHT_PIN, LEDC_CHANNEL_0);
#endif
  ledcAnalogWrite(2048, 4095); // On half brightness

  analogReadResolution(12);
  analogSetPinAttenuation(LDR_PIN, ADC_0db);
  pinMode(LDR_PIN, INPUT);
  backlight_initialized = true;

  Serial.println("Setup done");
}

void loop() {
  if (backlight_initialized) adjust_brightness();
  lv_task_handler();  // let the GUI do its work
  lv_tick_inc(millis() - last_tick); // tell LVGL how much time has passed
  last_tick = millis();

  switch (state) {
    case STATE_INIT: 
      Serial.println("State: STATE_INIT (starting WiFi)");
      start_wifi();
      break;

    case STATE_WIFI_BEGIN:
      Serial.println("State: WIFI_BEGIN");
      if (!WiFi.isConnected()) {
        delay(200);
        break; // wait until WiFi is connected
      }
      wifi_connected();
      break;

    case STATE_WIFI_CONNECTED:
      Serial.println("State: WIFI_CONNECTED");
      state = STATE_TIME_CONFIG;
      break;

    case STATE_TIME_CONFIG:
      Serial.println("State: STATE_TIME_CONFIG");
      configure_time();
      break;

    case STATE_TIME_CONFIGURED:
      Serial.println("State: STATE_TIME_CONFIGURED");
      start_wireguard();
      break;

    case STATE_WIREGUARD_BEGIN: {
      Serial.println("State: WIREGUARD_BEGIN");
#if ESP_IDF_VERSION_MAJOR >= 5
      if (!wg_initialized) break;
      LOCK_TCPIP_CORE();
      bool peer_up = wireguardif_peer_is_up(&wg_netif, wg_peer_index, nullptr, nullptr) == ERR_OK;
      UNLOCK_TCPIP_CORE();
      if (!peer_up) {
        delay(200);
        break;
      }
#else
      if (!wg.is_initialized()) break;
#endif
      wireguard_connected();
      break;
    }

    case STATE_WIREGUARD_CONNECTED:
      Serial.println("State: WIREGUARD_CONNECTED");
      start_udp();
      break;

    case STATE_UDP_BEGIN:
      Serial.println("State: UDP_BEGIN");
      state = STATE_UDP_CONNECTED;
      break;

    case STATE_UDP_CONNECTED:
      Serial.println("State: UDP_CONNECTED");
      ready();
      break;

    case STATE_READY:
      receive_udp();
      if (state != STATE_READY) break;
      service_coap();
      if (millis() - last_ntp_sync > ntp_sync_interval) {
        synchronize_time();
      }
      break;

    case STATE_ERROR:
      lv_label_set_text(subject_label, error_msg.c_str());
      delay(200);
      break;

    default:
      Serial.println("Unknown state!");
      delay(1000);
      break;
  }

  delay(20); // give some time to the system
}