#include "HomeSpan.h"
#include <DHT.h>
#include "nvs_flash.h"
#include <WiFi.h>

// ===== CONFIG =====
#define BUILTIN_LED_PIN 2
#define ERROR_LED_PIN 23
#define FACTORY_BTN_PIN 0
#define FACTORY_BTN_ACTIVE_LOW true

#define DHT_PIN 15
#define DHT_TYPE DHT11

char ssid[] = "Kaushal_Server";
char pass[] = "Kaushalll@241211";
char setupCode[] = "12312123";

int relayPins[16] = {
  4, 5,
  16, 17, 18, 19,
  21, 22,
  25, 26, 27,
  32, 33,
  14, 13, 12
};
const char *relayNames[16] = {
  "Nova", "Below Bed", "White Light", "Warm Light", "RGB Light",
  "Entrance Light", "Nova Socket", "Nova Fan", "Nova Fan1", "External",
  "External 2", "Hall 1", "Hall 2", "DMLight", "Kitchen Light", "Dining Light"
};

int motionPins[2] = { 32, 27 };
const char *motionNames[2] = { "Nova Motion", "Front Door Motion" };

DHT dht(DHT_PIN, DHT_TYPE);
unsigned long lastDHTUpdate = 0;
float lastTemp = 0, lastHum = 0;
unsigned long btnPressStart = 0;
unsigned long lastMotionUpdate[2] = { 0, 0 };
unsigned long lastWiFiPing = 0;

// ===== LIGHT =====
struct Light : Service::LightBulb {
  int pin;
  SpanCharacteristic *power;
  Light(int p)
    : Service::LightBulb() {
    pin = p;
    power = new Characteristic::On();
    pinMode(pin, OUTPUT);
    digitalWrite(pin, HIGH);  // relay off (active LOW)
  }
  boolean update() override {
    digitalWrite(pin, power->getNewVal() ? LOW : HIGH);
    return true;
  }
};

// ===== MOTION =====
struct Motion : Service::MotionSensor {
  int pin;
  SpanCharacteristic *motion;
  Motion(int p)
    : Service::MotionSensor() {
    pin = p;
    motion = new Characteristic::MotionDetected(0);
    pinMode(pin, INPUT);
  }
  void loop() override {
    unsigned long now = millis();
    if (now - lastMotionUpdate[pin == 32 ? 0 : 1] > 300) {
      lastMotionUpdate[pin == 32 ? 0 : 1] = now;
      motion->setVal(digitalRead(pin));
    }
  }
};

// ===== TEMP + HUM =====
struct TempHum : Service::TemperatureSensor {
  SpanCharacteristic *temp;
  SpanCharacteristic *hum;
  TempHum()
    : Service::TemperatureSensor() {
    temp = new Characteristic::CurrentTemperature(25);
    hum = new Characteristic::CurrentRelativeHumidity(50);
  }
  void loop() override {
    unsigned long now = millis();
    if (now - lastDHTUpdate >= 3000) {  // every 3 sec non-blocking
      lastDHTUpdate = now;
      float t = dht.readTemperature();
      float h = dht.readHumidity();
      if (isnan(t) || isnan(h)) {
        digitalWrite(ERROR_LED_PIN, HIGH);
      } else {
        digitalWrite(ERROR_LED_PIN, LOW);
        if (abs(t - lastTemp) > 0.3) temp->setVal(t);
        if (abs(h - lastHum) > 1) hum->setVal(h);
        lastTemp = t;
        lastHum = h;
      }
    }
  }
};

// ===== SETUP =====
void setup() {
  Serial.begin(115200);
  delay(100);

  pinMode(BUILTIN_LED_PIN, OUTPUT);
  pinMode(ERROR_LED_PIN, OUTPUT);
  if (FACTORY_BTN_ACTIVE_LOW) pinMode(FACTORY_BTN_PIN, INPUT_PULLUP);
  else pinMode(FACTORY_BTN_PIN, INPUT_PULLDOWN);

  WiFi.setSleep(false);  // prevent disconnects
  homeSpan.setLogLevel(1);
  homeSpan.begin(Category::Bridges, "ArduNova");
  homeSpan.setWifiCredentials(ssid, pass);
  homeSpan.setPairingCode(setupCode);


  dht.begin();

  // ---- Bridge info ----
  new SpanAccessory();
  new Service::AccessoryInformation();
  new Characteristic::Name("ArduNova");
  new Characteristic::Manufacturer("ArduNova by Kaushalll");
  new Characteristic::SerialNumber("0001");
  new Characteristic::Model("ESP32 HomeSpan 16R2M");
  new Service::HAPProtocolInformation();
  new Characteristic::Version("1.1.0");

  // ---- Relays ----
  for (int i = 0; i < 16; i++) {
    new SpanAccessory();
    new Service::AccessoryInformation();
    new Characteristic::Name(relayNames[i]);
    new Characteristic::Manufacturer("ArduNova by Kaushalll");
    new Light(relayPins[i]);
  }

  // ---- Motions ----
  for (int j = 0; j < 2; j++) {
    new SpanAccessory();
    new Service::AccessoryInformation();
    new Characteristic::Name(motionNames[j]);
    new Characteristic::Manufacturer("ArduNova by Kaushalll");
    new Motion(motionPins[j]);
  }

  // ---- Temp+Hum ----
  new SpanAccessory();
  new Service::AccessoryInformation();
  new Characteristic::Name("Nova Temp");
  new Characteristic::Manufacturer("ArduNova by Kaushalll");
  new TempHum();

  Serial.println("✅ ArduNova Bridge setup complete!");
}

// ===== FACTORY ERASE =====
void doFactoryEraseAndRestart() {
  Serial.println("Factory erase...");
  esp_err_t err = nvs_flash_erase();
  if (err == ESP_OK) {
    for (int i = 0; i < 3; i++) {
      digitalWrite(BUILTIN_LED_PIN, HIGH);
      delay(120);
      digitalWrite(BUILTIN_LED_PIN, LOW);
      delay(120);
    }
    ESP.restart();
  } else {
    digitalWrite(ERROR_LED_PIN, HIGH);
  }
}

// ===== LOOP =====
void loop() {
  homeSpan.poll();

  // --- Button hold for reset ---
  static bool wasPressed = false;
  bool pressed = FACTORY_BTN_ACTIVE_LOW ? (digitalRead(FACTORY_BTN_PIN) == LOW) : (digitalRead(FACTORY_BTN_PIN) == HIGH);

  if (pressed && !wasPressed) {
    wasPressed = true;
    btnPressStart = millis();
  } else if (!pressed && wasPressed) {
    wasPressed = false;
  }
  if (pressed && (millis() - btnPressStart >= 5000)) {
    doFactoryEraseAndRestart();
  }

  // --- Wi-Fi keep alive ---
  if (millis() - lastWiFiPing > 10000) {
    lastWiFiPing = millis();
    if (WiFi.status() != WL_CONNECTED) {
      WiFi.reconnect();
    }
  }

  // --- Wi-Fi LED ---
  static unsigned long lastBlink = 0;
  if (WiFi.status() != WL_CONNECTED) {
    if (millis() - lastBlink > 250) {
      lastBlink = millis();
      digitalWrite(BUILTIN_LED_PIN, !digitalRead(BUILTIN_LED_PIN));
    }
  } else {
    digitalWrite(BUILTIN_LED_PIN, HIGH);
  }
}
