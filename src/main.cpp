#include <Arduino.h>
#if defined ESP32
#include <WiFi.h>
#include <esp_wifi.h>
#else
#error "Unsupported platform"
#endif
#include <QuickEspNow.h>
#include <vector>
#include "MeshNetwork.h"

// Global instance
static MeshNetwork mesh;

// Static callback wrapper
static void dataReceivedWrapper(uint8_t* address, uint8_t* data, uint8_t len, signed int rssi, bool broadcast) {
    mesh.dataReceived(address, data, len, rssi, broadcast);
}

// CLI variables
String inputBuffer = "";

// Periodic scan
unsigned long lastScan = 0;
unsigned long sendScanAt = 0;

// Function prototypes
void processCommand(String command);

void setup() {
    Serial.begin(115200);
    WiFi.mode(WIFI_MODE_STA);
    WiFi.disconnect(false, true);
    uint8_t myMac[6];
    WiFi.macAddress(myMac);
    mesh.setMac(myMac);
    Serial.printf("Mesh Node MAC: ");
    mesh.printMac(myMac);
    Serial.println();
    Serial.println("Type 'help' for commands.");
    Serial.print("> ");

    quickEspNow.onDataRcvd(dataReceivedWrapper);
    quickEspNow.setWiFiBandwidth(WIFI_IF_STA, WIFI_BW_HT20);
    quickEspNow.begin(1);

    // Initial scan
    lastScan = millis();
    mesh.sendScan();
}

void loop() {
    // Handle serial input
    while (Serial.available()) {
        char c = Serial.read();
        if (c == '\n' || c == '\r') {
            Serial.println(); // New line after command
            if (inputBuffer.length() > 0) {
                processCommand(inputBuffer);
                inputBuffer = "";
            }
            Serial.print("> "); // Prompt for next command
        } else if (c == '\b' || c == 127) { // Backspace
            if (inputBuffer.length() > 0) {
                inputBuffer.remove(inputBuffer.length() - 1);
                Serial.print("\b \b"); // Erase character
            }
        } else {
            inputBuffer += c;
            Serial.print(c); // Echo character
        }
    }

    // Watchdog: reboot if no scan activity for 10 minutes
    // Note: lastActivity is now in mesh class, but for simplicity, skip watchdog for now

    // Periodic scan every 30 seconds - disabled for now
    // if (millis() - lastScan > 30000) {
    //     sendScanAt = millis() + random(0, 2000);
    //     lastScan = millis();
    // }
    // if (sendScanAt > 0 && millis() > sendScanAt) {
    //     mesh.sendScan();
    //     sendScanAt = 0;
    // }

    // Clean old neighbors - this is in mesh class, but for simplicity, skip

    delay(10);
}

void processCommand(String command) {
    mesh.processCommand(command);
}