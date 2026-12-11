#pragma once
#include <winsock2.h>
#include <cstdint>
#include <string>
#include <vector>
#include <deque>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>

class HttpStreamer {
public:
    HttpStreamer();
    ~HttpStreamer();

    bool Start(uint32_t sampleRate, uint16_t channels, uint16_t bitsPerSample, bool forceFlac = false);
    void Stop();
    void Flush();
    void PushPcmData(const uint8_t* data, size_t bytes);
    size_t GetBufferedBytes();

    std::string GetStreamUrl(const std::string& targetIp) const;
    std::string GetContentType() const { return m_useFlac ? "audio/flac" : "audio/wav"; }
    uint16_t GetPort() const { return m_port; }

private:
    void AcceptLoop();
    void HandleClient(SOCKET clientSock, uint32_t generation);
    void StreamWav(SOCKET clientSock, uint32_t generation);
    void StreamFlac(SOCKET clientSock, uint32_t generation);
    std::string GetLocalIpForTarget(const std::string& targetIp) const;

    SOCKET m_listenSock = INVALID_SOCKET;
    uint16_t m_port = 0;
    uint32_t m_sampleRate = 44100;
    uint16_t m_channels = 2;
    uint16_t m_bitsPerSample = 16;
    bool m_useFlac = false;

    std::atomic<bool> m_running{ false };
    std::atomic<uint32_t> m_streamGen{ 0 };
    std::thread m_acceptThread;

    std::mutex m_queueMutex;
    std::condition_variable m_queueCv;
    std::deque<std::vector<uint8_t>> m_chunks;
    size_t m_totalBuffered = 0;
};
