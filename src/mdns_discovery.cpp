#include "mdns_discovery.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windns.h>
#include <algorithm>

static std::string WideToUtf8(const std::wstring& wstr) {
    if (wstr.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string res(size - 1, 0);
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &res[0], size, nullptr, nullptr);
    return res;
}

static std::string ExtractFriendlyName(PDNS_SERVICE_INSTANCE pInst) {
    for (DWORD i = 0; i < pInst->dwPropertyCount; ++i) {
        if (pInst->keys[i] && _wcsicmp(pInst->keys[i], L"fn") == 0 && pInst->values[i]) {
            return WideToUtf8(pInst->values[i]);
        }
    }
    std::string full = WideToUtf8(pInst->pszInstanceName ? pInst->pszInstanceName : L"Chromecast");
    auto pos = full.find("._googlecast");
    return (pos != std::string::npos) ? full.substr(0, pos) : full;
}

static VOID WINAPI OnResolveComplete(DWORD Status, PVOID pQueryContext, PDNS_SERVICE_INSTANCE pInstance) {
    if (Status == ERROR_SUCCESS && pInstance) {
        std::string ipStr;
        if (pInstance->ip4Address) {
            char buf[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, pInstance->ip4Address, buf, sizeof(buf));
            ipStr = buf;
        }
        if (!ipStr.empty()) {
            std::string instName = WideToUtf8(pInstance->pszInstanceName ? pInstance->pszInstanceName : L"");
            std::string friendly = ExtractFriendlyName(pInstance);
            MdnsDiscovery::Instance().OnServiceResolved(instName, friendly, ipStr, pInstance->wPort);
        }
        DnsServiceFreeInstance(pInstance);
    }
}

static VOID WINAPI OnBrowseCallback(DWORD Status, PVOID pQueryContext, PDNS_RECORD pDnsRecord) {
    if (Status == ERROR_SUCCESS && pDnsRecord) {
        for (PDNS_RECORD rec = pDnsRecord; rec != nullptr; rec = rec->pNext) {
            if (rec->wType == DNS_TYPE_PTR && rec->Data.PTR.pNameHost) {
                DNS_SERVICE_RESOLVE_REQUEST req = {};
                req.Version = DNS_QUERY_REQUEST_VERSION1;
                req.InterfaceIndex = 0;
                req.QueryName = rec->Data.PTR.pNameHost;
                req.pResolveCompletionCallback = OnResolveComplete;
                req.pQueryContext = nullptr;

                DNS_SERVICE_CANCEL cancel = {};
                DnsServiceResolve(&req, &cancel);
            }
        }
        DnsRecordListFree(pDnsRecord, DnsFreeRecordList);
    }
}

MdnsDiscovery& MdnsDiscovery::Instance() {
    static MdnsDiscovery inst;
    return inst;
}

MdnsDiscovery::~MdnsDiscovery() {
    Stop();
}

void MdnsDiscovery::Start() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_running) return;

    DNS_SERVICE_BROWSE_REQUEST req = {};
    req.Version = DNS_QUERY_REQUEST_VERSION1;
    req.InterfaceIndex = 0;
    req.QueryName = L"_googlecast._tcp.local";
    req.pBrowseCallback = OnBrowseCallback;
    req.pQueryContext = this;

    auto* cancel = new DNS_SERVICE_CANCEL();
    if (DnsServiceBrowse(&req, cancel) == DNS_REQUEST_PENDING) {
        m_cancelHandle = cancel;
        m_running = true;
    } else {
        delete cancel;
    }
}

void MdnsDiscovery::Stop() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_running && m_cancelHandle) {
        auto* cancel = static_cast<PDNS_SERVICE_CANCEL>(m_cancelHandle);
        DnsServiceBrowseCancel(cancel);
        delete cancel;
        m_cancelHandle = nullptr;
        m_running = false;
    }
}

void MdnsDiscovery::OnServiceResolved(const std::string& instanceName, const std::string& friendlyName, const std::string& ip, uint16_t port) {
    std::lock_guard<std::mutex> lock(m_mutex);
    CastDeviceInfo info{ instanceName, friendlyName, ip, port };
    auto it = std::find(m_devices.begin(), m_devices.end(), info);
    if (it != m_devices.end()) {
        *it = info;
    } else {
        m_devices.push_back(info);
    }
}

std::vector<CastDeviceInfo> MdnsDiscovery::GetDevices() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_devices;
}

bool MdnsDiscovery::FindDeviceById(const std::string& id, CastDeviceInfo& outDevice) {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (const auto& d : m_devices) {
        if (d.id == id) {
            outDevice = d;
            return true;
        }
    }
    return false;
}
