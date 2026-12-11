#pragma once
#include <string>
#include <cstdint>
#include <thread>
#include <atomic>
#include <mutex>
#include <functional>

enum class RemoteCommand {
    Pause,
    Play,
    Next,
    Previous
};

class CastClient {
public:
    CastClient();
    ~CastClient();

    bool Connect(const std::string& ip, uint16_t port = 8009);
    void Disconnect();

    bool LaunchAndLoad(const std::string& streamUrl,
                       const std::string& contentType,
                       const std::string& title = "",
                       const std::string& artist = "");

    void SendPause(bool pause);
    void SendStop();
    void SetVolume(float level0to1);
    void SetRemoteCallback(std::function<void(RemoteCommand)> cb);

private:
    bool PerformTlsHandshake(const std::string& host);
    bool SendTlsRaw(const void* data, size_t len);
    int RecvTlsRaw(void* buf, size_t len);

    bool SendCastMessage(const std::string& sourceId,
                         const std::string& destId,
                         const std::string& ns,
                         const std::string& payloadUtf8);
    void RecvLoop();
    void HeartbeatLoop();
    static std::string EscapeJson(const std::string& s);

    uintptr_t m_sock = ~uintptr_t(0);
    struct TlsState;
    TlsState* m_tls = nullptr;

    std::atomic<bool> m_connected{ false };
    std::atomic<int> m_reqId{ 1 };
    std::string m_transportId;
    int m_mediaSessionId = 0;

    std::mutex m_sendMutex;
    std::mutex m_stateMutex;
    std::function<void(RemoteCommand)> m_remoteCb;
    std::thread m_recvThread;
    std::thread m_hbThread;
};
