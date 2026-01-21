/*  Install the "lvgl" library version 9.2 by kisvegabor to interface with the TFT Display - https://lvgl.io/
    *** IMPORTANT: lv_conf.h available on the internet will probably NOT work with the examples available at Random Nerd Tutorials ***
    *** YOU MUST USE THE lv_conf.h FILE PROVIDED IN THE LINK BELOW IN ORDER TO USE THE EXAMPLES FROM RANDOM NERD TUTORIALS ***
    FULL INSTRUCTIONS AVAILABLE ON HOW CONFIGURE THE LIBRARY: https://RandomNerdTutorials.com/cyd-lvgl/ or https://RandomNerdTutorials.com/esp32-tft-lvgl/   */
#include <lvgl.h>

/*  Install the "TFT_eSPI" library by Bodmer to interface with the TFT Display - https://github.com/Bodmer/TFT_eSPI
    *** IMPORTANT: User_Setup.h available on the internet will probably NOT work with the examples available at Random Nerd Tutorials ***
    *** YOU MUST USE THE User_Setup.h FILE PROVIDED IN THE LINK BELOW IN ORDER TO USE THE EXAMPLES FROM RANDOM NERD TUTORIALS ***
    FULL INSTRUCTIONS AVAILABLE ON HOW CONFIGURE THE LIBRARY: https://RandomNerdTutorials.com/cyd-lvgl/ or https://RandomNerdTutorials.com/esp32-tft-lvgl/   */
#include <TFT_eSPI.h>

// Install the "XPT2046_Touchscreen" library by Paul Stoffregen to use the Touchscreen - https://github.com/PaulStoffregen/XPT2046_Touchscreen
#include <XPT2046_Touchscreen.h>

// Install WireGuard library
#include <WireGuard-ESP32.h>
#include "esp_log.h"

// Inlcude WiFi and UDP librariers
#include "WiFi.h"
#include "WiFiUDP.h"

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

#define LDR_VALUE_COUNT 3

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
#define MAX_SEND_DELAY_MS 4294967295UL  // about 50 days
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

bool send_data = true;
unsigned long send_interval = 10000;
unsigned long last_send = millis();
unsigned long last_tick = millis();

char buffer[1024];
String error_msg;

unsigned long last_receive = millis();
uint32_t last_item_id = 0;
#define RESET_AFTER_NO_UDP_MS 30000UL  // 30 seconds

unsigned long last_brightness_update = millis();
int ldr_values[LDR_VALUE_COUNT] = {0};
int ldr_index = 0;
int smooth_ldr = 0;

LV_IMG_DECLARE(y18); // Declare the image file

SPIClass touchscreenSPI = SPIClass(VSPI);
XPT2046_Touchscreen touchscreen(XPT2046_CS, XPT2046_IRQ);

WireGuard wg;
WiFiUDP Udp;

int state = STATE_INIT;

// L V G L

// thermo
static lv_obj_t * subject_label = NULL;
static lv_obj_t * text_label = NULL;
static lv_obj_t * time_label = NULL;

/// M E T H O D S

void ledcAnalogWrite(uint8_t channel, uint32_t value, uint32_t valueMax = 255) {
  uint32_t duty = (4095 / valueMax) * min(value, valueMax);
  ledcWrite(channel, duty);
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

  subject_label = lv_label_create(lv_screen_active());
  lv_obj_set_style_text_color(subject_label, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(subject_label, &lv_font_montserrat_16, 0);  // if available
  lv_label_set_long_mode(subject_label, LV_LABEL_LONG_WRAP);    // Breaks the long lines
  lv_label_set_text(subject_label, "Hacker News Comments");
  lv_obj_set_style_text_align(subject_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(subject_label, LV_ALIGN_TOP_LEFT, 6, 6);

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
  if (wg.begin(
    wg_local_vpn_ip,     // IP address of the local VPN interface
    wg_private_key.c_str(),        // Private key of the local interface
    wg_peer_endpoint.c_str(),   // Address of the endpoint peer.
    wg_peer_public_key.c_str(), // Public key of the endpoint peer.
    wg_peer_port)) 
  {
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
    if (wg.is_initialized() == false) {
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
  state = STATE_READY;
}

void receive_udp() {
  if (millis() - last_receive > RESET_AFTER_NO_UDP_MS) {
    Udp.stop();
    Serial.println("No UDP received for a while, restarting UDP...");
    Udp.begin(local_vpn_port);
    last_receive = millis();
  }
  int c = 0;
  while ((c = Udp.parsePacket()) > 0) {
    int l = Udp.read(buffer, min(c, 1024 - 1));
    last_item_id = *(uint32_t*)buffer;
    int author_len = *(uint8_t*)(buffer + 4);
    buffer[l] = 0;
    char* author = buffer + 5;
    char* item = author + author_len;
    lv_label_set_text_fmt(text_label, "*%s*\n%s", author, item);

    Serial.print(item);
    
    last_receive = millis();
  }
}

void send_udp() {
  Udp.beginPacket(remote_vpn_ip, remote_vpn_port);
  Udp.write((uint8_t*)&last_item_id, sizeof(last_item_id));
  int result = Udp.endPacket();
  
  if (result == 0) {
    Serial.print("endPacket() failed with error: ");
    Serial.println(Udp.getWriteError());
    
    // Try to recover by restarting UDP and WireGuard
    Serial.println("Attempting to restart WireGuard connection...");
    Udp.stop();
    delay(100);
    
    // Reinitialize WireGuard
    wg_connected = false;
    state = STATE_TIME_CONFIGURED;  // Go back to start WireGuard again
    return;
  }

  last_send = millis();
}

void adjust_brightness() {
  if (millis() - last_brightness_update < SENSOR_READ_DELAY) {
    return;
  }

  // read LDR and adjust the backlight
  ldr_values[ldr_index++ % LDR_VALUE_COUNT] = analogRead(LDR_PIN);
  smooth_ldr = 0;
  for (int i = 0; i < LDR_VALUE_COUNT; ++i)
    smooth_ldr += ldr_values[i];
  smooth_ldr /= LDR_VALUE_COUNT;
  ledcAnalogWrite(LEDC_CHANNEL_0, min(max(100, 4095 - smooth_ldr), 2048), 4095);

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
#if ESP_IDF_VERSION_MAJOR == 5
  ledcAttach(LCD_BACK_LIGHT_PIN, LEDC_BASE_FREQ, LEDC_TIMER_12_BIT);
#else
  ledcSetup(LEDC_CHANNEL_0, LEDC_BASE_FREQ, LEDC_TIMER_12_BIT);
  ledcAttachPin(LCD_BACK_LIGHT_PIN, LEDC_CHANNEL_0);
#endif
  ledcAnalogWrite(LEDC_CHANNEL_0, 2048, 4095); // On half brightness

  // setup reading LDR with fine attenuation
  analogSetPinAttenuation(LDR_PIN, ADC_0db);
  pinMode(LDR_PIN, INPUT);

  Serial.println("Setup done");
}

void loop() {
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

    case STATE_WIREGUARD_BEGIN:
      Serial.println("State: WIREGUARD_BEGIN");
      if (!wg.is_initialized()) break; // wait until WireGuard is initialized
      wireguard_connected();
      break;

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
      adjust_brightness();
      receive_udp();
      if (send_data && millis() - last_send > send_interval) {
        send_udp();
      }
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