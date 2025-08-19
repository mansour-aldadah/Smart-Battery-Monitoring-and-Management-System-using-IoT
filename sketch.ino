#include <WiFi.h>
#include <FirebaseESP32.h>
#include <time.h>

const char* ssid = "Wokwi-GUEST";
const char* password = "";

#define FIREBASE_HOST "https://iot-final-project-baaf4-default-rtdb.firebaseio.com/"
#define FIREBASE_AUTH "UYhaSsgMuov2wDOS4IhG80B21q7adeHbuQ2VPU8m"

FirebaseData firebaseData;
FirebaseData firebaseControl; // للتحكم
FirebaseConfig config;
FirebaseAuth auth;

const int VOLTAGE_PIN = 34;
const int RELAY1_PIN = 2;
const int RELAY2_PIN = 4;
const int BUZZER_PIN = 5;
const int RED_LED_PIN = 18;
const int GREEN_LED_PIN = 19;

float batteryVoltage = 0.0;
float batteryPercentage = 0.0;
bool relay1State = true;
bool relay2State = true;
bool alertActive = false;
bool manualMode = false; // وضع التحكم اليدوي
bool relay1Manual = true; // حالة الريليه 1 في الوضع اليدوي
bool relay2Manual = true; // حالة الريليه 2 في الوضع اليدوي

unsigned long lastSensorRead = 0;
unsigned long lastFirebaseUpdate = 0;
unsigned long alertStartTime = 0;
unsigned long lastControlCheck = 0;

const float BATTERY_MAX = 13;
const float BATTERY_MIN = 10;
const float CRITICAL_LEVEL = 10.5;
const float WARNING_LEVEL = 11.5;

const unsigned long SENSOR_INTERVAL = 1000;
const unsigned long FIREBASE_INTERVAL = 5000;
const unsigned long ALERT_DURATION = 10000;

void setup() {
  Serial.begin(115200);
  pinMode(RELAY1_PIN, OUTPUT);
  pinMode(RELAY2_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  
  digitalWrite(RELAY1_PIN, HIGH);
  digitalWrite(RELAY2_PIN, HIGH);
  relay1State = true;
  relay2State = true;
  digitalWrite(BUZZER_PIN, LOW);
  digitalWrite(RED_LED_PIN, LOW);
  digitalWrite(GREEN_LED_PIN, HIGH);
  
  Serial.println("Starting Enhanced Battery Monitor System...");
  
  WiFi.begin(ssid, password);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nWiFi connected!");
  
  config.host = FIREBASE_HOST;
  config.signer.tokens.legacy_token = FIREBASE_AUTH;
  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  
  // إعداد مراقبة أوامر التحكم
  if (!Firebase.beginStream(firebaseControl, "/battery_monitor/control")) {
    Serial.println("Could not begin stream for control path");
    Serial.println("Reason: " + firebaseControl.errorReason());
  }
  
  configTime(0, 0, "pool.ntp.org");
  
  // تهيئة حالة التحكم في Firebase
  initializeControlState();
  
  Serial.println("Enhanced system initialized successfully!");
}

void loop() {
  if (millis() - lastSensorRead >= SENSOR_INTERVAL) {
    readBatteryVoltage();
    managePowerSystem();
    lastSensorRead = millis();
  }
  
  if (millis() - lastFirebaseUpdate >= FIREBASE_INTERVAL) {
    updateFirebase();
    lastFirebaseUpdate = millis();
  }
  
  // فحص أوامر التحكم كل نصف ثانية للاستجابة السريعة
  if (millis() - lastControlCheck >= 500) {
    checkControlCommands();
    lastControlCheck = millis();
  }
  
  manageAlerts();
  delay(100);
}

void readBatteryVoltage() {
  int analogValue = analogRead(VOLTAGE_PIN);
  long mappedValue = map(analogValue, 0, 4095, 1000, 1300);
  batteryVoltage = mappedValue / 100.0;

  batteryPercentage = ((batteryVoltage - BATTERY_MIN) / (BATTERY_MAX - BATTERY_MIN)) * 100;
  batteryPercentage = constrain(batteryPercentage, 0, 100);
  
  Serial.printf("Raw ADC: %d, Mapped: %ld, Voltage: %.2fV (%.1f%%) [Critical: %.2fV, Warning: %.2fV]\n", 
                analogValue, mappedValue, batteryVoltage, batteryPercentage, CRITICAL_LEVEL, WARNING_LEVEL);
}

void managePowerSystem() {
  bool previousAlertState = alertActive;
  alertActive = false;
  
  Serial.printf("POWER MANAGEMENT: Mode=%s, Voltage=%.2fV, Critical=%.2fV, Warning=%.2fV\n", 
                manualMode ? "MANUAL" : "AUTO", batteryVoltage, CRITICAL_LEVEL, WARNING_LEVEL);
  
  // الحالة الحرجة تلغي الوضع اليدوي
  if (batteryVoltage <= CRITICAL_LEVEL) {
    Serial.println(">>> CRITICAL BATTERY LEVEL DETECTED! <<<");
    
    // إجبار إيقاف جميع الأحمال
    relay1State = false;
    relay2State = false;
    digitalWrite(RELAY1_PIN, LOW);
    digitalWrite(RELAY2_PIN, LOW);
    digitalWrite(RED_LED_PIN, HIGH);
    digitalWrite(GREEN_LED_PIN, LOW);
    alertActive = true;
    
    // في الحالة الحرجة، نعيد للوضع التلقائي إجبارياً
    if (manualMode) {
      manualMode = false;
      updateControlModeInFirebase();
      Serial.println(">>> FORCED SWITCH TO AUTO MODE DUE TO CRITICAL BATTERY! <<<");
    }
    
    Serial.println(">>> ALL LOADS DISABLED FOR SAFETY! <<<");
    Serial.printf("CRITICAL STATE: Relay1=%s, Relay2=%s\n", 
                  relay1State ? "ON" : "OFF", relay2State ? "ON" : "OFF");
    
  } else if (manualMode) {
    // الوضع اليدوي (فقط إذا لم تكن البطارية حرجة)
    Serial.printf("MANUAL MODE ACTIVE: Using manual settings Relay1=%s, Relay2=%s\n", 
                  relay1Manual ? "ON" : "OFF", relay2Manual ? "ON" : "OFF");
    
    // تطبيق القيم اليدوية
    relay1State = relay1Manual;
    relay2State = relay2Manual;
    digitalWrite(RELAY1_PIN, relay1State ? HIGH : LOW);
    digitalWrite(RELAY2_PIN, relay2State ? HIGH : LOW);
    
    // تحديد حالة التنبيه حسب الجهد فقط
    if (batteryVoltage <= WARNING_LEVEL) {
      digitalWrite(RED_LED_PIN, HIGH);
      digitalWrite(GREEN_LED_PIN, LOW);
      alertActive = true;
      Serial.println("STATUS: MANUAL MODE - WARNING LEVEL");
    } else {
      digitalWrite(RED_LED_PIN, LOW);
      digitalWrite(GREEN_LED_PIN, HIGH);
      Serial.println("STATUS: MANUAL MODE - NORMAL");
    }
    
    Serial.printf("MANUAL CONTROL APPLIED: Relay1=%s, Relay2=%s\n", 
                  relay1State ? "ON" : "OFF", relay2State ? "ON" : "OFF");
    
  } else {
    // الوضع التلقائي
    Serial.println("AUTO MODE ACTIVE: Applying automatic control");
    
    if (batteryVoltage <= WARNING_LEVEL) {
      relay1State = true;
      relay2State = false;
      digitalWrite(RELAY1_PIN, HIGH);
      digitalWrite(RELAY2_PIN, LOW);
      digitalWrite(RED_LED_PIN, HIGH);
      digitalWrite(GREEN_LED_PIN, LOW);
      alertActive = true;
      Serial.println("STATUS: WARNING! Secondary load disabled!");
    } else {
      if (!relay1State || !relay2State) {
        Serial.println("STATUS: NORMAL. Enabling all loads!");
      }
      relay1State = true;
      relay2State = true;
      digitalWrite(RELAY1_PIN, HIGH);
      digitalWrite(RELAY2_PIN, HIGH);
      digitalWrite(RED_LED_PIN, LOW);
      digitalWrite(GREEN_LED_PIN, HIGH);
      Serial.println("STATUS: NORMAL. All loads enabled!");
    }
    
    Serial.printf("AUTO CONTROL APPLIED: Relay1=%s, Relay2=%s\n", 
                  relay1State ? "ON" : "OFF", relay2State ? "ON" : "OFF");
  }
  
  if (alertActive && !previousAlertState) {
    alertStartTime = millis();
    Serial.println(">>> ALERT STARTED <<<");
  }
}

void updateFirebase() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("WiFi not connected, skipping Firebase update");
    return;
  }
  
  FirebaseJson json;
  json.set("voltage", String(batteryVoltage, 2));
  json.set("percentage", String(batteryPercentage, 1));
  json.set("relay1_status", relay1State);
  json.set("relay2_status", relay2State);
  json.set("alert_active", alertActive);
  json.set("manual_mode", manualMode);
  json.set("last_sensor_update", millis());
  
  String status = "NORMAL";
  if (batteryVoltage <= CRITICAL_LEVEL) status = "CRITICAL";
  else if (batteryVoltage <= WARNING_LEVEL) status = "WARNING";
  json.set("system_status", status);
  
  if (Firebase.setJSON(firebaseData, "/battery_monitor/current", json)) {
    Serial.printf("Firebase updated: V=%.2f, R1=%s, R2=%s, Mode=%s, Status=%s\n", 
                  batteryVoltage, 
                  relay1State ? "ON" : "OFF", 
                  relay2State ? "ON" : "OFF",
                  manualMode ? "MANUAL" : "AUTO",
                  status.c_str());
  } else {
    Serial.println("Firebase update failed: " + firebaseData.errorReason());
  }
}

void checkControlCommands() {
  if (!Firebase.readStream(firebaseControl)) {
    return;
  }
  
  if (firebaseControl.streamTimeout()) {
    Serial.println("Control stream timeout, resuming...");
    if (!Firebase.beginStream(firebaseControl, "/battery_monitor/control")) {
      Serial.println("Could not resume control stream");
    }
    return;
  }

  if (firebaseControl.streamAvailable()) {
    Serial.println("=== CONTROL COMMAND RECEIVED ===");
    
    if (firebaseControl.dataType() == "json") {
      FirebaseJson json = firebaseControl.jsonObject();
      
      // طباعة البيانات المستلمة
      String jsonString;
      json.toString(jsonString, true);
      Serial.println("Received JSON: " + jsonString);
      
      bool commandExecuted = false;
      
      // قراءة وضع التحكم
      FirebaseJsonData modeData;
      if (json.get(modeData, "manual_mode")) {
        bool newManualMode = modeData.boolValue;
        Serial.printf("Current mode: %s, New mode: %s\n", 
                      manualMode ? "MANUAL" : "AUTO", 
                      newManualMode ? "MANUAL" : "AUTO");
        
        if (newManualMode != manualMode) {
          manualMode = newManualMode;
          Serial.printf(">>> CONTROL MODE CHANGED TO: %s <<<\n", manualMode ? "MANUAL" : "AUTO");
          commandExecuted = true;
        }
      }
      
      // قراءة أوامر التحكم اليدوي
      if (batteryVoltage > CRITICAL_LEVEL) {
        FirebaseJsonData relay1Data, relay2Data;
        
        if (json.get(relay1Data, "relay1_manual")) {
          bool newRelay1 = relay1Data.boolValue;
          if (newRelay1 != relay1Manual) {
            relay1Manual = newRelay1;
            Serial.printf(">>> RELAY 1 MANUAL COMMAND: %s <<<\n", relay1Manual ? "ON" : "OFF");
            commandExecuted = true;
            
            // Apply immediately if in manual mode
            if (manualMode) {
              relay1State = relay1Manual;
              digitalWrite(RELAY1_PIN, relay1State ? HIGH : LOW);
              Serial.printf(">>> RELAY 1 APPLIED IMMEDIATELY: %s <<<\n", relay1State ? "ON" : "OFF");
            }
          }
        }
        
        if (json.get(relay2Data, "relay2_manual")) {
          bool newRelay2 = relay2Data.boolValue;
          if (newRelay2 != relay2Manual) {
            relay2Manual = newRelay2;
            Serial.printf(">>> RELAY 2 MANUAL COMMAND: %s <<<\n", relay2Manual ? "ON" : "OFF");
            commandExecuted = true;
            
            // Apply immediately if in manual mode
            if (manualMode) {
              relay2State = relay2Manual;
              digitalWrite(RELAY2_PIN, relay2State ? HIGH : LOW);
              Serial.printf(">>> RELAY 2 APPLIED IMMEDIATELY: %s <<<\n", relay2State ? "ON" : "OFF");
            }
          }
        }
      } else {
        Serial.println("MANUAL CONTROL BLOCKED - BATTERY CRITICAL!");
      }
      
      if (commandExecuted) {
        Serial.println(">>> COMMANDS RECEIVED AND APPLIED <<<");
        
        // Update Firebase immediately with new state
        FirebaseJson statusJson;
        statusJson.set("voltage", String(batteryVoltage, 2));
        statusJson.set("percentage", String(batteryPercentage, 1));
        statusJson.set("relay1_status", relay1State);
        statusJson.set("relay2_status", relay2State);
        statusJson.set("manual_mode", manualMode);
        statusJson.set("immediate_update", millis());
        
        if (Firebase.setJSON(firebaseData, "/battery_monitor/current", statusJson)) {
          Serial.println("Firebase updated immediately after command");
        }
      }
    }
    Serial.println("=== END CONTROL COMMAND ===");
  }
}

void manageAlerts() {
  if (alertActive && (millis() - alertStartTime < ALERT_DURATION)) {
    digitalWrite(BUZZER_PIN, (millis() / 500) % 2);
  } else {
    digitalWrite(BUZZER_PIN, LOW);
  }
}


void initializeControlState() {
  FirebaseJson json;
  json.set("manual_mode", false);
  json.set("relay1_manual", true);
  json.set("relay2_manual", true);
  json.set("last_update", 0);
  
  if (Firebase.setJSON(firebaseData, "/battery_monitor/control", json)) {
    Serial.println("Control state initialized in Firebase");
  } else {
    Serial.println("Failed to initialize control state: " + firebaseData.errorReason());
  }
}

void updateControlModeInFirebase() {
  FirebaseJson json;
  json.set("manual_mode", manualMode);
  json.set("last_update", millis());
  
  if (Firebase.updateNode(firebaseData, "/battery_monitor/control", json)) {
    Serial.println("Control mode updated in Firebase");
  } else {
    Serial.println("Failed to update control mode: " + firebaseData.errorReason());
  }
}

