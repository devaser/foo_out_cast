#include "../foobar2000/SDK/foobar2000.h"
#include "prefs.h"
#include "mdns_discovery.h"
#include <uxtheme.h>
#include <string>
#include <algorithm>

#pragma comment(lib, "uxtheme.lib")

static const GUID g_guid_cfg_format_mode =
{ 0x11a2b3c4, 0x5d6e, 0x4789, { 0x8a, 0x1b, 0x2c, 0x3d, 0x4e, 0x5f, 0x60, 0x71 } };
static const GUID g_guid_cfg_max_sr =
{ 0x22a2b3c4, 0x5d6e, 0x4789, { 0x8a, 0x1b, 0x2c, 0x3d, 0x4e, 0x5f, 0x60, 0x72 } };
static const GUID g_guid_cfg_downmix =
{ 0x33a2b3c4, 0x5d6e, 0x4789, { 0x8a, 0x1b, 0x2c, 0x3d, 0x4e, 0x5f, 0x60, 0x73 } };
static const GUID g_guid_cfg_metadata =
{ 0x44a2b3c4, 0x5d6e, 0x4789, { 0x8a, 0x1b, 0x2c, 0x3d, 0x4e, 0x5f, 0x60, 0x74 } };
static const GUID g_guid_cfg_buffer_ms =
{ 0x66a2b3c4, 0x5d6e, 0x4789, { 0x8a, 0x1b, 0x2c, 0x3d, 0x4e, 0x5f, 0x60, 0x76 } };

cfg_int cfg_cast_format_mode(g_guid_cfg_format_mode, 0);
cfg_int cfg_cast_max_samplerate(g_guid_cfg_max_sr, 96000);
cfg_bool cfg_cast_downmix_51(g_guid_cfg_downmix, true);
cfg_bool cfg_cast_send_metadata(g_guid_cfg_metadata, true);
cfg_int cfg_cast_buffer_ms(g_guid_cfg_buffer_ms, 1500);

static const GUID g_guid_pref_page =
{ 0x55a2b3c4, 0x5d6e, 0x4789, { 0x8a, 0x1b, 0x2c, 0x3d, 0x4e, 0x5f, 0x60, 0x75 } };

enum {
    IDC_COMBO_FORMAT = 1001,
    IDC_COMBO_SR = 1002,
    IDC_CHK_DOWNMIX = 1003,
    IDC_CHK_METADATA = 1004,
    IDC_LIST_DEVICES = 1005,
    IDC_BTN_REFRESH = 1006,
    IDC_EDIT_BUFFER_MS = 1007
};

static bool IsFoobarDarkMode() {
    return ui_config_manager::g_is_dark_mode();
}


class CChromecastPrefsInstance : public preferences_page_instance {
public:
    CChromecastPrefsInstance(HWND /*parent*/, preferences_page_callback::ptr callback)
        : m_callback(callback) {}

    ~CChromecastPrefsInstance() {
        if (m_hbrDarkBg) DeleteObject(m_hbrDarkBg);
        if (m_hbrDarkCtrl) DeleteObject(m_hbrDarkCtrl);
    }

    HWND get_wnd() override { return m_hwnd; }

    void ApplyTheme() {
        m_darkMode = IsFoobarDarkMode();
        if (m_darkMode) {
            if (!m_hbrDarkBg) m_hbrDarkBg = CreateSolidBrush(RGB(32, 32, 32));
            if (!m_hbrDarkCtrl) m_hbrDarkCtrl = CreateSolidBrush(RGB(45, 45, 45));

            SetWindowTheme(m_comboFormat, L"DarkMode_CFD", nullptr);
            SetWindowTheme(m_comboSr, L"DarkMode_CFD", nullptr);
            SetWindowTheme(m_editBufferMs, L"DarkMode_Explorer", nullptr);
            SetWindowTheme(m_btnRefresh, L"DarkMode_Explorer", nullptr);
            SetWindowTheme(m_listDevices, L"DarkMode_Explorer", nullptr);
            SetWindowTheme(m_chkDownmix, L"", L"");
            SetWindowTheme(m_chkMetadata, L"", L"");
        } else {
            SetWindowTheme(m_comboFormat, nullptr, nullptr);
            SetWindowTheme(m_comboSr, nullptr, nullptr);
            SetWindowTheme(m_editBufferMs, nullptr, nullptr);
            SetWindowTheme(m_btnRefresh, nullptr, nullptr);
            SetWindowTheme(m_listDevices, nullptr, nullptr);
            SetWindowTheme(m_chkDownmix, nullptr, nullptr);
            SetWindowTheme(m_chkMetadata, nullptr, nullptr);
        }
        if (m_hwnd) {
            RedrawWindow(m_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
        }
    }

    void CreateControls(HWND hwnd) {
        m_hwnd = hwnd;
        HFONT hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);

        auto addLabel = [&](const wchar_t* text, int x, int y, int w, int h) {
            HWND lbl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE,
                x, y, w, h, hwnd, nullptr, core_api::get_my_instance(), nullptr);
            SendMessageW(lbl, WM_SETFONT, (WPARAM)hFont, TRUE);
        };

        addLabel(L"Audio stream format:", 12, 14, 240, 18);
        m_comboFormat = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_TABSTOP,
            255, 10, 230, 120, hwnd, (HMENU)IDC_COMBO_FORMAT, core_api::get_my_instance(), nullptr);
        SendMessageW(m_comboFormat, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessageW(m_comboFormat, CB_ADDSTRING, 0, (LPARAM)L"Automatic (16-bit WAV / 24-bit FLAC)");
        SendMessageW(m_comboFormat, CB_ADDSTRING, 0, (LPARAM)L"Always force FLAC (16 & 24-bit)");
        SendMessageW(m_comboFormat, CB_ADDSTRING, 0, (LPARAM)L"Force WAV (16-bit PCM)");

        addLabel(L"Maximum sample rate limit:", 12, 46, 240, 18);
        m_comboSr = CreateWindowExW(0, L"COMBOBOX", L"",
            WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_TABSTOP,
            255, 42, 230, 120, hwnd, (HMENU)IDC_COMBO_SR, core_api::get_my_instance(), nullptr);
        SendMessageW(m_comboSr, WM_SETFONT, (WPARAM)hFont, TRUE);
        SendMessageW(m_comboSr, CB_ADDSTRING, 0, (LPARAM)L"Native (unlimited)");
        SendMessageW(m_comboSr, CB_ADDSTRING, 0, (LPARAM)L"Max 96 kHz (recommended for Chromecast)");
        SendMessageW(m_comboSr, CB_ADDSTRING, 0, (LPARAM)L"Max 48 kHz");

        addLabel(L"Stream buffer length (ms):", 12, 78, 240, 18);
        m_editBufferMs = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | ES_NUMBER | WS_TABSTOP,
            255, 74, 80, 22, hwnd, (HMENU)IDC_EDIT_BUFFER_MS, core_api::get_my_instance(), nullptr);
        SendMessageW(m_editBufferMs, WM_SETFONT, (WPARAM)hFont, TRUE);
        addLabel(L"ms (50 - 10000; lower = faster seek)", 342, 78, 155, 18);

        m_chkDownmix = CreateWindowExW(0, L"BUTTON",
            L"Automatically downmix multichannel audio (5.1 / 7.1) to stereo",
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
            12, 108, 460, 22, hwnd, (HMENU)IDC_CHK_DOWNMIX, core_api::get_my_instance(), nullptr);
        SendMessageW(m_chkDownmix, WM_SETFONT, (WPARAM)hFont, TRUE);

        m_chkMetadata = CreateWindowExW(0, L"BUTTON",
            L"Send track title and artist metadata to Chromecast receiver",
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
            12, 134, 460, 22, hwnd, (HMENU)IDC_CHK_METADATA, core_api::get_my_instance(), nullptr);
        SendMessageW(m_chkMetadata, WM_SETFONT, (WPARAM)hFont, TRUE);

        addLabel(L"Detected Chromecast devices on local network:", 12, 170, 300, 18);

        m_btnRefresh = CreateWindowExW(0, L"BUTTON", L"Scan now",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
            385, 165, 100, 24, hwnd, (HMENU)IDC_BTN_REFRESH, core_api::get_my_instance(), nullptr);
        SendMessageW(m_btnRefresh, WM_SETFONT, (WPARAM)hFont, TRUE);

        m_listDevices = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
            WS_CHILD | WS_VISIBLE | LBS_NOTIFY | WS_VSCROLL | WS_TABSTOP,
            12, 196, 473, 126, hwnd, (HMENU)IDC_LIST_DEVICES, core_api::get_my_instance(), nullptr);
        SendMessageW(m_listDevices, WM_SETFONT, (WPARAM)hFont, TRUE);

        addLabel(L"Chromecast Output v1.1.2 - by devaser (https://github.com)", 12, 330, 470, 18);

        ApplyTheme();
        LoadSettings();
        RefreshDevicesList();
    }
    int ReadBufferMsFromUi() const {
        wchar_t buf[32] = {};
        GetWindowTextW(m_editBufferMs, buf, 31);
        int val = _wtoi(buf);
        if (val < 50) val = 50;
        if (val > 10000) val = 10000;
        return val;
    }

    void LoadSettings() {
        int fmt = (int)cfg_cast_format_mode.get_value();
        if (fmt < 0 || fmt > 2) fmt = 0;
        SendMessageW(m_comboFormat, CB_SETCURSEL, fmt, 0);

        int sr = (int)cfg_cast_max_samplerate.get_value();
        int srIdx = (sr == 96000) ? 1 : (sr == 48000 ? 2 : 0);
        SendMessageW(m_comboSr, CB_SETCURSEL, srIdx, 0);

        int bufMs = (int)cfg_cast_buffer_ms.get_value();
        if (bufMs < 50) bufMs = 50;
        if (bufMs > 10000) bufMs = 10000;
        wchar_t bufStr[32];
        swprintf(bufStr, 32, L"%d", bufMs);
        SetWindowTextW(m_editBufferMs, bufStr);

        SendMessageW(m_chkDownmix, BM_SETCHECK, (bool)cfg_cast_downmix_51 ? BST_CHECKED : BST_UNCHECKED, 0);
        SendMessageW(m_chkMetadata, BM_SETCHECK, (bool)cfg_cast_send_metadata ? BST_CHECKED : BST_UNCHECKED, 0);
    }

    void RefreshDevicesList() {
        SendMessageW(m_listDevices, LB_RESETCONTENT, 0, 0);
        auto devices = MdnsDiscovery::Instance().GetDevices();
        if (devices.empty()) {
            SendMessageW(m_listDevices, LB_ADDSTRING, 0,
                (LPARAM)L"(No devices detected yet - click 'Scan now' or wait a few seconds)");
            return;
        }
        for (const auto& d : devices) {
            std::string line = d.friendlyName + "   [" + d.ip + ":" + std::to_string(d.port) + "]";
            std::wstring wline(line.begin(), line.end());
            SendMessageW(m_listDevices, LB_ADDSTRING, 0, (LPARAM)wline.c_str());
        }
    }

    t_uint32 get_state() override {
        t_uint32 state = preferences_state::resettable | preferences_state::dark_mode_supported;
        if (HasChanged()) state |= preferences_state::changed;
        return state;
    }

    bool HasChanged() {
        int fmt = (int)SendMessageW(m_comboFormat, CB_GETCURSEL, 0, 0);
        int srIdx = (int)SendMessageW(m_comboSr, CB_GETCURSEL, 0, 0);
        int sr = (srIdx == 1) ? 96000 : (srIdx == 2 ? 48000 : 0);
        int bufMs = ReadBufferMsFromUi();
        bool downmix = (SendMessageW(m_chkDownmix, BM_GETCHECK, 0, 0) == BST_CHECKED);
        bool meta = (SendMessageW(m_chkMetadata, BM_GETCHECK, 0, 0) == BST_CHECKED);

        return fmt != cfg_cast_format_mode.get_value() ||
               sr != cfg_cast_max_samplerate.get_value() ||
               bufMs != cfg_cast_buffer_ms.get_value() ||
               downmix != (bool)cfg_cast_downmix_51 ||
               meta != (bool)cfg_cast_send_metadata;
    }

    void apply() override {
        int fmt = (int)SendMessageW(m_comboFormat, CB_GETCURSEL, 0, 0);
        int srIdx = (int)SendMessageW(m_comboSr, CB_GETCURSEL, 0, 0);
        int sr = (srIdx == 1) ? 96000 : (srIdx == 2 ? 48000 : 0);
        int bufMs = ReadBufferMsFromUi();
        bool downmix = (SendMessageW(m_chkDownmix, BM_GETCHECK, 0, 0) == BST_CHECKED);
        bool meta = (SendMessageW(m_chkMetadata, BM_GETCHECK, 0, 0) == BST_CHECKED);

        cfg_cast_format_mode = fmt;
        cfg_cast_max_samplerate = sr;
        cfg_cast_buffer_ms = bufMs;
        cfg_cast_downmix_51 = downmix;
        cfg_cast_send_metadata = meta;
        LoadSettings();
        m_callback->on_state_changed();
    }

    void reset() override {
        cfg_cast_format_mode = 0;
        cfg_cast_max_samplerate = 96000;
        cfg_cast_buffer_ms = 1500;
        cfg_cast_downmix_51 = true;
        cfg_cast_send_metadata = true;
        LoadSettings();
        m_callback->on_state_changed();
    }

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        auto* self = reinterpret_cast<CChromecastPrefsInstance*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self) {
            if (msg == WM_THEMECHANGED || msg == WM_SETTINGCHANGE) {
                self->ApplyTheme();
            } else if (msg == WM_ERASEBKGND && self->m_darkMode && self->m_hbrDarkBg) {
                RECT rc;
                GetClientRect(hwnd, &rc);
                FillRect(reinterpret_cast<HDC>(wp), &rc, self->m_hbrDarkBg);
                return 1;
            } else if (msg == WM_CTLCOLORSTATIC && self->m_darkMode && self->m_hbrDarkBg) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, RGB(240, 240, 240));
                SetBkColor(hdc, RGB(32, 32, 32));
                return reinterpret_cast<LRESULT>(self->m_hbrDarkBg);
            } else if ((msg == WM_CTLCOLOREDIT || msg == WM_CTLCOLORLISTBOX) && self->m_darkMode && self->m_hbrDarkCtrl) {
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, RGB(240, 240, 240));
                SetBkColor(hdc, RGB(45, 45, 45));
                return reinterpret_cast<LRESULT>(self->m_hbrDarkCtrl);
            } else if (msg == WM_COMMAND) {
                int id = LOWORD(wp);
                int code = HIWORD(wp);
                if (id == IDC_BTN_REFRESH && code == BN_CLICKED) {
                    MdnsDiscovery::Instance().Stop();
                    MdnsDiscovery::Instance().Start();
                    SetTimer(hwnd, 1, 1500, nullptr);
                } else if (code == CBN_SELCHANGE || code == BN_CLICKED || (id == IDC_EDIT_BUFFER_MS && code == EN_CHANGE)) {
                    self->m_callback->on_state_changed();
                }
            } else if (msg == WM_TIMER && wp == 1) {
                KillTimer(hwnd, 1);
                self->RefreshDevicesList();
            }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    HWND m_hwnd = nullptr;
    HWND m_comboFormat = nullptr;
    HWND m_comboSr = nullptr;
    HWND m_editBufferMs = nullptr;
    HWND m_chkDownmix = nullptr;
    HWND m_chkMetadata = nullptr;
    HWND m_listDevices = nullptr;
    HWND m_btnRefresh = nullptr;
    bool m_darkMode = false;
    HBRUSH m_hbrDarkBg = nullptr;
    HBRUSH m_hbrDarkCtrl = nullptr;
    preferences_page_callback::ptr m_callback;
};

class chromecast_prefs_page : public preferences_page_v3 {
public:
    const char* get_name() override { return "Chromecast Output"; }
    GUID get_guid() override { return g_guid_pref_page; }
    GUID get_parent_guid() override { return preferences_page::guid_output; }

    preferences_page_instance::ptr instantiate(HWND parent, preferences_page_callback::ptr callback) override {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = CChromecastPrefsInstance::WndProc;
        wc.hInstance = core_api::get_my_instance();
        wc.lpszClassName = L"FooChromecastPrefsWnd";
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        RegisterClassW(&wc);

        service_ptr_t<CChromecastPrefsInstance> inst = new service_impl_t<CChromecastPrefsInstance>(parent, callback);
        HWND hwnd = CreateWindowExW(0, L"FooChromecastPrefsWnd", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
            0, 0, 500, 360, parent, nullptr, core_api::get_my_instance(), nullptr);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(inst.get_ptr()));
        inst->CreateControls(hwnd);
        return inst;
    }
};

static preferences_page_factory_t<chromecast_prefs_page> g_chromecast_prefs_factory;
