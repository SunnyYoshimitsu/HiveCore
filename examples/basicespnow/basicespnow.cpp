#include <Arduino.h>
#if defined ESP32
#include <WiFi.h>
#include <esp_wifi.h>
#else
#error "Unsupported platform"
#endif
#include <QuickEspNow.h>

// Mesh Packet Structure
struct MeshPacket {
    uint8_t targetMac[6];    // The ultimate destination
    uint8_t sourceMac[6];    // The original sender
    uint32_t msgId;          // Unique ID to prevent loops/duplicates
    uint8_t ttl;             // Time To Live (max hops, e.g., 5)
    char payload[200];       // Your actual data
};

// Global variables
uint8_t myMac[6];
uint32_t nextMsgId = 0;

// Duplicate prevention: keep last 20 msgIds
#define DUP_TABLE_SIZE 20
uint32_t dupTable[DUP_TABLE_SIZE];
int dupIndex = 0;

static const String msg = "Hello ESP-NOW!";

// Function prototypes
bool alreadyProcessed(uint32_t msgId);
void addToDupTable(uint32_t msgId);
void processMyData(const char* data);

void dataReceived(uint8_t* address, uint8_t* data, uint8_t len, signed int rssi, bool broadcast) {
    if (len < sizeof(MeshPacket)) return; // Invalid packet

    MeshPacket* packet = (MeshPacket*)data;

    // 1. DEDUPLICATION: Check if we've seen this msgId recently
    if (alreadyProcessed(packet->msgId)) {
        Serial.println("Duplicate message ignored");
        return;
    }
    addToDupTable(packet->msgId);

    // 2. IS IT FOR ME?
    if (memcmp(packet->targetMac, myMac, 6) == 0) {
        Serial.printf("Message for me from ");
        Serial.printf(MACSTR ": ", MAC2STR(packet->sourceMac));
        processMyData(packet->payload);
        return;
    }

    // 3. FORWARDING (The "Mesh" Part)
    if (packet->ttl > 0) {
        packet->ttl--; // Decrease hops remaining
        // Re-broadcast so neighbors can pick it up
        if (!quickEspNow.send(ESPNOW_BROADCAST_ADDRESS, (uint8_t*)packet, sizeof(MeshPacket))) {
            Serial.println("Forwarded message");
        } else {
            Serial.println("Failed to forward message");
        }
    } else {
        Serial.println("TTL expired, dropping message");
    }
}

bool alreadyProcessed(uint32_t msgId) {
    for (int i = 0; i < DUP_TABLE_SIZE; i++) {
        if (dupTable[i] == msgId) return true;
    }
    return false;
}

void addToDupTable(uint32_t msgId) {
    dupTable[dupIndex] = msgId;
    dupIndex = (dupIndex + 1) % DUP_TABLE_SIZE;
}

void processMyData(const char* data) {
    Serial.printf("Received: %s\n", data);
}

void setup() {
    Serial.begin(115200);
    WiFi.mode(WIFI_MODE_STA);
    WiFi.disconnect(false, true);
    WiFi.macAddress(myMac);
    Serial.printf("Connected to %s in channel %d\n", WiFi.SSID().c_str(), WiFi.channel());
    Serial.printf("IP address: %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("MAC address: %s\n", WiFi.macAddress().c_str());
    quickEspNow.onDataRcvd(dataReceived);
    quickEspNow.setWiFiBandwidth(WIFI_IF_STA, WIFI_BW_HT20);
    quickEspNow.begin(1);

    // Initialize duplicate table
    memset(dupTable, 0, sizeof(dupTable));
}

void loop() {
    static unsigned int counter = 0;

    // Create mesh packet
    MeshPacket packet;
    memset(packet.targetMac, 0xFF, 6); // Broadcast to all
    memcpy(packet.sourceMac, myMac, 6);
    packet.msgId = nextMsgId++;
    packet.ttl = 5; // Max 5 hops

    String message = String(msg) + " " + String(counter++);
    strncpy(packet.payload, message.c_str(), sizeof(packet.payload) - 1);
    packet.payload[sizeof(packet.payload) - 1] = '\0';

    if (!quickEspNow.send(ESPNOW_BROADCAST_ADDRESS, (uint8_t*)&packet, sizeof(MeshPacket))) {
        Serial.println(">>>>>>>>>>> Mesh message sent");
    } else {
        Serial.println(">>>>>>>>>>> Mesh message not sent");
    }

    delay(2000);
}

