#include "../foobar2000/SDK/foobar2000.h"
#include "mdns_discovery.h"

DECLARE_COMPONENT_VERSION(
    "Chromecast Output",
    "1.1.2",
    "Native Google Cast / Chromecast audio output component for foobar2000.\n"
    "Supports 16-bit WAV and 24-bit FLAC lossless streaming, automatic 5.1/7.1 downmix,\n"
    "and real-time track metadata.\n\n"
    "Developed by devaser (https://github.com/devaser)"
);

VALIDATE_COMPONENT_FILENAME("foo_out_cast.dll");

class chromecast_initquit : public initquit {
public:
    void on_init() override {
        MdnsDiscovery::Instance().Start();
    }
    void on_quit() override {
        MdnsDiscovery::Instance().Stop();
    }
};

static initquit_factory_t<chromecast_initquit> g_chromecast_initquit_factory;
