#pragma once
#include <string>
#include <vector>
#include <cstdint>

struct CastDeviceInfo {
    std::string id;           // UUID o nombre de instancia mDNS
    std::string friendlyName; // Ej: "Q-Series Soundbar"
    std::string ip;           // IP local, ej: "192.168.1.50"
    uint16_t port = 8009;     // Puerto CastV2 por defecto

    bool operator==(const CastDeviceInfo& other) const {
        return id == other.id;
    }
};
