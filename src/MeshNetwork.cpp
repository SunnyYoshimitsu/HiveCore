#include "MeshNetwork.h"

MeshNetwork::MeshNetwork() {
    memset(dupTable, 0, sizeof(dupTable));
    lastActivity = millis();
}

void MeshNetwork::setMac(uint8_t* mac) {
    memcpy(myMac, mac, 6);
}

void MeshNetwork::dataReceived(uint8_t* address, uint8_t* data, uint8_t len, signed int rssi, bool broadcast) {
    if (len < sizeof(MeshPacket)) return; // Invalid packet

    MeshPacket* packet = (MeshPacket*)data;
    packets_received++;

    Serial.printf("Received packet type %d from ", packet->type);
    printMac(address);
    Serial.println();

    // Update neighbor
    updateNeighbor(address, rssi);

    // 1. DEDUPLICATION: Check if we've seen this msgId recently
    if (alreadyProcessed(packet->msgId)) {
        duplicates_dropped++;
        if (sniffMode) {
            Serial.printf("Sniff: Duplicate msgId %u ignored\n", packet->msgId);
        }
        return;
    }
    addToDupTable(packet->msgId);

    if (sniffMode) {
        Serial.printf("Sniff: Type=%d, From=", packet->type);
        printMac(packet->sourceMac);
        Serial.printf(", To=");
        printMac(packet->targetMac);
        Serial.printf(", TTL=%d, Hops=%d\n", packet->ttl, packet->hop_count);
    }

    // Special handling for broadcast requests
    if (packet->type == 7) { // stats_request - respond regardless of target
        lastActivity = millis();
        Serial.println("Processing stats request, sending response");
        MeshPacket resp;
        resp.type = 8; // stats_response
        memcpy(resp.targetMac, packet->sourceMac, 6);
        memcpy(resp.sourceMac, myMac, 6);
        resp.msgId = nextMsgId++;
        resp.ttl = 5;
        resp.hop_count = 0;
        sprintf(resp.payload, "heap:%u,min:%u,flash:%u,free:%u,cpu:%u,uptime:%lu,rx:%u,tx:%u,drop:%u",
            ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getFlashChipSize(), ESP.getFreeSketchSpace(),
            ESP.getCpuFreqMHz(), millis(), packets_received, packets_forwarded, packets_dropped);
        Serial.printf("Sending stats response to ");
        printMac(resp.targetMac);
        Serial.println();
        quickEspNow.send(resp.targetMac, (uint8_t*)&resp, sizeof(MeshPacket));
    }

    // Collect stats responses if collecting
    if (packet->type == 8 && collectingStats) {
        // Keep collection quiet unless sniffMode is on
        if (sniffMode) {
            Serial.println("Collecting stats response");
            Serial.printf("Collecting stats from ");
            printMac(packet->sourceMac);
            Serial.printf(", payload: %s\n", packet->payload);
        }
        uint32_t heap, minheap, flash, free, cpu, uptime, rx, tx, drop;
        if (sscanf(packet->payload, "heap:%u,min:%u,flash:%u,free:%u,cpu:%u,uptime:%lu,rx:%u,tx:%u,drop:%u",
            &heap, &minheap, &flash, &free, &cpu, &uptime, &rx, &tx, &drop) == 9) {
            Stats s = {heap, minheap, flash, free, cpu, uptime, rx, tx, drop};
            portENTER_CRITICAL(&statsMux);
            if (collectedCount < MAX_COLLECTED_STATS) {
                collectedStatsArr[collectedCount++] = s;
                if (sniffMode) Serial.println("Collected remote stats");
            } else {
                if (sniffMode) Serial.println("Collected stats array full");
            }
            portEXIT_CRITICAL(&statsMux);
        } else {
            if (sniffMode) Serial.println("Failed to parse remote stats");
        }
    }

    // 2. IS IT FOR ME?
    if (memcmp(packet->targetMac, myMac, 6) == 0) {
        // Process message
        switch (packet->type) {
            case 0: // data
                Serial.printf("Received data: %s from ", packet->payload);
                printMac(packet->sourceMac);
                Serial.println();
                break;
            case 1: // hello
                // Already updated neighbor
                break;
            case 2: // route update
                // Update routes from the message
                break;
            case 3: // ping
                // Send pong back
                {
                    MeshPacket pong;
                    pong.type = 4; // pong
                    memcpy(pong.targetMac, packet->sourceMac, 6);
                    memcpy(pong.sourceMac, myMac, 6);
                    pong.msgId = nextMsgId++;
                    pong.ttl = 5;
                    pong.hop_count = 0;
                    strcpy(pong.payload, packet->payload); // Copy ping data
                    quickEspNow.send(ESPNOW_BROADCAST_ADDRESS, (uint8_t*)&pong, sizeof(MeshPacket));
                }
                break;
            case 4: // pong
                if (waitingForPing && strcmp(packet->payload, "ping") == 0) {
                    unsigned long rtt = millis() - pingStartTime;
                    Serial.printf("Pong received from ");
                    printMac(packet->sourceMac);
                    Serial.printf(" RTT: %lu ms\n", rtt);
                    waitingForPing = false;
                }
                break;
            case 5: // scan
                lastActivity = millis();
                Serial.println("Processing scan packet, sending reply");
                // Reply to scan
                {
                    MeshPacket reply;
                    reply.type = 6; // scan_reply
                    memcpy(reply.targetMac, packet->sourceMac, 6);
                    memcpy(reply.sourceMac, myMac, 6);
                    reply.msgId = nextMsgId++;
                    reply.ttl = 5;
                    reply.hop_count = 0;
                    strcpy(reply.payload, "scan_reply");
                    Serial.printf("Sending scan reply to ");
                    printMac(reply.targetMac);
                    Serial.println();
                    quickEspNow.send(reply.targetMac, (uint8_t*)&reply, sizeof(MeshPacket));
                }
                break;
            case 6: // scan_reply
                Serial.println("Processing scan reply");
                addKnownNode(packet->sourceMac, packet->hop_count + 1);
                Serial.printf("Discovered node: ");
                printMac(packet->sourceMac);
                Serial.println();
                break;
            case 8: // stats_response
                // When running aggregated collection, keep responses quiet (they are being collected separately).
                if (!collectingStats) {
                    Serial.println("Processing stats response");
                    Serial.printf("Stats response target: ");
                    printMac(packet->targetMac);
                    Serial.printf(" myMac: ");
                    printMac(myMac);
                    Serial.println();
                    if (memcmp(packet->targetMac, myMac, 6) == 0) {
                        Serial.printf("Stats from ");
                        printMac(packet->sourceMac);
                        Serial.println(":");
                        uint32_t heap, minheap, flash, free, cpu, uptime, rx, tx, drop;
                        if (sscanf(packet->payload, "heap:%u,min:%u,flash:%u,free:%u,cpu:%u,uptime:%lu,rx:%u,tx:%u,drop:%u",
                            &heap, &minheap, &flash, &free, &cpu, &uptime, &rx, &tx, &drop) == 9) {
                            Serial.print("  Free Heap: ");
                            Serial.print(heap);
                            Serial.println(" bytes");
                            Serial.print("  Min Free Heap: ");
                            Serial.print(minheap);
                            Serial.println(" bytes");
                            Serial.print("  Flash Size: ");
                            Serial.print(flash);
                            Serial.println(" bytes");
                            Serial.print("  Free Sketch Space: ");
                            Serial.print(free);
                            Serial.println(" bytes");
                            Serial.print("  CPU Freq: ");
                            Serial.print(cpu);
                            Serial.println(" MHz");
                            Serial.print("  Uptime: ");
                            Serial.print(uptime);
                            Serial.println(" ms");
                            Serial.print("  Packets RX: ");
                            Serial.println(rx);
                            Serial.print("  Packets Forwarded: ");
                            Serial.println(tx);
                            Serial.print("  Packets Dropped: ");
                            Serial.println(drop);
                        } else {
                            Serial.println("  Failed to parse stats");
                        }
                    }
                }
                break;
        }
    } else {
        // 3. FORWARDING (The "Mesh" Part)
        if (packet->ttl > 0) {
            packet->ttl--; // Decrease hops remaining
            packet->hop_count++;
            // Check if target is a direct neighbor for unicast forwarding
            bool is_neighbor = false;
            for (int i = 0; i < neighbor_count; i++) {
                if (memcmp(neighbors[i].mac, packet->targetMac, 6) == 0) {
                    is_neighbor = true;
                    break;
                }
            }
            uint8_t* send_to = is_neighbor ? packet->targetMac : ESPNOW_BROADCAST_ADDRESS;
            if (quickEspNow.send(send_to, (uint8_t*)packet, sizeof(MeshPacket))) {
                packets_forwarded++;
                if (sniffMode) Serial.printf("Forwarded message %s\n", is_neighbor ? "unicast" : "broadcast");
            } else {
                if (sniffMode) Serial.println("Failed to forward message");
            }
        } else {
            packets_dropped++;
            if (sniffMode) Serial.println("TTL expired, dropping message");
        }
    }
}

bool MeshNetwork::alreadyProcessed(uint32_t msgId) {
    for (int i = 0; i < DUP_TABLE_SIZE; i++) {
        if (dupTable[i] == msgId) return true;
    }
    return false;
}

void MeshNetwork::addToDupTable(uint32_t msgId) {
    dupTable[dupIndex] = msgId;
    dupIndex = (dupIndex + 1) % DUP_TABLE_SIZE;
}

void MeshNetwork::processMyData(const char* data) {
    Serial.printf("Received: %s\n", data);
}

void MeshNetwork::updateNeighbor(uint8_t* mac, signed int rssi) {
    for (int i = 0; i < neighbor_count; i++) {
        if (memcmp(neighbors[i].mac, mac, 6) == 0) {
            neighbors[i].rssi = rssi;
            neighbors[i].last_seen = millis();
            return;
        }
    }
    if (neighbor_count < MAX_NEIGHBORS) {
        memcpy(neighbors[neighbor_count].mac, mac, 6);
        neighbors[neighbor_count].rssi = rssi;
        neighbors[neighbor_count].last_seen = millis();
        neighbor_count++;
        Serial.printf("New neighbor: ");
        printMac(mac);
        Serial.println();
    }
}

void MeshNetwork::printLocalStats() {
    Serial.printf("Stats from ");
    printMac(myMac);
    Serial.println(" (local):");
    Serial.print("  Free Heap: ");
    Serial.print(ESP.getFreeHeap());
    Serial.println(" bytes");
    Serial.print("  Min Free Heap: ");
    Serial.print(ESP.getMinFreeHeap());
    Serial.println(" bytes");
    Serial.print("  Flash Size: ");
    Serial.print(ESP.getFlashChipSize());
    Serial.println(" bytes");
    Serial.print("  Free Sketch Space: ");
    Serial.print(ESP.getFreeSketchSpace());
    Serial.println(" bytes");
    Serial.print("  CPU Freq: ");
    Serial.print(ESP.getCpuFreqMHz());
    Serial.println(" MHz");
    Serial.print("  Uptime: ");
    Serial.print(millis());
    Serial.println(" ms");
    Serial.print("  Packets RX: ");
    Serial.println(packets_received);
    Serial.print("  Packets Forwarded: ");
    Serial.println(packets_forwarded);
    Serial.print("  Packets Dropped: ");
    Serial.println(packets_dropped);
}

void MeshNetwork::addKnownNode(uint8_t* mac, uint8_t hop_count) {
    unsigned long now = millis();
    for (int i = 0; i < known_node_count; i++) {
        if (memcmp(known_nodes[i].mac, mac, 6) == 0) {
            known_nodes[i].last_seen = now;
            known_nodes[i].active = true;
            known_nodes[i].distance = hop_count; // update distance
            return;
        }
    }
    if (known_node_count < MAX_KNOWN_NODES) {
        memcpy(known_nodes[known_node_count].mac, mac, 6);
        known_nodes[known_node_count].last_seen = now;
        known_nodes[known_node_count].active = true;
        known_nodes[known_node_count].distance = hop_count;
        known_node_count++;
    }
}

void MeshNetwork::printMac(uint8_t* mac) {
    Serial.printf("%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

uint8_t MeshNetwork::getDistance(uint8_t* mac) {
    for (int i = 0; i < known_node_count; i++) {
        if (memcmp(known_nodes[i].mac, mac, 6) == 0) {
            return known_nodes[i].distance;
        }
    }
    return 5; // default max hops
}

void MeshNetwork::showMap() {
    Serial.printf("Known nodes count: %d\n", known_node_count);
    Serial.print("[GATEWAY] ");
    printMac(myMac);
    Serial.println();
    Serial.println("  |");

    for (int hop = 1; hop <= 5; hop++) {
        bool hasNodes = false;
        for (int i = 0; i < known_node_count; i++) {
            if (known_nodes[i].distance == hop) {
                if (!hasNodes) {
                    Serial.printf("  +-- [HOP %d]\n", hop);
                    hasNodes = true;
                }
                Serial.print("  |     |-- ");
                printMac(known_nodes[i].mac);
                Serial.println();
            }
        }
        if (hasNodes && hop < 5) {
            Serial.println("  |");
        }
    }
}

void MeshNetwork::sendPing(uint8_t* target) {
    MeshPacket ping;
    ping.type = 3; // ping
    memcpy(ping.targetMac, target, 6);
    memcpy(ping.sourceMac, myMac, 6);
    ping.msgId = nextMsgId++;
    ping.ttl = getDistance(target) + 1; // adaptive TTL
    ping.hop_count = 0;
    strcpy(ping.payload, "ping");
    pingStartTime = millis();
    waitingForPing = true;
    Serial.printf("Ping sent to ");
    printMac(target);
    Serial.println();
    quickEspNow.send(ESPNOW_BROADCAST_ADDRESS, (uint8_t*)&ping, sizeof(MeshPacket));
    delay(10); // Small delay to allow send to complete
}

void MeshNetwork::sendTrace(uint8_t* target) {
    // For simplicity, trace is similar to ping but with path tracking
    // In payload, we can accumulate path, but for now, just ping
    sendPing(target);
}

void MeshNetwork::sendScan() {
    // Mark all known nodes as inactive before scanning
    for (int i = 0; i < known_node_count; i++) {
        known_nodes[i].active = false;
    }

    MeshPacket scan;
    scan.type = 5; // scan
    memset(scan.targetMac, 0xFF, 6); // broadcast
    memcpy(scan.sourceMac, myMac, 6);
    scan.msgId = nextMsgId++;
    scan.ttl = 5;
    scan.hop_count = 0;
    strcpy(scan.payload, "scan");
    Serial.println("Sending scan packet to broadcast");
    quickEspNow.send(ESPNOW_BROADCAST_ADDRESS, (uint8_t*)&scan, sizeof(MeshPacket));
    delay(10); // Small delay after send
    // Silent for periodic scans
}

void MeshNetwork::sendStatsRequest(uint8_t* target) {
    MeshPacket req;
    req.type = 7; // stats_request
    memcpy(req.targetMac, target, 6);
    memcpy(req.sourceMac, myMac, 6);
    req.msgId = nextMsgId++;
    req.ttl = 5;
    req.hop_count = 0;
    strcpy(req.payload, "stats_request");
    Serial.printf("Sending stats request to ");
    printMac(target);
    Serial.println();
    quickEspNow.send(target, (uint8_t*)&req, sizeof(MeshPacket));
}

void MeshNetwork::processCommand(String command) {
    command.trim();
    if (command == "help" || command == "?") {
        showHelp();
    } else if (command == "nodes") {
        Serial.println("Neighbor Table:");
        for (int i = 0; i < neighbor_count; i++) {
            Serial.print("  ");
            printMac(neighbors[i].mac);
            Serial.print(" RSSI: ");
            Serial.print(neighbors[i].rssi);
            Serial.print(" dBm, Last seen: ");
            Serial.print(millis() - neighbors[i].last_seen);
            Serial.println(" ms ago");
        }
    } else if (command == "scan") {
        sendScan();
        delay(2000); // Wait for scan replies
    } else if (command.startsWith("ping ")) {
        String macStr = command.substring(5);
        uint8_t target[6];
        if (sscanf(macStr.c_str(), "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", 
                   &target[0], &target[1], &target[2], &target[3], &target[4], &target[5]) == 6) {
            sendPing(target);
        } else {
            Serial.println("Invalid MAC format. Use XX:XX:XX:XX:XX:XX");
        }
    } else if (command.startsWith("trace ")) {
        String macStr = command.substring(6);
        uint8_t target[6];
        if (sscanf(macStr.c_str(), "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", 
                   &target[0], &target[1], &target[2], &target[3], &target[4], &target[5]) == 6) {
            sendTrace(target);
        } else {
            Serial.println("Invalid MAC format. Use XX:XX:XX:XX:XX:XX");
        }
    } else if (command == "sniff") {
        sniffMode = !sniffMode;
        Serial.printf("Sniff mode %s\n", sniffMode ? "ON" : "OFF");
    } else if (command == "stats") {
        Serial.println("Local Mesh Statistics:");
        Serial.print("Packets Received: ");
        Serial.println(packets_received);
        Serial.print("Packets Forwarded: ");
        Serial.println(packets_forwarded);
        Serial.print("Duplicates Dropped: ");
        Serial.println(duplicates_dropped);
        Serial.print("Packets Dropped (TTL): ");
        Serial.println(packets_dropped);
    } else if (command == "sysstats") {
        sendStatsRequest(ESPNOW_BROADCAST_ADDRESS);
        printLocalStats();
    } else if (command.startsWith("sysstats ")) {
        String macStr = command.substring(9);
        uint8_t target[6];
        if (sscanf(macStr.c_str(), "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", 
                   &target[0], &target[1], &target[2], &target[3], &target[4], &target[5]) == 6) {
            if (memcmp(target, myMac, 6) == 0) {
                printLocalStats();
            } else {
                sendStatsRequest(target);
            }
        } else {
            Serial.println("Invalid MAC format. Use XX:XX:XX:XX:XX:XX");
        }
    } else if (command == "sysstats-a") {
        // Start collection (thread-safe)
        portENTER_CRITICAL(&statsMux);
        collectedCount = 0;
        collectingStats = true;
        portEXIT_CRITICAL(&statsMux);
        unsigned long collectStart = millis();

        sendStatsRequest(ESPNOW_BROADCAST_ADDRESS);
        // Add local stats (store in fixed array)
        Stats local = {ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getFlashChipSize(), ESP.getFreeSketchSpace(),
                       ESP.getCpuFreqMHz(), millis(), packets_received, packets_forwarded, packets_dropped};
        portENTER_CRITICAL(&statsMux);
        if (collectedCount < MAX_COLLECTED_STATS) {
            collectedStatsArr[collectedCount++] = local;
        }
        portEXIT_CRITICAL(&statsMux);

        delay(3000); // Wait for responses

        // Stop collection
        portENTER_CRITICAL(&statsMux);
        collectingStats = false;
        int nodes = collectedCount;
        // Aggregate
        uint64_t totalHeap = 0, totalMinHeap = 0, totalFlash = 0, totalFree = 0, totalCpu = 0, totalUptime = 0, totalRx = 0, totalTx = 0, totalDrop = 0;
        for (int i = 0; i < nodes; i++) {
            Stats &s = collectedStatsArr[i];
            totalHeap += s.heap;
            totalMinHeap += s.minheap;
            totalFlash += s.flash;
            totalFree += s.free;
            totalCpu += s.cpu;
            totalUptime += s.uptime;
            totalRx += s.rx;
            totalTx += s.tx;
            totalDrop += s.drop;
        }
        portEXIT_CRITICAL(&statsMux);

        Serial.print("Nodes: ");
        Serial.println(nodes);
        Serial.print("Total Free Heap: ");
        Serial.print((uint32_t)totalHeap);
        Serial.println(" bytes");
        Serial.print("Total Min Free Heap: ");
        Serial.print((uint32_t)totalMinHeap);
        Serial.println(" bytes");
        Serial.print("Total Flash Size: ");
        Serial.print(totalFlash);
        Serial.println(" bytes");
        Serial.print("Total Free Sketch Space: ");
        Serial.print(totalFree);
        Serial.println(" bytes");
        Serial.print("Total CPU Freq: ");
        Serial.print(totalCpu);
        Serial.println(" MHz");
        Serial.print("Total Uptime: ");
        Serial.print(totalUptime);
        Serial.println(" ms");
        Serial.print("Total Packets RX: ");
        Serial.println(totalRx);
        Serial.print("Total Packets Forwarded: ");
        Serial.println(totalTx);
        Serial.print("Total Packets Dropped: ");
        Serial.println(totalDrop);
    } else if (command == "mymac") {
        Serial.print("My MAC: ");
        printMac(myMac);
        Serial.println();
    } else if (command == "map") {
        showMap();
    } else {
        Serial.println("Unknown command. Type 'help' for commands.");
    }
}

void MeshNetwork::showHelp() {
    Serial.println("Mesh Network CLI Commands:");
    Serial.println("  nodes      - Show neighbor table");
    Serial.println("  scan       - Discover all nodes in network");
    Serial.println("  ping <mac> - Ping a specific node (e.g., ping 24:58:7c:e2:cf:6c)");
    Serial.println("  trace <mac>- Trace route to a node");
    Serial.println("  sniff      - Toggle packet sniffing mode");
    Serial.println("  stats      - Show local mesh network statistics");
    Serial.println("  sysstats   - Show system stats for all nodes");
    Serial.println("  sysstats <mac> - Show system stats for specific node");
    Serial.println("  sysstats-a - Show aggregated system stats for all nodes");
    Serial.println("  mymac      - Show this node's MAC address");
    Serial.println("  map        - Show network topology map");
    Serial.println("  help       - Show this help");
}