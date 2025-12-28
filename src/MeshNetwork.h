#ifndef MESH_NETWORK_H
#define MESH_NETWORK_H

#include <Arduino.h>
#include <QuickEspNow.h>
#include <vector>

// Mesh Packet Structure
struct MeshPacket {
    uint8_t type; // 0: data, 1: hello, 2: route update, 3: ping, 4: pong, 5: scan, 6: scan_reply, 7: stats_request, 8: stats_response
    uint8_t targetMac[6];    // The ultimate destination
    uint8_t sourceMac[6];    // The original sender
    uint32_t msgId;          // Unique ID to prevent loops/duplicates
    uint8_t ttl;             // Time To Live (max hops, e.g., 5)
    uint8_t hop_count;       // Current hop count
    char payload[200];       // Your actual data
};

// Neighbor table
#define MAX_NEIGHBORS 10
struct Neighbor {
    uint8_t mac[6];
    signed int rssi;
    unsigned long last_seen;
};

// Known nodes from scan
#define MAX_KNOWN_NODES 20
struct KnownNode {
    uint8_t mac[6];
    unsigned long last_seen;
    bool active;
    uint8_t distance; // hop count from scan
};

// Stats
struct Stats {
    uint32_t heap, minheap, flash, free, cpu, uptime, rx, tx, drop;
};

class MeshNetwork {
public:
    MeshNetwork();
    void setMac(uint8_t* mac);
    void dataReceived(uint8_t* address, uint8_t* data, uint8_t len, signed int rssi, bool broadcast);
    void sendPing(uint8_t* target);
    void sendTrace(uint8_t* target);
    void sendScan();
    void sendStatsRequest(uint8_t* target);
    void processCommand(String command);
    void showHelp();
    void showMap();
    void printLocalStats();
    void printMac(uint8_t* mac);
    uint8_t getDistance(uint8_t* mac);
    void updateNeighbor(uint8_t* mac, signed int rssi);
    void addKnownNode(uint8_t* mac, uint8_t hop_count = 0);
    bool alreadyProcessed(uint32_t msgId);
    void addToDupTable(uint32_t msgId);
    void processMyData(const char* data);

    // Stats
    uint32_t packets_received = 0;
    uint32_t packets_forwarded = 0;
    uint32_t duplicates_dropped = 0;
    uint32_t packets_dropped = 0;

    // CLI variables
    bool sniffMode = false;

    // Ping variables
    bool waitingForPing = false;
    unsigned long pingStartTime = 0;

    // Stats collection
    #define MAX_COLLECTED_STATS 32
    Stats collectedStatsArr[MAX_COLLECTED_STATS];
    volatile int collectedCount = 0;
    volatile bool collectingStats = false;
    portMUX_TYPE statsMux = portMUX_INITIALIZER_UNLOCKED;

private:
    uint8_t myMac[6];
    uint32_t nextMsgId = 0;

    // Watchdog
    unsigned long lastActivity = 0;

    // Duplicate prevention: keep last 20 msgIds
    #define DUP_TABLE_SIZE 20
    uint32_t dupTable[DUP_TABLE_SIZE];
    int dupIndex = 0;

    // Neighbor table
    Neighbor neighbors[MAX_NEIGHBORS];
    int neighbor_count = 0;

    // Known nodes from scan
    KnownNode known_nodes[MAX_KNOWN_NODES];
    int known_node_count = 0;

    // Ping variables
    uint32_t pingId = 0;

    // Trace variables
    uint32_t traceId = 0;
    bool waitingForTrace = false;
};

#endif // MESH_NETWORK_H