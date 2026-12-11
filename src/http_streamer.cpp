#include "http_streamer.h"
#include <FLAC/stream_encoder.h>
#include <ws2tcpip.h>
#include <cstdio>
#include <cstring>
#include <chrono>

HttpStreamer::HttpStreamer() {}

HttpStreamer::~HttpStreamer() {
    Stop();
}

bool HttpStreamer::Start(uint32_t sampleRate, uint16_t channels, uint16_t bitsPerSample, bool forceFlac) {
    Stop();
    m_sampleRate = sampleRate;
    m_channels = channels;
    m_bitsPerSample = bitsPerSample;
    m_useFlac = (bitsPerSample == 24) || forceFlac;
    m_streamGen++;

    m_listenSock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (m_listenSock == INVALID_SOCKET) return false;

    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = 0;

    if (bind(m_listenSock, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        closesocket(m_listenSock);
        m_listenSock = INVALID_SOCKET;
        return false;
    }

    int len = sizeof(addr);
    getsockname(m_listenSock, (sockaddr*)&addr, &len);
    m_port = ntohs(addr.sin_port);

    if (listen(m_listenSock, 4) == SOCKET_ERROR) {
        closesocket(m_listenSock);
        m_listenSock = INVALID_SOCKET;
        return false;
    }

    m_running = true;
    m_acceptThread = std::thread(&HttpStreamer::AcceptLoop, this);
    return true;
}

void HttpStreamer::Stop() {
    m_running = false;
    m_streamGen++;
    m_queueCv.notify_all();
    if (m_listenSock != INVALID_SOCKET) {
        closesocket(m_listenSock);
        m_listenSock = INVALID_SOCKET;
    }
    if (m_acceptThread.joinable()) {
        m_acceptThread.join();
    }
    Flush();
}

void HttpStreamer::Flush() {
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_chunks.clear();
    m_totalBuffered = 0;
    m_queueCv.notify_all();
}

void HttpStreamer::PushPcmData(const uint8_t* data, size_t bytes) {
    if (!m_running || bytes == 0) return;
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_chunks.emplace_back(data, data + bytes);
    m_totalBuffered += bytes;
    m_queueCv.notify_one();
}

size_t HttpStreamer::GetBufferedBytes() {
    std::lock_guard<std::mutex> lock(m_queueMutex);
    return m_totalBuffered;
}

std::string HttpStreamer::GetLocalIpForTarget(const std::string& targetIp) const {
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return "127.0.0.1";

    sockaddr_in dst = {};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(8009);
    inet_pton(AF_INET, targetIp.c_str(), &dst.sin_addr);

    connect(s, (sockaddr*)&dst, sizeof(dst));
    sockaddr_in local = {};
    int len = sizeof(local);
    getsockname(s, (sockaddr*)&local, &len);
    closesocket(s);

    char buf[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &local.sin_addr, buf, sizeof(buf));
    return buf;
}

std::string HttpStreamer::GetStreamUrl(const std::string& targetIp) const {
    const char* ext = m_useFlac ? "flac" : "wav";
    char url[256];
    snprintf(url, sizeof(url), "http://%s:%u/stream_%u.%s",
        GetLocalIpForTarget(targetIp).c_str(), m_port, m_streamGen.load(), ext);
    return url;
}
void HttpStreamer::AcceptLoop() {
    while (m_running) {
        SOCKET client = accept(m_listenSock, nullptr, nullptr);
        if (client == INVALID_SOCKET) break;
        uint32_t gen = m_streamGen.load();
        std::thread(&HttpStreamer::HandleClient, this, client, gen).detach();
    }
}

static bool SendAll(SOCKET s, const void* buf, size_t len) {
    const char* p = static_cast<const char*>(buf);
    while (len > 0) {
        int sent = send(s, p, static_cast<int>(len), 0);
        if (sent <= 0) return false;
        p += sent;
        len -= sent;
    }
    return true;
}

void HttpStreamer::HandleClient(SOCKET clientSock, uint32_t generation) {
    char reqBuf[2048] = {};
    recv(clientSock, reqBuf, sizeof(reqBuf) - 1, 0);

    if (m_useFlac) {
        StreamFlac(clientSock, generation);
    } else {
        StreamWav(clientSock, generation);
    }

    closesocket(clientSock);
}

void HttpStreamer::StreamWav(SOCKET clientSock, uint32_t generation) {
    const char* httpHdr =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: audio/wav\r\n"
        "Cache-Control: no-cache, no-store\r\n"
        "Connection: close\r\n\r\n";

    if (!SendAll(clientSock, httpHdr, strlen(httpHdr))) return;

    uint32_t byteRate = m_sampleRate * m_channels * 2;
    uint16_t blockAlign = m_channels * 2;
    uint32_t unknownSize = 0x7FFFFFF0;
    uint32_t fmtSize = 16;
    uint16_t audioFmt = 1;

    uint8_t wav[44] = {};
    memcpy(wav + 0, "RIFF", 4);
    memcpy(wav + 4, &unknownSize, 4);
    memcpy(wav + 8, "WAVEfmt ", 8);
    memcpy(wav + 16, &fmtSize, 4);
    memcpy(wav + 20, &audioFmt, 2);
    memcpy(wav + 22, &m_channels, 2);
    memcpy(wav + 24, &m_sampleRate, 4);
    memcpy(wav + 28, &byteRate, 4);
    memcpy(wav + 32, &blockAlign, 2);
    memcpy(wav + 34, &m_bitsPerSample, 2);
    memcpy(wav + 36, "data", 4);
    memcpy(wav + 40, &unknownSize, 4);

    if (!SendAll(clientSock, wav, sizeof(wav))) return;

    auto startTime = std::chrono::steady_clock::now();
    uint64_t totalBytesSent = 0;
    const uint64_t prebufferBytes = (static_cast<uint64_t>(byteRate) * 6) / 10;

    while (m_running && m_streamGen.load() == generation) {
        std::vector<uint8_t> chunk;
        {
            std::unique_lock<std::mutex> lock(m_queueMutex);
            m_queueCv.wait(lock, [this, generation] {
                return !m_chunks.empty() || !m_running || m_streamGen.load() != generation;
            });
            if (!m_running || m_streamGen.load() != generation) break;
            chunk = std::move(m_chunks.front());
            m_chunks.pop_front();
            m_totalBuffered -= chunk.size();
        }

        if (!SendAll(clientSock, chunk.data(), chunk.size())) break;
        totalBytesSent += chunk.size();

        if (totalBytesSent > prebufferBytes && byteRate > 0) {
            uint64_t effectiveBytes = totalBytesSent - prebufferBytes;
            auto expectedElapsed = std::chrono::microseconds((effectiveBytes * 1000000ULL) / byteRate);
            auto actualElapsed = std::chrono::steady_clock::now() - startTime;
            if (expectedElapsed > actualElapsed) {
                std::this_thread::sleep_for(expectedElapsed - actualElapsed);
            }
        }
    }
}
struct FlacSocketContext {
    SOCKET sock;
    bool ok;
};

static FLAC__StreamEncoderWriteStatus FlacWriteCb(
    const FLAC__StreamEncoder* /*encoder*/,
    const FLAC__byte buffer[],
    size_t bytes,
    uint32_t /*samples*/,
    uint32_t /*current_frame*/,
    void* client_data)
{
    auto* ctx = static_cast<FlacSocketContext*>(client_data);
    if (!ctx->ok || !SendAll(ctx->sock, buffer, bytes)) {
        ctx->ok = false;
        return FLAC__STREAM_ENCODER_WRITE_STATUS_FATAL_ERROR;
    }
    return FLAC__STREAM_ENCODER_WRITE_STATUS_OK;
}

void HttpStreamer::StreamFlac(SOCKET clientSock, uint32_t generation) {
    const char* httpHdr =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: audio/flac\r\n"
        "Cache-Control: no-cache, no-store\r\n"
        "Connection: close\r\n\r\n";

    if (!SendAll(clientSock, httpHdr, strlen(httpHdr))) return;

    FLAC__StreamEncoder* encoder = FLAC__stream_encoder_new();
    if (!encoder) return;

    FLAC__stream_encoder_set_channels(encoder, m_channels);
    FLAC__stream_encoder_set_bits_per_sample(encoder, m_bitsPerSample);
    FLAC__stream_encoder_set_sample_rate(encoder, m_sampleRate);
    FLAC__stream_encoder_set_compression_level(encoder, 1);
    FLAC__stream_encoder_set_blocksize(encoder, 2048);
    FLAC__stream_encoder_set_total_samples_estimate(encoder, 0);

    FlacSocketContext ctx{ clientSock, true };
    if (FLAC__stream_encoder_init_stream(encoder, FlacWriteCb, nullptr, nullptr, nullptr, &ctx)
        != FLAC__STREAM_ENCODER_INIT_STATUS_OK) {
        FLAC__stream_encoder_delete(encoder);
        return;
    }

    uint32_t bytesPerSample = m_bitsPerSample / 8;
    uint32_t pcmByteRate = m_sampleRate * m_channels * bytesPerSample;
    auto startTime = std::chrono::steady_clock::now();
    uint64_t totalPcmBytes = 0;
    const uint64_t prebufferBytes = (static_cast<uint64_t>(pcmByteRate) * 6) / 10;

    std::vector<FLAC__int32> flacSamples;

    while (m_running && m_streamGen.load() == generation && ctx.ok) {
        std::vector<uint8_t> chunk;
        {
            std::unique_lock<std::mutex> lock(m_queueMutex);
            m_queueCv.wait(lock, [this, generation] {
                return !m_chunks.empty() || !m_running || m_streamGen.load() != generation;
            });
            if (!m_running || m_streamGen.load() != generation) break;
            chunk = std::move(m_chunks.front());
            m_chunks.pop_front();
            m_totalBuffered -= chunk.size();
        }

        size_t numSamples = chunk.size() / bytesPerSample;
        if (numSamples == 0) continue;
        flacSamples.resize(numSamples);

        if (bytesPerSample == 3) {
            for (size_t i = 0; i < numSamples; ++i) {
                flacSamples[i] = static_cast<int32_t>(chunk[i * 3])
                               | (static_cast<int32_t>(chunk[i * 3 + 1]) << 8)
                               | (static_cast<int32_t>(static_cast<int8_t>(chunk[i * 3 + 2])) << 16);
            }
        } else {
            for (size_t i = 0; i < numSamples; ++i) {
                flacSamples[i] = static_cast<int16_t>(
                    static_cast<uint16_t>(chunk[i * 2]) |
                    (static_cast<uint16_t>(chunk[i * 2 + 1]) << 8));
            }
        }

        uint32_t frames = static_cast<uint32_t>(numSamples / m_channels);
        if (!FLAC__stream_encoder_process_interleaved(encoder, flacSamples.data(), frames) || !ctx.ok) {
            break;
        }

        totalPcmBytes += chunk.size();
        if (totalPcmBytes > prebufferBytes && pcmByteRate > 0) {
            uint64_t effectiveBytes = totalPcmBytes - prebufferBytes;
            auto expectedElapsed = std::chrono::microseconds((effectiveBytes * 1000000ULL) / pcmByteRate);
            auto actualElapsed = std::chrono::steady_clock::now() - startTime;
            if (expectedElapsed > actualElapsed) {
                std::this_thread::sleep_for(expectedElapsed - actualElapsed);
            }
        }
    }

    FLAC__stream_encoder_finish(encoder);
    FLAC__stream_encoder_delete(encoder);
}
