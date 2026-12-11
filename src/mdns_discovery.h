#pragma once
#include "chromecast_types.h"
#include <vector>
#include <mutex>

class MdnsDiscovery {
public:
    static MdnsDiscovery& Instance();

    void Start();
    void Stop();
    std::vector<CastDeviceInfo> GetDevices();
    bool FindDeviceById(const std::string& id, CastDeviceInfo& outDevice);

    // Callback interno llamado por Windows DNS API
    void OnServiceResolved(const std::string& instanceName, const std::string& friendlyName, const std::string& ip, uint16_t port);

private:
    MdnsDiscovery() = default;
    ~MdnsDiscovery();

    std::mutex m_mutex;
    std::vector<CastDeviceInfo> m_devices;
    bool m_running = false;
    void* m_cancelHandle = nullptr;
};
