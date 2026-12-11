#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../foobar2000/SDK/foobar2000.h"
#include "mdns_discovery.h"
#include "http_streamer.h"
#include "cast_client.h"
#include "prefs.h"
#include <vector>
#include <cmath>
#include <algorithm>
#include <string>
#include <mutex>
#include <atomic>

static const GUID g_chromecast_guid_prefix =
{ 0x8f3a1c20, 0x9b4e, 0x4d12, { 0xa1, 0x77, 0x55, 0x33, 0x22, 0x11, 0x00, 0x99 } };

static GUID MakeDeviceGuid(const std::string& id) {
    GUID g = g_chromecast_guid_prefix;
    uint32_t h = 2166136261u;
    for (unsigned char c : id) {
        h ^= c;
        h *= 16777619u;
    }
    g.Data1 ^= h;
    g.Data2 ^= static_cast<uint16_t>(h & 0xFFFF);
    g.Data3 ^= static_cast<uint16_t>((h >> 16) & 0xFFFF);
    return g;
}

static std::mutex g_metaMutex;
static std::atomic<uint32_t> g_trackGen{ 0 };
static std::string g_currentTitle;
static std::string g_currentArtist;

class chromecast_play_callback : public play_callback_static {
public:
    unsigned get_flags() override {
        return flag_on_playback_new_track | flag_on_playback_dynamic_info_track;
    }

    void on_playback_new_track(metadb_handle_ptr track) override {
        UpdateTrackMeta(track);
    }

    void on_playback_dynamic_info_track(const file_info& info) override {
        {
            std::lock_guard<std::mutex> lock(g_metaMutex);
            const char* t = info.meta_get("TITLE", 0);
            const char* a = info.meta_get("ARTIST", 0);
            if (t) g_currentTitle = t;
            if (a) g_currentArtist = a;
        }
        g_trackGen++;
    }

    void on_playback_starting(play_control::t_track_command, bool) override {}
    void on_playback_stop(play_control::t_stop_reason) override {}
    void on_playback_seek(double) override {}
    void on_playback_pause(bool) override {}
    void on_playback_edited(metadb_handle_ptr) override {}
    void on_playback_dynamic_info(const file_info&) override {}
    void on_playback_time(double) override {}
    void on_volume_change(float) override {}

private:
    static void UpdateTrackMeta(metadb_handle_ptr track) {
        std::string title, artist;
        if (track.is_valid()) {
            file_info_impl info;
            if (track->get_info(info)) {
                const char* t = info.meta_get("TITLE", 0);
                const char* a = info.meta_get("ARTIST", 0);
                if (t) title = t;
                if (a) artist = a;
            }
            if (title.empty()) {
                pfc::string8 fn = pfc::string_filename(track->get_path());
                title = fn.c_str();
            }
        }
        {
            std::lock_guard<std::mutex> lock(g_metaMutex);
            g_currentTitle = std::move(title);
            g_currentArtist = std::move(artist);
        }
        g_trackGen++;
    }
};

static play_callback_static_factory_t<chromecast_play_callback> g_chromecast_play_cb;

static void GetCurrentTrackInfo(std::string& outTitle, std::string& outArtist) {
    outTitle.clear();
    outArtist.clear();
    if (!(bool)cfg_cast_send_metadata) return;

    std::lock_guard<std::mutex> lock(g_metaMutex);
    outTitle = g_currentTitle;
    outArtist = g_currentArtist;
}

class output_chromecast : public output_v4 {
public:
    output_chromecast(const GUID& device, double buffer_length, bool dither, t_uint32 bitdepth)
        : m_deviceGuid(device), m_dither(dither), m_bitdepth(bitdepth) {
        auto devices = MdnsDiscovery::Instance().GetDevices();
        for (const auto& d : devices) {
            if (MakeDeviceGuid(d.id) == device) {
                m_targetIp = d.ip;
                m_targetPort = d.port;
                break;
            }
        }

        m_cast.SetRemoteCallback([](RemoteCommand cmd) {
            fb2k::inMainThread([cmd]() {
                auto pc = playback_control::get();
                switch (cmd) {
                    case RemoteCommand::Pause:
                        if (!pc->is_paused()) pc->pause(true);
                        break;
                    case RemoteCommand::Play:
                        if (pc->is_paused()) pc->pause(false);
                        break;
                    case RemoteCommand::Next:
                        pc->next();
                        break;
                    case RemoteCommand::Previous:
                        pc->previous();
                        break;
                }
            });
        });
    }

    ~output_chromecast() {
        m_cast.SetRemoteCallback(nullptr);
        m_cast.SendStop();
        m_streamer.Stop();
        m_cast.Disconnect();
    }

    double get_latency() override {
        if (m_byteRate == 0) return 0.0;
        return static_cast<double>(m_streamer.GetBufferedBytes()) / static_cast<double>(m_byteRate);
    }
    void process_samples(const audio_chunk& chunk) override {
        uint32_t srcSr = chunk.get_sample_rate();
        uint32_t srcCh = chunk.get_channels();
        size_t srcFrames = chunk.get_sample_count();
        const audio_sample* srcData = chunk.get_data();
        if (srcFrames == 0 || srcCh == 0 || m_targetIp.empty()) return;

        int fmtMode = static_cast<int>(cfg_cast_format_mode.get_value());
        uint16_t bits = (m_bitdepth >= 24) ? 24 : 16;
        if (fmtMode == 2) bits = 16;
        bool forceFlac = (fmtMode == 1);

        uint32_t maxSr = static_cast<uint32_t>(cfg_cast_max_samplerate.get_value());
        uint32_t step = 1;
        if (maxSr > 0 && srcSr > maxSr) {
            step = (srcSr + maxSr - 1) / maxSr;
        }
        uint32_t outSr = srcSr / step;
        if (outSr == 0) outSr = 44100;

        bool doDownmix = (bool)cfg_cast_downmix_51;
        uint16_t outCh = (doDownmix && srcCh > 2) ? 2 : static_cast<uint16_t>(srcCh);
        if (outCh == 0) outCh = 2;

        if (!m_started || outSr != m_sampleRate || outCh != m_channels || bits != m_activeBits) {
            m_sampleRate = outSr;
            m_channels = outCh;
            m_activeBits = bits;
            m_byteRate = m_sampleRate * m_channels * (m_activeBits / 8);

            m_streamer.Stop();
            if (!m_streamer.Start(m_sampleRate, m_channels, m_activeBits, forceFlac)) return;

            if (!m_connected) {
                m_connected = m_cast.Connect(m_targetIp, m_targetPort);
            }
            if (m_connected) {
                std::string title, artist;
                GetCurrentTrackInfo(title, artist);
                std::string url = m_streamer.GetStreamUrl(m_targetIp);
                m_cast.LaunchAndLoad(url, m_streamer.GetContentType(), title, artist);
                m_lastTrackGen = g_trackGen.load();
            }
            m_started = true;
        }

        uint32_t curGen = g_trackGen.load();
        if (m_started && m_connected && curGen != m_lastTrackGen) {
            m_lastTrackGen = curGen;
            std::string title, artist;
            GetCurrentTrackInfo(title, artist);
            std::string url = m_streamer.GetStreamUrl(m_targetIp);
            m_cast.LaunchAndLoad(url, m_streamer.GetContentType(), title, artist);
        }

        size_t outFrames = srcFrames / step;
        if (outFrames == 0) return;

        size_t totalOutSamples = outFrames * m_channels;
        size_t bytesPerSample = m_activeBits / 8;
        std::vector<uint8_t> pcmBuf(totalOutSamples * bytesPerSample);

        for (size_t f = 0; f < outFrames; ++f) {
            size_t sf = f * step;
            for (uint16_t c = 0; c < m_channels; ++c) {
                double s = 0.0;
                if (doDownmix && srcCh > 2 && m_channels == 2) {
                    double fl = (srcCh > 0) ? srcData[sf * srcCh + 0] : 0.0;
                    double fr = (srcCh > 1) ? srcData[sf * srcCh + 1] : fl;
                    double fc = (srcCh > 2) ? srcData[sf * srcCh + 2] * 0.707 : 0.0;
                    double sl = (srcCh > 4) ? srcData[sf * srcCh + 4] * 0.707 : 0.0;
                    double sr = (srcCh > 5) ? srcData[sf * srcCh + 5] * 0.707 : 0.0;
                    double bl = (srcCh > 6) ? srcData[sf * srcCh + 6] * 0.5 : 0.0;
                    double br = (srcCh > 7) ? srcData[sf * srcCh + 7] * 0.5 : 0.0;
                    s = (c == 0) ? (fl + fc + sl + bl) * 0.65 : (fr + fc + sr + br) * 0.65;
                } else {
                    s = srcData[sf * srcCh + c];
                }

                s = std::max(-1.0, std::min(1.0, s));
                size_t idx = (f * m_channels + c) * bytesPerSample;

                if (m_activeBits == 24) {
                    int32_t v = static_cast<int32_t>(std::lrint(s * 8388607.0));
                    v = std::max(-8388608, std::min(8388607, v));
                    pcmBuf[idx + 0] = static_cast<uint8_t>(v & 0xFF);
                    pcmBuf[idx + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
                    pcmBuf[idx + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
                } else {
                    int16_t v = static_cast<int16_t>(std::lrint(s * 32767.0));
                    pcmBuf[idx + 0] = static_cast<uint8_t>(v & 0xFF);
                    pcmBuf[idx + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
                }
            }
        }

        m_streamer.PushPcmData(pcmBuf.data(), pcmBuf.size());
    }

    void pause(bool state) override {
        m_cast.SendPause(state);
    }

    void volume_set(double val) override {
        float linear = (val <= -100.0) ? 0.0f : static_cast<float>(std::pow(10.0, val / 20.0));
        m_cast.SetVolume(linear);
    }

    void force_play() override {
        m_cast.SendPause(false);
    }

      void update(bool& can_write) override {
        int bufMs = static_cast<int>(cfg_cast_buffer_ms.get_value());
        if (bufMs < 50) bufMs = 50;
        if (bufMs > 10000) bufMs = 10000;
        size_t maxBytes = (static_cast<size_t>(m_byteRate) * static_cast<size_t>(bufMs)) / 1000;
        can_write = (m_byteRate == 0) || (m_streamer.GetBufferedBytes() < maxBytes);
    }

    bool is_progressing() override {
        return m_started;
    }

    void flush() override {
        m_streamer.Flush();
    }
	
    void flush_trailing() {}

    static void g_enum_devices(output_device_enum_callback& callback) {
        auto devices = MdnsDiscovery::Instance().GetDevices();
        for (const auto& d : devices) {
            std::string label = d.friendlyName + " (Chromecast)";
            callback.on_device(MakeDeviceGuid(d.id), label.c_str(), label.size());
        }
    }

    static GUID g_get_guid() {
        return { 0x7a1b2c3d, 0x4e5f, 0x6071, { 0x82, 0x93, 0xa4, 0xb5, 0xc6, 0xd7, 0xe8, 0xf9 } };
    }

    static const char* g_get_name() {
        return "Chromecast Output";
    }

    static bool g_advanced_settings_query() { return false; }
    static bool g_needs_bitdepth_config() { return true; }
    static bool g_needs_dither_config() { return false; }
    static bool g_needs_device_list_prefixes() { return false; }
    static bool g_supports_multiple_streams() { return false; }
    static bool g_is_high_latency() { return true; }

private:
    GUID m_deviceGuid;
    bool m_dither = false;
    t_uint32 m_bitdepth = 16;

    std::string m_targetIp;
    uint16_t m_targetPort = 8009;
    bool m_connected = false;
    bool m_started = false;
    uint32_t m_lastTrackGen = 0;

    uint32_t m_sampleRate = 0;
    uint16_t m_channels = 0;
    uint16_t m_activeBits = 16;
    uint32_t m_byteRate = 0;

    HttpStreamer m_streamer;
    CastClient m_cast;
};

class output_chromecast_entry : public output_entry_impl_t<output_chromecast> {};

static service_factory_single_t<output_chromecast_entry> g_output_chromecast_factory;
