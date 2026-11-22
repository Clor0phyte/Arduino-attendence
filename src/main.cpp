#include <SPI.h>
#include <MFRC522.h>
#include <WiFi.h>
#include <HTTPClient.h>

const char* ssid = "Intita";
const char* password = "INT2030ITA";
const char* serverUrl = "https://intita.com/api/v1/attendance/check-in";

#define SS_PIN 10
#define RST_PIN 5
#define BUZZER_PIN 4

#define GREEN_LED_PIN 6
#define RED_LED_PIN 7

MFRC522 mfrc522(SS_PIN, RST_PIN);

void setLeds(bool greenOn, bool redOn) {
  digitalWrite(GREEN_LED_PIN, greenOn ? HIGH : LOW);
  digitalWrite(RED_LED_PIN, redOn ? HIGH : LOW);
}

void setup() {
  Serial.begin(115200);
  delay(1000);

  pinMode(BUZZER_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);

  digitalWrite(BUZZER_PIN, LOW);
  setLeds(false, true);

  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    digitalWrite(RED_LED_PIN, HIGH);
    delay(250);
    digitalWrite(RED_LED_PIN, LOW);
    delay(250);
    Serial.print(".");
  }

  Serial.println();
  Serial.println("WiFi connected");
  Serial.println(WiFi.localIP());

  setLeds(true, false);
  delay(800);
  setLeds(false, false);

  SPI.begin(12, 13, 11, SS_PIN);
  mfrc522.PCD_Init();
  Serial.println("Ready to scan");
}

void loop() {
  if (WiFi.status() != WL_CONNECTED) {
    setLeds(false, true);
    return;
  }

  if (!mfrc522.PICC_IsNewCardPresent()) {
    return;
  }

  if (!mfrc522.PICC_ReadCardSerial()) {
    return;
  }

  String cardUid = "";
  for (byte i = 0; i < mfrc522.uid.size; i++) {
    char buf[3];
    sprintf(buf, "%02X", mfrc522.uid.uidByte[i]);
    cardUid += buf;
  }

  Serial.print("Card UID: ");
  Serial.println(cardUid);

  HTTPClient http;
  http.begin(serverUrl);
  http.addHeader("Accept", "application/json");
  http.addHeader("Content-Type", "application/json");

  String httpRequestData = "{\"card_uid\":\"" + cardUid + "\"}";
  int httpResponseCode = http.POST(httpRequestData);

  Serial.print("HTTP code: ");
  Serial.println(httpResponseCode);

  if (httpResponseCode == 200 || httpResponseCode == 201) {
    setLeds(true, false);
    digitalWrite(BUZZER_PIN, HIGH);
    delay(200);
    digitalWrite(BUZZER_PIN, LOW);
  } else {
    setLeds(false, true);
    for (int i = 0; i < 2; i++) {
      digitalWrite(BUZZER_PIN, HIGH);
      delay(100);
      digitalWrite(BUZZER_PIN, LOW);
      delay(100);
    }
  }

  http.end();

  mfrc522.PICC_HaltA();
  mfrc522.PCD_StopCrypto1();

  delay(2000);
  setLeds(false, false);
}