/*
 * ESP32 Relay Chamber Controller for 3D Printing
 * 
 * Hardware:
 * - ESP32 Relay Board (4-Channel, AC/DC powered)
 * - DS18B20 Temperature Sensor
 * - 24V Chamber Heater (via relay)
 * - 24V Internal Purifier Fan (via relay)
 * - 24V LED Lights (via relay)
 * 
 * Features:
 * - WiFi web interface
 * - Dual control modes: Bang-Bang / Time-Proportional
 * - Automatic purifier fan management
 * - MQTT support
 * - G-code commands
 * - Filter runtime tracking
 * - Emergency stop
 * 
 * Version: 2.0
 * Author: Chamber Controller Project
 */

#include <WiFi.h>
#include <WebServer.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <OneWire.h>
#include <DallasTemperature.h>

// ============== CONFIGURATION ==============

// WiFi Configuration
const char* ssid = "YOUR_WIFI_SSID";
const char* password = "YOUR_WIFI_PASSWORD";

// MQTT Configuration (optional)
const char* mqtt_server = "192.168.1.179";
const int mqtt_port = 1883;
const char* mqtt_user = "mqtt_user";
const char* mqtt_pass = "mqtt_password";
const char* mqtt_client_id = "esp32_chamber_relay";

// Relay Pin Definitions
// IMPORTANT: Verify these match your board!
#define RELAY_1 32  // Chamber Heater
#define RELAY_2 33  // Purifier Fan
#define RELAY_3 25  // LED Lights
#define RELAY_4 26  // Spare

// Relay Logic (most Chinese boards are ACTIVE LOW)
// If relays behave opposite, swap these values
#define RELAY_ON HIGH
#define RELAY_OFF LOW

// DS18B20 Temperature Sensor
#define ONE_WIRE_BUS 4

// Safety Limits
#define MAX_CHAMBER_TEMP 60.0
#define MIN_TEMP_READING -20.0
#define HEATER_TIMEOUT 300000  // 5 minutes
#define TEMP_HYSTERESIS 2.0    // Temperature swing for bang-bang

// Time-Proportional Control
#define CYCLE_TIME 10000       // 10 second cycle time

// PID Constants (for time-proportional mode)
float Kp = 10.0;
float Ki = 0.1;
float Kd = 5.0;

// ============== HARDWARE SETUP ==============

OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);
DeviceAddress chamberThermometer;

WebServer server(80);
WiFiClient espClient;
PubSubClient mqtt(espClient);

// ============== STATE VARIABLES ==============

// Temperature Control
float chamberTargetTemp = 0;
float chamberCurrentTemp = 0;
bool chamberHeaterEnabled = false;

// Control Mode
String controlMode = "time-proportional";  // or "time-proportional"

// PID Variables (for time-proportional)
float integral = 0;
float lastError = 0;
unsigned long lastPIDTime = 0;
float dutyCycle = 0;
unsigned long cycleStartTime = 0;

// Device States
bool heaterState = false;
bool purifierState = false;
bool autoPurifierControl = true;
bool ledState = false;

// Safety
unsigned long heatingStartTime = 0;
bool heatingTimeout = false;
bool emergencyStopActive = false;

// Filter Runtime
unsigned long filterRuntime = 0;
unsigned long lastFilterUpdate = 0;
#define FILTER_REPLACEMENT_HOURS 500

// ============== SETUP ==============

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n\n=== Enclosure ESP32 Relay Controller ===");
  Serial.println("Version 2.0 - Bentobox Fan Edition");
  
  setupRelays();
  setupTemperatureSensor();
  setupWiFi();
  setupWebServer();
  setupMQTT();
  
  Serial.println("\n=== System Ready ===");
  Serial.printf("Web Interface: http://%s\n", WiFi.localIP().toString().c_str());
  Serial.printf("Control Mode: %s\n", controlMode.c_str());
  Serial.printf("Relay Logic: ACTIVE %s\n", RELAY_ON == LOW ? "LOW" : "HIGH");
}

void setupRelays() {
  pinMode(RELAY_1, OUTPUT);
  pinMode(RELAY_2, OUTPUT);
  pinMode(RELAY_3, OUTPUT);
  pinMode(RELAY_4, OUTPUT);
  
  // Start with all relays OFF
  digitalWrite(RELAY_1, RELAY_OFF);
  digitalWrite(RELAY_2, RELAY_OFF);
  digitalWrite(RELAY_3, RELAY_OFF);
  digitalWrite(RELAY_4, RELAY_OFF);
  
  Serial.println("Relays initialized");
  Serial.println("Relay 1: Chamber Heater");
  Serial.println("Relay 2: Bentobox Fan");
  Serial.println("Relay 3: LED Lights");
  Serial.println("Relay 4: Spare");
}

void setupTemperatureSensor() {
  sensors.begin();
  if (!sensors.getAddress(chamberThermometer, 0)) {
    Serial.println("ERROR: DS18B20 sensor not found!");
    Serial.println("Check wiring: VCC->3.3V, GND->GND, Data->GPIO4 (with 4.7kΩ pullup)");
  } else {
    sensors.setResolution(chamberThermometer, 12);
    Serial.println("DS18B20 temperature sensor initialized");
  }
}

void setupWiFi() {
  Serial.printf("Connecting to WiFi: %s ", ssid);
  WiFi.begin(ssid, password);
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println(" Connected!");
    Serial.printf("IP Address: %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("Signal: %d dBm\n", WiFi.RSSI());
  } else {
    Serial.println(" FAILED!");
  }
}

void setupWebServer() {
  server.on("/", handleRoot);
  server.on("/api/status", HTTP_GET, handleAPIStatus);
  server.on("/api/chamber", HTTP_POST, handleAPIChamber);
  server.on("/api/purifier", HTTP_POST, handleAPIPurifier);
  server.on("/api/led", HTTP_POST, handleAPILed);
  server.on("/api/mode", HTTP_POST, handleAPIMode);
  server.on("/api/emergency", HTTP_POST, handleAPIEmergency);
  server.on("/api/filter/reset", HTTP_POST, handleAPIFilterReset);
  server.on("/gcode", HTTP_POST, handleGcode);
  
  server.begin();
  Serial.println("Web server started");
}

void setupMQTT() {
  mqtt.setServer(mqtt_server, mqtt_port);
  mqtt.setCallback(mqttCallback);
  reconnectMQTT();
}

// ============== MAIN LOOP ==============

void loop() {
  server.handleClient();
  
  if (mqtt.connected()) {
    mqtt.loop();
  } else {
    reconnectMQTT();
  }
  
  updateChamberHeater();
  updatePurifierFan();
  updateFilterRuntime();
  publishMQTTStatus();
  
  delay(100);
}

// ============== TEMPERATURE CONTROL ==============

float readChamberTemp() {
  sensors.requestTemperatures();
  float temp = sensors.getTempC(chamberThermometer);
  
  if (temp == DEVICE_DISCONNECTED_C || temp < MIN_TEMP_READING) {
    Serial.println("ERROR: Temperature sensor fault!");
    emergencyStop();
    return 0;
  }
  
  return temp;
}

void setChamberTemp(float temp) {
  chamberTargetTemp = constrain(temp, 0, MAX_CHAMBER_TEMP);
  chamberHeaterEnabled = (chamberTargetTemp > 0);
  emergencyStopActive = false;
  
  if (chamberHeaterEnabled) {
    heatingStartTime = millis();
    heatingTimeout = false;
    integral = 0;
    lastError = 0;
    cycleStartTime = millis();
    lastPIDTime = millis();
  } else {
    setHeater(false);
  }
  
  Serial.printf("Chamber target: %.1f°C (Mode: %s)\n", chamberTargetTemp, controlMode.c_str());
}

void updateChamberHeater() {
  // Read temperature every second
  static unsigned long lastTempRead = 0;
  if (millis() - lastTempRead > 1000) {
    chamberCurrentTemp = readChamberTemp();
    lastTempRead = millis();
  }
  
  // Safety checks
  if (chamberCurrentTemp > MAX_CHAMBER_TEMP) {
    Serial.println("ERROR: Chamber overtemperature!");
    emergencyStop();
    return;
  }
  
  if (chamberHeaterEnabled && !heatingTimeout) {
    if (millis() - heatingStartTime > HEATER_TIMEOUT) {
      if (chamberCurrentTemp < chamberTargetTemp - 5) {
        Serial.println("ERROR: Heating timeout");
        heatingTimeout = true;
        emergencyStop();
        return;
      }
    }
  }
  
  if (!chamberHeaterEnabled || heatingTimeout || emergencyStopActive) {
    setHeater(false);
    return;
  }
  
  // Choose control method
  if (controlMode == "bang-bang") {
    updateBangBangControl();
  } else {
    updateTimeProportionalControl();
  }
}

void updateBangBangControl() {
  // Simple on/off with hysteresis
  if (chamberCurrentTemp < chamberTargetTemp - TEMP_HYSTERESIS) {
    setHeater(true);
  } else if (chamberCurrentTemp > chamberTargetTemp + TEMP_HYSTERESIS) {
    setHeater(false);
  }
  // Else maintain current state
}

void updateTimeProportionalControl() {
  // Calculate PID output
  unsigned long now = millis();
  float dt = (now - lastPIDTime) / 1000.0;
  if (dt < 0.1) return;
  lastPIDTime = now;
  
  float error = chamberTargetTemp - chamberCurrentTemp;
  
  float P = Kp * error;
  
  integral += error * dt;
  integral = constrain(integral, -100, 100);
  float I = Ki * integral;
  
  float derivative = (error - lastError) / dt;
  lastError = error;
  float D = Kd * derivative;
  
  float output = P + I + D;
  dutyCycle = constrain(output / 100.0, 0, 1.0);
  
  // Time-proportional relay cycling
  unsigned long cycleElapsed = millis() - cycleStartTime;
  unsigned long onTime = CYCLE_TIME * dutyCycle;
  
  if (cycleElapsed >= CYCLE_TIME) {
    cycleStartTime = millis();
    cycleElapsed = 0;
  }
  
  if (cycleElapsed < onTime) {
    setHeater(true);
  } else {
    setHeater(false);
  }
}

void setHeater(bool state) {
  heaterState = state;
  digitalWrite(RELAY_1, state ? RELAY_ON : RELAY_OFF);
}

// ============== PURIFIER FAN CONTROL ==============

void updatePurifierFan() {
  if (autoPurifierControl) {
    if (chamberHeaterEnabled) {
      // Chamber heating or maintaining - run purifier
      setPurifier(true);
    }
    else if (!chamberHeaterEnabled && chamberCurrentTemp > 40) {
      // Cooling down but still warm - keep filtering
      setPurifier(true);
    }
    else {
      // Cool enough - can turn off
      setPurifier(false);
    }
  }
  // If manual mode, purifierState is already set
}

void setPurifier(bool state) {
  if (!emergencyStopActive) {
    purifierState = state;
    digitalWrite(RELAY_2, state ? RELAY_ON : RELAY_OFF);
  }
}

void updateFilterRuntime() {
  if (purifierState) {
    unsigned long now = millis();
    if (lastFilterUpdate > 0) {
      filterRuntime += (now - lastFilterUpdate) / 1000;
    }
    lastFilterUpdate = now;
    
    static unsigned long lastWarning = 0;
    if (filterRuntime > FILTER_REPLACEMENT_HOURS * 3600) {
      if (millis() - lastWarning > 3600000) {
        Serial.println("WARNING: Filter replacement recommended!");
        Serial.printf("Runtime: %.1f hours\n", filterRuntime / 3600.0);
        lastWarning = millis();
      }
    }
  } else {
    lastFilterUpdate = 0;
  }
}

// ============== LED CONTROL ==============

void setLED(bool state) {
  ledState = state;
  digitalWrite(RELAY_3, state ? RELAY_ON : RELAY_OFF);
  Serial.printf("LED: %s\n", state ? "ON" : "OFF");
}

// ============== EMERGENCY STOP ==============

void emergencyStop() {
  emergencyStopActive = true;
  chamberHeaterEnabled = false;
  chamberTargetTemp = 0;
  
  setHeater(false);
  setPurifier(true);  // Keep purifier running for cooling
  
  integral = 0;
  lastError = 0;
  
  if (mqtt.connected()) {
    mqtt.publish("printer/chamber/emergency", "EMERGENCY STOP");
  }
  
  Serial.println("!!! EMERGENCY STOP !!!");
}

// ============== MQTT ==============

void reconnectMQTT() {
  static unsigned long lastAttempt = 0;
  if (millis() - lastAttempt < 5000) return;
  lastAttempt = millis();
  
  if (!mqtt.connected()) {
    Serial.print("Connecting to MQTT... ");
    if (mqtt.connect(mqtt_client_id, mqtt_user, mqtt_pass)) {
      Serial.println("connected");
      mqtt.subscribe("printer/chamber/set");
      mqtt.subscribe("printer/purifier/set");
      mqtt.subscribe("printer/purifier/auto");
      mqtt.subscribe("printer/led/set");
      publishMQTTStatus();
    } else {
      Serial.printf("failed, rc=%d\n", mqtt.state());
    }
  }
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String message = "";
  for (int i = 0; i < length; i++) {
    message += (char)payload[i];
  }
  
  Serial.printf("MQTT [%s]: %s\n", topic, message.c_str());
  
  if (strcmp(topic, "printer/chamber/set") == 0) {
    float temp = message.toFloat();
    setChamberTemp(temp);
  }
  else if (strcmp(topic, "printer/purifier/set") == 0) {
    bool state = (message == "1" || message.equalsIgnoreCase("on"));
    autoPurifierControl = false;
    setPurifier(state);
  }
  else if (strcmp(topic, "printer/purifier/auto") == 0) {
    autoPurifierControl = (message == "1" || message.equalsIgnoreCase("true"));
  }
  else if (strcmp(topic, "printer/led/set") == 0) {
    bool state = (message == "1" || message.equalsIgnoreCase("on"));
    setLED(state);
  }
}

void publishMQTTStatus() {
  static unsigned long lastPublish = 0;
  if (millis() - lastPublish < 2000) return;
  lastPublish = millis();
  
  if (mqtt.connected()) {
    char temp[10];
    dtostrf(chamberCurrentTemp, 4, 2, temp);
    mqtt.publish("printer/chamber/temperature", temp);
    
    char target[10];
    dtostrf(chamberTargetTemp, 4, 2, target);
    mqtt.publish("printer/chamber/target", target);
    
    mqtt.publish("printer/chamber/heating", chamberHeaterEnabled ? "true" : "false");
    mqtt.publish("printer/heater/state", heaterState ? "ON" : "OFF");
    mqtt.publish("printer/purifier/state", purifierState ? "ON" : "OFF");
    mqtt.publish("printer/purifier/auto", autoPurifierControl ? "true" : "false");
    mqtt.publish("printer/led/state", ledState ? "ON" : "OFF");
    
    char runtime[10];
    dtostrf(filterRuntime / 3600.0, 4, 1, runtime);
    mqtt.publish("printer/filter/runtime_hours", runtime);
  }
}

// ============== WEB INTERFACE ==============

void handleRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Enclosure Controller</title>
  <style>
    * { box-sizing: border-box; }
    body { 
      font-family: 'Segoe UI', Arial, sans-serif; 
      margin: 0; 
      padding: 20px; 
      background: linear-gradient(135deg, #1a1a1a 0%, #2d2d2d 100%);
      color: #fff; 
    }
    .container { max-width: 700px; margin: 0 auto; }
    .header {
      text-align: center;
      margin-bottom: 30px;
      padding: 20px;
      background: rgba(76, 175, 80, 0.1);
      border-radius: 10px;
      border: 2px solid #4CAF50;
    }
    h1 { 
      color: #4CAF50; 
      margin: 0;
      font-size: 28px;
    }
    .subtitle {
      color: #888;
      margin-top: 5px;
      font-size: 14px;
    }
    .card { 
      background: #2a2a2a; 
      padding: 25px; 
      margin: 15px 0; 
      border-radius: 12px;
      box-shadow: 0 4px 6px rgba(0,0,0,0.3);
    }
    .card h2 { 
      color: #4CAF50; 
      margin-top: 0;
      font-size: 20px;
      border-bottom: 2px solid #333;
      padding-bottom: 10px;
    }
    .temp { 
      font-size: 56px; 
      font-weight: bold; 
      color: #4CAF50;
      text-align: center;
      margin: 20px 0;
      text-shadow: 0 0 20px rgba(76, 175, 80, 0.5);
    }
    button { 
      background: #4CAF50; 
      color: white; 
      border: none; 
      padding: 12px 24px; 
      border-radius: 6px; 
      cursor: pointer; 
      font-size: 15px;
      margin: 5px;
      transition: all 0.3s;
      font-weight: 500;
    }
    button:hover { 
      background: #45a049;
      transform: translateY(-2px);
      box-shadow: 0 4px 8px rgba(76, 175, 80, 0.4);
    }
    .emergency { 
      background: #f44336;
      font-size: 16px;
      padding: 15px 30px;
    }
    .emergency:hover { 
      background: #da190b;
      box-shadow: 0 4px 8px rgba(244, 67, 54, 0.4);
    }
    input[type="number"] { 
      width: 100px; 
      padding: 10px; 
      font-size: 18px; 
      background: #3a3a3a;
      color: #fff;
      border: 2px solid #555;
      border-radius: 6px;
      text-align: center;
    }
    select {
      padding: 10px 15px;
      font-size: 16px;
      background: #3a3a3a;
      color: #fff;
      border: 2px solid #555;
      border-radius: 6px;
      cursor: pointer;
    }
    .status { 
      font-size: 14px; 
      color: #888; 
      margin-top: 10px;
      padding: 10px;
      background: #1a1a1a;
      border-radius: 6px;
    }
    .indicator {
      display: inline-block;
      width: 10px;
      height: 10px;
      border-radius: 50%;
      margin-right: 5px;
      box-shadow: 0 0 5px currentColor;
    }
    .on { background-color: #4CAF50; }
    .off { background-color: #555; }
    .toggle {
      position: relative;
      display: inline-block;
      width: 60px;
      height: 34px;
      vertical-align: middle;
    }
    .toggle input { opacity: 0; width: 0; height: 0; }
    .toggle-slider {
      position: absolute;
      cursor: pointer;
      top: 0; left: 0; right: 0; bottom: 0;
      background-color: #555;
      transition: .4s;
      border-radius: 34px;
    }
    .toggle-slider:before {
      position: absolute;
      content: "";
      height: 26px;
      width: 26px;
      left: 4px;
      bottom: 4px;
      background-color: white;
      transition: .4s;
      border-radius: 50%;
    }
    input:checked + .toggle-slider { background-color: #4CAF50; }
    input:checked + .toggle-slider:before { transform: translateX(26px); }
    .input-group {
      display: flex;
      align-items: center;
      justify-content: center;
      gap: 10px;
      margin: 15px 0;
      flex-wrap: wrap;
    }
    .warning {
      background: rgba(255, 152, 0, 0.2);
      border: 2px solid #FF9800;
      padding: 10px;
      border-radius: 6px;
      margin-top: 10px;
      color: #FFB74D;
    }
  </style>
</head>
<body>
  <div class="container">
    <div class="header">
      <h1>Enclosure Controller</h1>
      <div class="subtitle">ESP32 Relay Board • Bentobox Fan Edition</div>
    </div>
    
    <div class="card">
      <h2>🌡️ Chamber Temperature</h2>
      <div class="temp" id="currentTemp">--°C</div>
      <div class="status">
        Target: <span id="targetTemp">--</span>°C | 
        <span class="indicator" id="heaterInd"></span>
        Heater: <span id="heaterStatus">--</span>
      </div>
      <div class="input-group">
        <input type="number" id="tempInput" value="45" min="0" max="80" step="1">
        <button onclick="setChamber()">Set Temperature</button>
        <button onclick="setChamber(0)">Turn Off</button>
      </div>
      <div class="input-group">
        <label>Control Mode: </label>
        <select id="modeSelect" onchange="setMode()">
          <option value="bang-bang">Bang-Bang (Simple)</option>
          <option value="time-proportional">Time-Proportional (Advanced)</option>
        </select>
      </div>
    </div>
    
    <div class="card">
      <h2>💨 Bentobox Fan</h2>
      <div style="text-align: center; margin: 20px 0;">
        <label class="toggle">
          <input type="checkbox" id="purifierToggle" onchange="togglePurifier()">
          <span class="toggle-slider"></span>
        </label>
        <span style="margin-left: 15px; font-size: 18px;">
          <span class="indicator" id="purifierInd"></span>
          <span id="purifierStatus">OFF</span>
        </span>
      </div>
      <div style="margin-top: 15px; text-align: center;">
        <label class="toggle">
          <input type="checkbox" id="autoToggle" checked onchange="toggleAuto()">
          <span class="toggle-slider"></span>
        </label>
        <span style="margin-left: 10px;">
          Auto Mode (runs with heater for filtration)
        </span>
      </div>
      <div class="status" style="margin-top: 15px;">
        Filter Runtime: <span id="filterHours">0</span> hours
        <span id="filterWarning" class="warning" style="display: none;">
          ⚠️ Filter replacement recommended!
        </span>
      </div>
    </div>
    
    <div class="card">
      <h2>💡 LED Lights</h2>
      <div style="text-align: center; margin: 20px 0;">
        <label class="toggle">
          <input type="checkbox" id="ledToggle" onchange="toggleLED()">
          <span class="toggle-slider"></span>
        </label>
        <span style="margin-left: 15px; font-size: 18px;">
          <span class="indicator" id="ledInd"></span>
          <span id="ledStatus">OFF</span>
        </span>
      </div>
    </div>
    
    <div class="card" style="text-align: center;">
      <button class="emergency" onclick="emergencyStop()">🛑 EMERGENCY STOP</button>
      <div class="status" style="margin-top: 10px;">
        Stops heater immediately, runs purifier for cooling
      </div>
    </div>
  </div>

  <script>
    function updateStatus() {
      fetch('/api/status')
        .then(r => r.json())
        .then(data => {
          // Temperature
          document.getElementById('currentTemp').innerText = data.temperature.toFixed(1) + '°C';
          document.getElementById('targetTemp').innerText = data.target.toFixed(1);
          
          // Heater
          const heaterOn = data.heater_state;
          document.getElementById('heaterStatus').innerText = heaterOn ? 'ON' : 'OFF';
          document.getElementById('heaterInd').className = 'indicator ' + (heaterOn ? 'on' : 'off');
          
          // Purifier
          document.getElementById('purifierToggle').checked = data.purifier;
          document.getElementById('purifierStatus').innerText = data.purifier ? 'ON' : 'OFF';
          document.getElementById('purifierInd').className = 'indicator ' + (data.purifier ? 'on' : 'off');
          
          // Auto mode
          document.getElementById('autoToggle').checked = data.purifier_auto;
          
          // LED
          document.getElementById('ledToggle').checked = data.led;
          document.getElementById('ledStatus').innerText = data.led ? 'ON' : 'OFF';
          document.getElementById('ledInd').className = 'indicator ' + (data.led ? 'on' : 'off');
          
          // Control mode
          document.getElementById('modeSelect').value = data.mode;
          
          // Filter
          const hours = data.filter_hours || 0;
          document.getElementById('filterHours').innerText = hours.toFixed(1);
          const warning = document.getElementById('filterWarning');
          warning.style.display = hours > 500 ? 'block' : 'none';
        })
        .catch(err => console.error('Status update failed:', err));
    }
    
    function setChamber(temp) {
      const t = temp !== undefined ? temp : document.getElementById('tempInput').value;
      fetch('/api/chamber', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({temperature: parseFloat(t)})
      }).then(() => updateStatus());
    }
    
    function togglePurifier() {
      const state = document.getElementById('purifierToggle').checked;
      document.getElementById('autoToggle').checked = false;
      fetch('/api/purifier', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({state: state, auto: false})
      });
    }
    
    function toggleAuto() {
      const auto = document.getElementById('autoToggle').checked;
      fetch('/api/purifier', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({auto: auto})
      }).then(() => updateStatus());
    }
    
    function toggleLED() {
      const state = document.getElementById('ledToggle').checked;
      fetch('/api/led', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({state: state})
      });
    }
    
    function setMode() {
      const mode = document.getElementById('modeSelect').value;
      fetch('/api/mode', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({mode: mode})
      }).then(() => updateStatus());
    }
    
    function emergencyStop() {
      if (confirm('Execute emergency stop?')) {
        fetch('/api/emergency', {method: 'POST'}).then(() => updateStatus());
      }
    }
    
    setInterval(updateStatus, 2000);
    updateStatus();
  </script>
</body>
</html>
)rawliteral";
  
  // server.send(200, "text/html", html);
  server.send(200, "text/html; charset=UTF-8", html);
}

// ============== API HANDLERS ==============

void handleAPIStatus() {
  StaticJsonDocument<384> doc;
  doc["temperature"] = chamberCurrentTemp;
  doc["target"] = chamberTargetTemp;
  doc["heating"] = chamberHeaterEnabled;
  doc["heater_state"] = heaterState;
  doc["purifier"] = purifierState;
  doc["purifier_auto"] = autoPurifierControl;
  doc["led"] = ledState;
  doc["emergency"] = emergencyStopActive;
  doc["mode"] = controlMode;
  doc["filter_hours"] = filterRuntime / 3600.0;
  
  String output;
  serializeJson(doc, output);
  server.send(200, "application/json", output);
}

void handleAPIChamber() {
  if (server.hasArg("plain")) {
    StaticJsonDocument<128> doc;
    deserializeJson(doc, server.arg("plain"));
    float temp = doc["temperature"];
    setChamberTemp(temp);
    server.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    server.send(400, "application/json", "{\"error\":\"invalid request\"}");
  }
}

void handleAPIPurifier() {
  if (server.hasArg("plain")) {
    StaticJsonDocument<128> doc;
    deserializeJson(doc, server.arg("plain"));
    
    if (doc.containsKey("auto")) {
      autoPurifierControl = doc["auto"];
      Serial.printf("Purifier auto: %s\n", autoPurifierControl ? "ON" : "OFF");
    }
    
    if (doc.containsKey("state")) {
      bool state = doc["state"];
      autoPurifierControl = false;
      setPurifier(state);
      Serial.printf("Purifier manual: %s\n", state ? "ON" : "OFF");
    }
    
    server.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    server.send(400, "application/json", "{\"error\":\"invalid request\"}");
  }
}

void handleAPILed() {
  if (server.hasArg("plain")) {
    StaticJsonDocument<128> doc;
    deserializeJson(doc, server.arg("plain"));
    bool state = doc["state"];
    setLED(state);
    server.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    server.send(400, "application/json", "{\"error\":\"invalid request\"}");
  }
}

void handleAPIMode() {
  if (server.hasArg("plain")) {
    StaticJsonDocument<128> doc;
    deserializeJson(doc, server.arg("plain"));
    String mode = doc["mode"];
    if (mode == "bang-bang" || mode == "time-proportional") {
      controlMode = mode;
      Serial.printf("Control mode: %s\n", mode.c_str());
      server.send(200, "application/json", "{\"status\":\"ok\"}");
    } else {
      server.send(400, "application/json", "{\"error\":\"invalid mode\"}");
    }
  } else {
    server.send(400, "application/json", "{\"error\":\"invalid request\"}");
  }
}

void handleAPIEmergency() {
  emergencyStop();
  server.send(200, "application/json", "{\"status\":\"emergency stop\"}");
}

void handleAPIFilterReset() {
  filterRuntime = 0;
  Serial.println("Filter runtime reset");
  server.send(200, "application/json", "{\"status\":\"ok\"}");
}

// ============== G-CODE HANDLER ==============

void handleGcode() {
  if (server.hasArg("plain")) {
    String gcode = server.arg("plain");
    gcode.toUpperCase();
    gcode.trim();
    processGcode(gcode);
    server.send(200, "text/plain", "ok");
  } else {
    server.send(400, "text/plain", "error: no gcode");
  }
}

void processGcode(String gcode) {
  Serial.printf("G-code: %s\n", gcode.c_str());
  
  if (gcode.startsWith("M141")) {
    float temp = parseValue(gcode, 'S');
    setChamberTemp(temp);
  }
  else if (gcode.startsWith("M106")) {
    autoPurifierControl = false;
    setPurifier(true);
  }
  else if (gcode.startsWith("M107")) {
    autoPurifierControl = false;
    setPurifier(false);
  }
  else if (gcode.startsWith("M150")) {
    int value = parseValue(gcode, 'S');
    setLED(value > 0);
  }
  else if (gcode.startsWith("M112")) {
    emergencyStop();
  }
}

float parseValue(String gcode, char param) {
  int index = gcode.indexOf(param);
  if (index == -1) return 0;
  
  String value = "";
  for (int i = index + 1; i < gcode.length(); i++) {
    char c = gcode.charAt(i);
    if (c == ' ' || c == '\t') break;
    if (isDigit(c) || c == '.' || c == '-') value += c;
  }
  return value.toFloat();
}