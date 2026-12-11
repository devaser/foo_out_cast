#ifndef SECURITY_WIN32
#define SECURITY_WIN32
#endif
#include "cast_client.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <sspi.h>
#include <security.h>
#include <schannel.h>
#include <vector>
#include <cstring>
#include <cstdio>
#include <chrono>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "secur32.lib")
#pragma comment(lib, "crypt32.lib")

struct CastClient::TlsState {
    CredHandle hCred{};
    CtxtHandle hCtx{};
    bool hasCred = false;
    bool hasCtx = false;
    SecPkgContext_StreamSizes sizes{};
    std::vector<uint8_t> encRecvBuf;
    std::vector<uint8_t> decRecvBuf;
};

static void WriteVarint(std::vector<uint8_t>& buf, uint64_t val) {
    while (val >= 0x80) {
        buf.push_back(static_cast<uint8_t>((val & 0x7F) | 0x80));
        val >>= 7;
    }
    buf.push_back(static_cast<uint8_t>(val));
}

static void WriteTag(std::vector<uint8_t>& buf, uint32_t field, uint32_t wireType) {
    WriteVarint(buf, (static_cast<uint64_t>(field) << 3) | wireType);
}

static void WriteStringField(std::vector<uint8_t>& buf, uint32_t field, const std::string& str) {
    WriteTag(buf, field, 2);
    WriteVarint(buf, str.size());
    buf.insert(buf.end(), str.begin(), str.end());
}

static void WriteVarintField(std::vector<uint8_t>& buf, uint32_t field, uint64_t val) {
    WriteTag(buf, field, 0);
    WriteVarint(buf, val);
}

static std::vector<uint8_t> EncodeCastMessage(const std::string& src,
                                              const std::string& dst,
                                              const std::string& ns,
                                              const std::string& json) {
    std::vector<uint8_t> msg;
    WriteVarintField(msg, 1, 0);
    WriteStringField(msg, 2, src);
    WriteStringField(msg, 3, dst);
    WriteStringField(msg, 4, ns);
    WriteVarintField(msg, 5, 0);
    WriteStringField(msg, 6, json);
    return msg;
}

static bool ReadVarint(const uint8_t* data, size_t len, size_t& pos, uint64_t& out) {
    out = 0;
    int shift = 0;
    while (pos < len) {
        uint8_t b = data[pos++];
        out |= static_cast<uint64_t>(b & 0x7F) << shift;
        if ((b & 0x80) == 0) return true;
        shift += 7;
        if (shift > 63) return false;
    }
    return false;
}

static std::string ExtractPayloadUtf8(const uint8_t* data, size_t len) {
    size_t pos = 0;
    while (pos < len) {
        uint64_t tag = 0;
        if (!ReadVarint(data, len, pos, tag)) break;
        uint32_t field = static_cast<uint32_t>(tag >> 3);
        uint32_t wire = static_cast<uint32_t>(tag & 7);
        if (wire == 0) {
            uint64_t v = 0;
            if (!ReadVarint(data, len, pos, v)) break;
        } else if (wire == 2) {
            uint64_t slen = 0;
            if (!ReadVarint(data, len, pos, slen)) break;
            if (pos + slen > len) break;
            if (field == 6) {
                return std::string(reinterpret_cast<const char*>(data + pos), static_cast<size_t>(slen));
            }
            pos += static_cast<size_t>(slen);
        } else {
            break;
        }
    }
    return "";
}

static std::string FindJsonString(const std::string& json, const std::string& key) {
    std::string pattern = "\"" + key + "\":\"";
    size_t p = json.find(pattern);
    if (p == std::string::npos) return "";
    p += pattern.size();
    size_t e = json.find('"', p);
    if (e == std::string::npos) return "";
    return json.substr(p, e - p);
}

static int FindJsonInt(const std::string& json, const std::string& key) {
    std::string pattern = "\"" + key + "\":";
    size_t p = json.find(pattern);
    if (p == std::string::npos) return 0;
    p += pattern.size();
    return atoi(json.c_str() + p);
}

std::string CastClient::EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c >= 0x20) out.push_back(static_cast<char>(c));
                break;
        }
    }
    return out;
}

CastClient::CastClient() {}

CastClient::~CastClient() {
    Disconnect();
}

void CastClient::SetRemoteCallback(std::function<void(RemoteCommand)> cb) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_remoteCb = std::move(cb);
}
static bool SendAllSocket(SOCKET s, const void* data, size_t len) {
    const char* p = static_cast<const char*>(data);
    size_t sent = 0;
    while (sent < len) {
        int n = send(s, p + sent, static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool CastClient::PerformTlsHandshake(const std::string& host) {
    m_tls = new TlsState();

    SCHANNEL_CRED sc{};
    sc.dwVersion = SCHANNEL_CRED_VERSION;
    sc.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION;

    TimeStamp ts{};
    SECURITY_STATUS ss = AcquireCredentialsHandleA(
        nullptr, const_cast<LPSTR>(UNISP_NAME_A), SECPKG_CRED_OUTBOUND,
        nullptr, &sc, nullptr, nullptr, &m_tls->hCred, &ts);
    if (ss != SEC_E_OK) return false;
    m_tls->hasCred = true;

    DWORD flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT |
                  ISC_REQ_CONFIDENTIALITY | ISC_REQ_EXTENDED_ERROR |
                  0x00000100 | ISC_REQ_STREAM;

    SecBuffer outBuf{ 0, SECBUFFER_TOKEN, nullptr };
    SecBufferDesc outDesc{ SECBUFFER_VERSION, 1, &outBuf };
    DWORD outFlags = 0;

    ss = InitializeSecurityContextA(
        &m_tls->hCred, nullptr, const_cast<LPSTR>(host.c_str()), flags,
        0, SECURITY_NATIVE_DREP, nullptr, 0, &m_tls->hCtx, &outDesc, &outFlags, &ts);
    if (ss != SEC_I_CONTINUE_NEEDED && ss != SEC_E_OK) return false;
    m_tls->hasCtx = true;

    SOCKET s = static_cast<SOCKET>(m_sock);
    if (outBuf.cbBuffer > 0 && outBuf.pvBuffer) {
        bool ok = SendAllSocket(s, outBuf.pvBuffer, outBuf.cbBuffer);
        FreeContextBuffer(outBuf.pvBuffer);
        if (!ok) return false;
    }

    std::vector<uint8_t> inRaw;
    while (ss == SEC_I_CONTINUE_NEEDED || ss == SEC_E_INCOMPLETE_MESSAGE) {
        char tmp[4096];
        int r = recv(s, tmp, sizeof(tmp), 0);
        if (r <= 0) return false;
        inRaw.insert(inRaw.end(), tmp, tmp + r);

        SecBuffer inBufs[2]{
            { static_cast<unsigned long>(inRaw.size()), SECBUFFER_TOKEN, inRaw.data() },
            { 0, SECBUFFER_EMPTY, nullptr }
        };
        SecBufferDesc inDesc{ SECBUFFER_VERSION, 2, inBufs };

        outBuf = { 0, SECBUFFER_TOKEN, nullptr };
        outDesc = { SECBUFFER_VERSION, 1, &outBuf };

        ss = InitializeSecurityContextA(
            &m_tls->hCred, &m_tls->hCtx, const_cast<LPSTR>(host.c_str()), flags,
            0, SECURITY_NATIVE_DREP, &inDesc, 0, nullptr, &outDesc, &outFlags, &ts);

        if (outBuf.cbBuffer > 0 && outBuf.pvBuffer) {
            bool ok = SendAllSocket(s, outBuf.pvBuffer, outBuf.cbBuffer);
            FreeContextBuffer(outBuf.pvBuffer);
            if (!ok) return false;
        }

        if (ss == SEC_E_INCOMPLETE_MESSAGE) {
            continue;
        }

        if (inBufs[1].BufferType == SECBUFFER_EXTRA && inBufs[1].cbBuffer > 0) {
            size_t extra = inBufs[1].cbBuffer;
            std::vector<uint8_t> rem(inRaw.end() - extra, inRaw.end());
            inRaw = std::move(rem);
        } else {
            inRaw.clear();
        }

        if (ss != SEC_E_OK && ss != SEC_I_CONTINUE_NEEDED) return false;
    }

    if (!inRaw.empty()) {
        m_tls->encRecvBuf = std::move(inRaw);
    }

    ss = QueryContextAttributesA(&m_tls->hCtx, SECPKG_ATTR_STREAM_SIZES, &m_tls->sizes);
    return ss == SEC_E_OK;
}

bool CastClient::SendTlsRaw(const void* data, size_t len) {
    if (!m_tls || !m_tls->hasCtx) return false;
    SOCKET s = static_cast<SOCKET>(m_sock);
    const uint8_t* p = static_cast<const uint8_t*>(data);
    size_t offset = 0;

    while (offset < len) {
        size_t chunk = len - offset;
        if (chunk > m_tls->sizes.cbMaximumMessage) chunk = m_tls->sizes.cbMaximumMessage;

        std::vector<uint8_t> pkt(m_tls->sizes.cbHeader + chunk + m_tls->sizes.cbTrailer);
        std::memcpy(pkt.data() + m_tls->sizes.cbHeader, p + offset, chunk);

        SecBuffer bufs[4]{
            { m_tls->sizes.cbHeader, SECBUFFER_STREAM_HEADER, pkt.data() },
            { static_cast<unsigned long>(chunk), SECBUFFER_DATA, pkt.data() + m_tls->sizes.cbHeader },
            { m_tls->sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, pkt.data() + m_tls->sizes.cbHeader + chunk },
            { 0, SECBUFFER_EMPTY, nullptr }
        };
        SecBufferDesc desc{ SECBUFFER_VERSION, 4, bufs };

        if (EncryptMessage(&m_tls->hCtx, 0, &desc, 0) != SEC_E_OK) return false;
        size_t totalPkt = bufs[0].cbBuffer + bufs[1].cbBuffer + bufs[2].cbBuffer;
        if (!SendAllSocket(s, pkt.data(), totalPkt)) return false;
        offset += chunk;
    }
    return true;
}

int CastClient::RecvTlsRaw(void* outBuf, size_t outLen) {
    if (!m_tls || !m_tls->hasCtx) return -1;
    SOCKET s = static_cast<SOCKET>(m_sock);

    while (m_tls->decRecvBuf.empty()) {
        if (!m_tls->encRecvBuf.empty()) {
            SecBuffer bufs[4]{
                { static_cast<unsigned long>(m_tls->encRecvBuf.size()), SECBUFFER_DATA, m_tls->encRecvBuf.data() },
                { 0, SECBUFFER_EMPTY, nullptr },
                { 0, SECBUFFER_EMPTY, nullptr },
                { 0, SECBUFFER_EMPTY, nullptr }
            };
            SecBufferDesc desc{ SECBUFFER_VERSION, 4, bufs };
            SECURITY_STATUS ss = DecryptMessage(&m_tls->hCtx, &desc, 0, nullptr);
            if (ss == SEC_E_OK) {
                for (int i = 0; i < 4; ++i) {
                    if (bufs[i].BufferType == SECBUFFER_DATA && bufs[i].cbBuffer > 0) {
                        uint8_t* dp = static_cast<uint8_t*>(bufs[i].pvBuffer);
                        m_tls->decRecvBuf.insert(m_tls->decRecvBuf.end(), dp, dp + bufs[i].cbBuffer);
                    }
                }
                std::vector<uint8_t> extra;
                for (int i = 0; i < 4; ++i) {
                    if (bufs[i].BufferType == SECBUFFER_EXTRA && bufs[i].cbBuffer > 0) {
                        uint8_t* ep = static_cast<uint8_t*>(bufs[i].pvBuffer);
                        extra.assign(ep, ep + bufs[i].cbBuffer);
                    }
                }
                m_tls->encRecvBuf = std::move(extra);
                if (!m_tls->decRecvBuf.empty()) break;
            } else if (ss != SEC_E_INCOMPLETE_MESSAGE) {
                return -1;
            }
        }

        char tmp[4096];
        int r = recv(s, tmp, sizeof(tmp), 0);
        if (r <= 0) return -1;
        m_tls->encRecvBuf.insert(m_tls->encRecvBuf.end(), tmp, tmp + r);
    }

    size_t toCopy = (outLen < m_tls->decRecvBuf.size()) ? outLen : m_tls->decRecvBuf.size();
    std::memcpy(outBuf, m_tls->decRecvBuf.data(), toCopy);
    m_tls->decRecvBuf.erase(m_tls->decRecvBuf.begin(), m_tls->decRecvBuf.begin() + toCopy);
    return static_cast<int>(toCopy);
}
bool CastClient::Connect(const std::string& ip, uint16_t port) {
    Disconnect();

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
        closesocket(s);
        return false;
    }

    if (connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return false;
    }

    m_sock = static_cast<uintptr_t>(s);
    if (!PerformTlsHandshake(ip)) {
        Disconnect();
        return false;
    }

    m_connected = true;
    m_recvThread = std::thread(&CastClient::RecvLoop, this);
    m_hbThread = std::thread(&CastClient::HeartbeatLoop, this);

    SendCastMessage("sender-0", "receiver-0",
        "urn:x-cast:com.google.cast.tp.connection", "{\"type\":\"CONNECT\"}");

    return true;
}

void CastClient::Disconnect() {
    m_connected = false;
    if (m_sock != ~uintptr_t(0)) {
        closesocket(static_cast<SOCKET>(m_sock));
        m_sock = ~uintptr_t(0);
    }
    if (m_recvThread.joinable()) m_recvThread.join();
    if (m_hbThread.joinable()) m_hbThread.join();

    if (m_tls) {
        if (m_tls->hasCtx) DeleteSecurityContext(&m_tls->hCtx);
        if (m_tls->hasCred) FreeCredentialsHandle(&m_tls->hCred);
        delete m_tls;
        m_tls = nullptr;
    }
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_transportId.clear();
    m_mediaSessionId = 0;
}

bool CastClient::SendCastMessage(const std::string& sourceId,
                                 const std::string& destId,
                                 const std::string& ns,
                                 const std::string& payloadUtf8) {
    if (!m_connected) return false;

    std::vector<uint8_t> proto = EncodeCastMessage(sourceId, destId, ns, payloadUtf8);
    uint32_t lenBE = htonl(static_cast<uint32_t>(proto.size()));

    std::lock_guard<std::mutex> lock(m_sendMutex);
    if (!SendTlsRaw(&lenBE, 4)) return false;
    if (!SendTlsRaw(proto.data(), proto.size())) return false;
    return true;
}

void CastClient::HeartbeatLoop() {
    while (m_connected) {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        if (!m_connected) break;
        SendCastMessage("sender-0", "receiver-0",
            "urn:x-cast:com.google.cast.tp.heartbeat", "{\"type\":\"PING\"}");
    }
}

void CastClient::RecvLoop() {
    while (m_connected) {
        uint8_t lenBuf[4];
        size_t got = 0;
        while (got < 4) {
            int r = RecvTlsRaw(lenBuf + got, 4 - got);
            if (r <= 0) { m_connected = false; break; }
            got += static_cast<size_t>(r);
        }
        if (!m_connected) break;

        uint32_t lenBE = 0;
        std::memcpy(&lenBE, lenBuf, 4);
        uint32_t len = ntohl(lenBE);
        if (len == 0 || len > 1024 * 1024) break;

        std::vector<uint8_t> buf(len);
        size_t total = 0;
        while (total < len) {
            int n = RecvTlsRaw(buf.data() + total, len - total);
            if (n <= 0) { m_connected = false; break; }
            total += static_cast<size_t>(n);
        }
        if (!m_connected) break;

        std::string json = ExtractPayloadUtf8(buf.data(), buf.size());
        if (json.empty()) continue;

        if (json.find("\"PING\"") != std::string::npos) {
            SendCastMessage("sender-0", "receiver-0",
                "urn:x-cast:com.google.cast.tp.heartbeat", "{\"type\":\"PONG\"}");
        } else if (json.find("\"RECEIVER_STATUS\"") != std::string::npos) {
            std::string tid = FindJsonString(json, "transportId");
            if (!tid.empty()) {
                std::lock_guard<std::mutex> lock(m_stateMutex);
                m_transportId = tid;
            }
        } else if (json.find("\"MEDIA_STATUS\"") != std::string::npos) {
            int msid = FindJsonInt(json, "mediaSessionId");
            if (msid != 0) {
                std::lock_guard<std::mutex> lock(m_stateMutex);
                m_mediaSessionId = msid;
            }
        }
    }
}


bool CastClient::LaunchAndLoad(const std::string& streamUrl,
                               const std::string& contentType,
                               const std::string& title,
                               const std::string& artist) {
    if (!m_connected) return false;

    char launchJson[256];
    snprintf(launchJson, sizeof(launchJson),
        "{\"type\":\"LAUNCH\",\"appId\":\"CC1AD845\",\"requestId\":%d}", m_reqId++);
    SendCastMessage("sender-0", "receiver-0",
        "urn:x-cast:com.google.cast.receiver", launchJson);

    std::string tid;
    for (int i = 0; i < 40; ++i) {
        {
            std::lock_guard<std::mutex> lock(m_stateMutex);
            tid = m_transportId;
        }
        if (!tid.empty()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (tid.empty()) return false;

    SendCastMessage("sender-0", tid,
        "urn:x-cast:com.google.cast.tp.connection", "{\"type\":\"CONNECT\"}");

    std::string safeTitle = title.empty() ? "foobar2000" : EscapeJson(title);
    std::string safeArtist = artist.empty() ? "foobar2000" : EscapeJson(artist);
    std::string metaJson = ",\"metadata\":{\"metadataType\":3,\"title\":\"" + safeTitle +
                           "\",\"artist\":\"" + safeArtist +
                           "\",\"albumName\":\"" + safeTitle + "\"}";

    std::string loadJson =
        "{\"type\":\"LOAD\",\"requestId\":" + std::to_string(m_reqId++) +
        ",\"autoplay\":true,\"media\":{\"contentId\":\"" + streamUrl +
        "\",\"streamType\":\"LIVE\",\"contentType\":\"" + contentType + "\"" +
        metaJson + "}}";

    return SendCastMessage("sender-0", tid,
        "urn:x-cast:com.google.cast.media", loadJson);
}



void CastClient::SendPause(bool pause) {
    std::string tid;
    int msid = 0;
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        tid = m_transportId;
        msid = m_mediaSessionId;
    }
    if (tid.empty() || msid == 0) return;

    char buf[256];
    snprintf(buf, sizeof(buf),
        "{\"type\":\"%s\",\"mediaSessionId\":%d,\"requestId\":%d}",
        pause ? "PAUSE" : "PLAY", msid, m_reqId++);
    SendCastMessage("sender-0", tid, "urn:x-cast:com.google.cast.media", buf);
}

void CastClient::SendStop() {
    std::string tid;
    int msid = 0;
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        tid = m_transportId;
        msid = m_mediaSessionId;
    }
    if (tid.empty() || msid == 0) return;

    char buf[256];
    snprintf(buf, sizeof(buf),
        "{\"type\":\"STOP\",\"mediaSessionId\":%d,\"requestId\":%d}", msid, m_reqId++);
    SendCastMessage("sender-0", tid, "urn:x-cast:com.google.cast.media", buf);
}

void CastClient::SetVolume(float level0to1) {
    if (level0to1 < 0.0f) level0to1 = 0.0f;
    if (level0to1 > 1.0f) level0to1 = 1.0f;

    char buf[256];
    snprintf(buf, sizeof(buf),
        "{\"type\":\"SET_VOLUME\",\"volume\":{\"level\":%.3f},\"requestId\":%d}",
        level0to1, m_reqId++);
    SendCastMessage("sender-0", "receiver-0", "urn:x-cast:com.google.cast.receiver", buf);
}
