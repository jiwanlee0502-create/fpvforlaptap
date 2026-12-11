// SPDX-License-Identifier: GPL-2.0-only
// fpvforlaptap, which is fpvDROID for Windows laptops: the radio (native/radio) behind one Direct3D 11 + Dear ImGui
// window, as the Android app has it behind MainActivity and UsbLink.
//   Tab: menu. F11, Alt+Enter or a double click: full screen. Arrows: channel and band. 1-8: channel. S: scan.
//   R: record.
// Beside the exe: fpvforlaptap.ini (the settings) and fpvforlaptap.log (the last run's log, the driver's words with it).
// FPVDROID_SIM: built with tools/sim_receiver.cpp, a recording in the adapter's place (KP_SIM_FILE).
#include <libusb.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "log.h"
#include "radio.h"
#include "session.h"
#include "usbmode.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi1_5.h>
#include <imm.h>
#include <shellapi.h>
#include <shlobj.h>
#include <timeapi.h>
#include <wrl/client.h>

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"
#include "recorder.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace {
using kp::Kind;
template <class T> using Com = Microsoft::WRL::ComPtr<T>;

// ---------------------------------------------------------------------------------------------- settings
struct Settings {
  int ch1 = 0;  // the channel picked, + 1 (0: mhz is on none)
  int mhz = 0;  // its frequency (0: none picked yet)
  int hdz = 0;  // watched as HDZero, else analog
  int wide = 0, fit = 0, vsync = 0, comb = 1, smooth = 1, osd = 1;
  int diversity = 2, msps20 = 0, manual_gain = 0, gain = 30, offset = 1, blind = 1;
} g_set;

const struct {
  const wchar_t *key;
  int Settings::*at;
  int max;
} kKept[] = {{L"channel", &Settings::ch1, 48},     {L"mhz", &Settings::mhz, 6165},
             {L"hdzero", &Settings::hdz, 1},       {L"wide", &Settings::wide, 1},
             {L"fit", &Settings::fit, 2},          {L"vsync", &Settings::vsync, 1},
             {L"comb", &Settings::comb, 1},        {L"smooth", &Settings::smooth, 1},
             {L"osd", &Settings::osd, 1},          {L"diversity", &Settings::diversity, 2},
             {L"msps20", &Settings::msps20, 1},    {L"manual_gain", &Settings::manual_gain, 1},
             {L"gain", &Settings::gain, 45},       {L"offset", &Settings::offset, 1},
             {L"blind", &Settings::blind, 1}};

void keep(const std::wstring &ini, bool save) {
  for (const auto &k : kKept) {
    int &v = g_set.*k.at;
    if (save) WritePrivateProfileStringW(L"fpvdroid", k.key, std::to_wstring(v).c_str(), ini.c_str());
    else v = std::clamp<int>(GetPrivateProfileIntW(L"fpvdroid", k.key, v, ini.c_str()), 0, k.max);
  }
}

// ---------------------------------------------------------------------------------------------- channels
constexpr char kBand[] = "RFABEL";
constexpr int kMhz[6][8] = {{5658, 5695, 5732, 5769, 5806, 5843, 5880, 5917},
                            {5740, 5760, 5780, 5800, 5820, 5840, 5860, 5880},
                            {5865, 5845, 5825, 5805, 5785, 5765, 5745, 5725},
                            {5733, 5752, 5771, 5790, 5809, 5828, 5847, 5866},
                            {5705, 5685, 5665, 5645, 5885, 5905, 5925, 5945},
                            {5362, 5399, 5436, 5473, 5510, 5547, 5584, 5621}};
int mhz_of(int ch) { return kMhz[ch / 8][ch % 8]; }
std::string name_of(int ch) { return {kBand[ch / 8], static_cast<char>('1' + ch % 8)}; }
// HDZero's own: R1-R8, E1, F1, F2, F4, L1-L8
bool hdz_has(int ch) { return ch < 8 || ch >= 40 || ch == 8 || ch == 9 || ch == 11 || ch == 32; }
bool usable(int ch) { return !g_set.hdz || hdz_has(ch); }
// The channel within so many MHz of mhz, the picked band's on a tie (F8 and R7 share 5880); -1: none.
int nearest(double mhz, double within) {
  const int mine = std::max(0, g_set.ch1 - 1) / 8 * 8;
  int best = -1;
  for (int k = 0; k < 56; k++) {
    const int ch = k < 8 ? mine + k : k - 8;
    const double off = std::fabs(mhz_of(ch) - mhz);
    if (usable(ch) && off < within - 0.01) within = off, best = ch;
  }
  return best;
}
std::string channel_text(double mhz) {
  const int ch = nearest(mhz, 4);
  return (g_set.hdz ? "HDZero " : "") + (ch < 0 ? "" : name_of(ch) + " · ") + std::to_string(std::lround(mhz)) + " MHz";
}

// ---------------------------------------------------------------------------------------------- the radio's JSON
// Just enough to read what the radio itself writes (radio_status.cpp, sweep.cpp): the value at the first "key".
const char *val(const std::string &s, const char *key) {
  const std::string k = '"' + std::string(key) + "\":";
  const size_t at = s.find(k);
  return at == s.npos ? "" : s.c_str() + at + k.size();
}
double num(const std::string &s, const char *key) { return std::strtod(val(s, key), nullptr); }
bool yes(const std::string &s, const char *key) { return *val(s, key) == 't'; }
std::string word(const std::string &s, const char *key) {
  const char *p = val(s, key);
  return *p == '"' ? std::string(p + 1, std::strcspn(p + 1, "\"")) : "";
}
// The array at "key": its objects (flat ones), each as its own text.
std::vector<std::string> items(const std::string &s, const char *key) {
  std::vector<std::string> out;
  const char *p = val(s, key), *end = std::strchr(p, ']');
  while (end && (p = std::strchr(p, '{')) && p < end) {
    const char *q = std::strchr(p, '}');
    if (!q) break;
    out.emplace_back(p, q + 1);
    p = q;
  }
  return out;
}

// ---------------------------------------------------------------------------------------------- the picture
struct {
  std::mutex m;
  std::vector<uint8_t> px;  // R, G, B, 0xff
  int w = 0, h = 0;
  int y0 = 0, y1 = 0;   // the lines not on the texture yet
  ULONGLONG t_ms = 0;   // when it came (0: none on this channel yet)
} g_pic;
HANDLE g_new_frame = CreateEventW(nullptr, FALSE, FALSE, nullptr);
bool g_hdz_wide = false;  // an HDZero picture's shape, as its VTX last said
float shape() { return (g_set.hdz ? g_hdz_wide : g_set.wide) ? 16.f / 9 : 4.f / 3; }
Recorder g_rec;

void on_frame(const kp::Frame &f) {
  {
    std::lock_guard<std::mutex> l(g_pic.m);
    // its new lines; all of them where there is no picture of its shape for them to go into
    const bool all = !g_pic.t_ms || f.width != g_pic.w || f.height != g_pic.h;
    const int y0 = all ? 0 : f.y0, y1 = all ? f.height : f.y1;
    const size_t row = size_t(f.width) * 4;
    g_pic.px.resize(row * f.height);
    std::memcpy(g_pic.px.data() + row * y0, f.data + row * y0, row * (y1 - y0));
    const bool none = all || g_pic.y0 >= g_pic.y1;
    g_pic.y0 = none ? y0 : std::min(g_pic.y0, y0), g_pic.y1 = none ? y1 : std::max(g_pic.y1, y1);
    g_pic.w = f.width, g_pic.h = f.height;
    g_pic.t_ms = GetTickCount64();
  }
  SetEvent(g_new_frame);
  if (f.finished()) g_rec.add(f.data, f.width, f.height, shape());
}
void clear_picture() {
  std::lock_guard<std::mutex> l(g_pic.m);
  g_pic.t_ms = 0;
}

// ---------------------------------------------------------------------------------------------- the adapter
// Found, switched to USB 3, opened, watched over while it runs and opened again when anything goes wrong, all on one
// thread of its own (UsbLink.kt, less what only Android has). Nothing waits for the user.
enum class Link { NoAdapter, Switching, Opening, Usb2, Driver, Busy, Failed, Running };
std::atomic<Link> g_link{Link::NoAdapter};
std::atomic<bool> g_quit{false}, g_retry{false};
HANDLE g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);  // the link thread's: quit, or retry
std::mutex g_why_m;
std::string g_why;  // what went wrong, in the driver's words
std::unique_ptr<kp::Radio> g_radio;

bool nap(DWORD ms) {
  if (!g_quit) WaitForSingleObject(g_wake, ms);
  return !g_quit;
}

struct Adapter {
  bool ours = false, fast = false;
  uint16_t pid = wsdr::kPid8812bu;
  int bus = -1;
  std::string port;
};
Adapter look() {
  Adapter a;
#ifdef FPVDROID_SIM
  a.ours = a.fast = true;
  return a;
#endif
  libusb_context *ctx = nullptr;
  if (libusb_init(&ctx) != 0) return a;
  libusb_device **list = nullptr;
  const ssize_t n = libusb_get_device_list(ctx, &list);
  for (ssize_t i = 0; i < n && !a.ours; i++) {
    libusb_device_descriptor d{};
    if (libusb_get_device_descriptor(list[i], &d) != 0) continue;
    a.pid = wsdr::realtek_pid(d.idVendor, d.idProduct);
    if (a.pid != wsdr::kPid8812bu && a.pid != wsdr::kPid8852au) continue;
    a.ours = true;
    a.fast = libusb_get_device_speed(list[i]) >= LIBUSB_SPEED_SUPER;
    a.bus = libusb_get_bus_number(list[i]);
    uint8_t ports[8];
    const int np = libusb_get_port_numbers(list[i], ports, sizeof ports);
    for (int k = 0; k < np; k++) a.port += (k ? "." : "") + std::to_string(ports[k]);
  }
  if (list) libusb_free_device_list(list, 1);
  libusb_exit(ctx);
  return a;
}

// Until the radio has to be opened again: its receiver has ended, or no samples have come for 4 s.
void watch_over() {
  double banks = -1;
  ULONGLONG moved = GetTickCount64();
  while (nap(250)) {
    const std::string s = g_radio->status_json();
    const ULONGLONG now = GetTickCount64();
    if (num(s, "banks") != banks) banks = num(s, "banks"), moved = now;
    if (yes(s, "dead") || yes(s, "wedged") || !yes(s, "open") || word(s, "rx_state") == "lost" || now - moved > 4000) {
      KP_LOGW("link: opening the adapter again: %s", s.c_str());
      return;
    }
  }
}

void link_loop() {
  int fails = 0, switches = 0;
  while (!g_quit) {
    if (g_retry.exchange(false)) fails = switches = 0;
    const Adapter a = look();
    if (!a.ours) {
      fails = switches = 0;
      g_link = Link::NoAdapter;
      nap(1000);
      continue;
    }
    // after a plug it comes up at USB 2; told to, it comes back as a USB 3 device
    if (!a.fast && switches < 2) {
      switches++;
      g_link = Link::Switching;
      std::string why;
      const auto r = wsdr::request_usb3(a.pid, a.bus, a.port, &why);
      KP_LOGI("link: usb3 switch: %s %s", wsdr::usb3_switch_name(r), why.c_str());
      if (r == wsdr::Usb3Switch::Requested) {
        for (int i = 0; i < 28 && nap(500) && !look().fast;) i++;  // up to 14 s
        continue;
      }
    }
    if (!fails) g_link = Link::Opening;  // (tried again by itself: what went wrong stays up meanwhile)
    std::string err;
    try {
      g_radio->open(-1, a.pid);
    } catch (const std::exception &e) {
      err = e.what();
      KP_LOGE("link: open failed: %s", err.c_str());
    }
    if (err.empty() && g_radio->superspeed()) {
      g_link = Link::Running;
      const ULONGLONG t0 = GetTickCount64();
      watch_over();
      fails = GetTickCount64() - t0 > 10000 ? 0 : fails + 1;
      g_link = Link::Opening;
      g_radio->close();
      continue;
    }
    g_radio->close();
    if (err.empty()) {  // it runs, on a link too slow for video: until it is plugged in elsewhere
      g_link = Link::Usb2;
      for (Adapter b = a; b.ours && !b.fast && !g_retry && nap(1000);) b = look();
      continue;
    }
    {
      std::lock_guard<std::mutex> l(g_why_m);
      g_why = err;
    }
    const auto has = [&](const char *s) { return err.find(s) != err.npos; };
    g_link = has("NOT_SUPPORTED") || has("not found") ? Link::Driver
             : has("ACCESS") || has("BUSY") || has("busy") || has("denied") ? Link::Busy
                                                                            : Link::Failed;
    fails++;
    nap(fails <= 1 ? 2500 : fails < 4 ? 5000 : 10000);
  }
}

// ---------------------------------------------------------------------------------------------- the radio
std::string g_st = "{}";      // its status, read every 250 ms
std::string g_band = "{}";    // the band picture, while g_sweep
bool g_sweep = false;         // the spectrum in the picture's place
bool g_found_none = false;    // the last scan's answer, until there is a picture
ULONGLONG g_behind_until = 0; // the PC is not keeping up (KeepingUp.kt)

bool running() { return g_link == Link::Running; }
bool locked() { return word(g_st, "mode") == "watch" && yes(g_st, "locked"); }

// Where a scan measured the transmitter on the channel picked, if it found one; else the channel's own frequency.
double target_hz() {
  double hz = g_set.mhz * 1e6, best = -1e9;
  for (const auto &p : items(g_st, "pilots"))
    if ((word(p, "kind") == "hdzero") == (g_set.hdz != 0) && std::fabs(num(p, "mhz") - g_set.mhz) < 4 && num(p, "snr") > best)
      best = num(p, "snr"), hz = num(p, "mhz") * 1e6;
  return hz;
}
Kind kind() { return g_set.hdz ? Kind::Hdz : Kind::Analog; }
void poll_status();
void tune(bool fresh = true) {
  g_sweep = false;
  g_found_none = false;
  if (fresh) clear_picture();
  if (running() && g_set.mhz) g_radio->watch(target_hz(), kind());
  poll_status();
}
void scan() {
  g_sweep = false;
  clear_picture();
  if (running()) g_radio->scan(target_hz(), kind());
  poll_status();
}
bool lowband() { return g_set.ch1 > 40; }
double span_lo() { return lowband() ? 5340 : 5635; }
double span_hi() { return lowband() ? 5640 : 5955; }
void sweep() {
  g_sweep = true;
  clear_picture();
  if (running()) g_radio->sweep(span_lo() * 1e6, span_hi() * 1e6);
  poll_status();
}
void resume() {
  if (g_sweep) sweep();
  else if (g_set.mhz) tune();
  else scan();
}
void pick(int ch) {
  g_set.ch1 = ch + 1;
  g_set.mhz = mhz_of(ch);
  if (g_sweep) sweep();  // (it moves to the band's span)
  else tune();
}
// A frequency: the channel it is on, or itself.
void settle_on(double mhz, bool hdz) {
  g_set.hdz = hdz;
  const int ch = nearest(mhz, 4);
  g_set.ch1 = ch + 1;
  g_set.mhz = ch < 0 ? static_cast<int>(std::lround(mhz)) : mhz_of(ch);
}
void step_channel(int by) {
  int ch = std::max(0, g_set.ch1 - 1);
  do ch = (ch + by + 48) % 48;
  while (!usable(ch));
  pick(ch);
}

void apply_picture() {
  kp::PictureOpts p;
  p.comb = g_set.comb;
  p.smooth_lines = g_set.smooth;
  p.strips = !g_set.vsync;  // low latency: a field's lines go up as they come, ~2 ms of them at a time
  g_radio->set_picture(p);
  g_radio->set_osd_shown(g_set.osd);
}
// True: a watch that runs has to be started again to have it.
bool apply_signal() {
  const bool rate = g_radio->set_watch_rate(g_set.msps20 ? 2 : 1);
  const bool gain = g_radio->set_gain(g_set.manual_gain ? g_set.gain : -1);
  g_radio->set_diversity(static_cast<kp::Diversity>(g_set.diversity));
  g_radio->set_blind_spot_repair(g_set.blind);
  return g_radio->set_offset_tuning(g_set.offset) || rate || gain;
}

void poll_status() {
  const bool was_scan = word(g_st, "mode") == "scan";
  g_st = g_radio->status_json();
  const std::string mode = word(g_st, "mode");
  if (was_scan && mode != "scan" && running()) {  // it stays on what it found, and so does the channel picked
    g_found_none = items(g_st, "pilots").empty();
    if (mode == "watch") settle_on(num(g_st, "watch_hz") / 1e6, word(g_st, "kind") == "hdzero");
  }
  if (locked()) {
    g_found_none = false;
    if (const std::string a = word(g_st, "aspect"); !a.empty()) g_hdz_wide = a == "16:9";
  }
  static double lost = 0;
  const double now_lost = num(g_st, "dropped") + num(g_st, "decode_dropped");
  const double load = std::max(num(g_st, "dsp_load"), num(g_st, "decode_load"));
  if (mode == "watch" && (now_lost > lost || load > 0.95 || num(g_st, "late_busy") >= 3))
    g_behind_until = GetTickCount64() + 5000;
  lost = now_lost;
  if (g_sweep) g_band = g_radio->spectrum_json(span_lo() * 1e6, span_hi() * 1e6);
}

// ---------------------------------------------------------------------------------------------- recording
// Where the recordings go: Videos\fpvforlaptap.
std::wstring recordings() {
  std::wstring s = L".";
  if (PWSTR p = nullptr; SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &p))) {
    s = p;
    CoTaskMemFree(p);
  }
  s += L"\\fpvforlaptap";
  CreateDirectoryW(s.c_str(), nullptr);
  return s;
}
void toggle_recording() {
  if (g_rec.on()) return g_rec.stop();
  SYSTEMTIME t;
  GetLocalTime(&t);
  wchar_t name[48];
  std::swprintf(name, std::size(name), L"\\fpv_%04d%02d%02d_%02d%02d%02d.mp4", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  g_rec.start(recordings() + name);
}

// ---------------------------------------------------------------------------------------------- the window
float g_dpi = 1;
bool g_menu = true;
Com<ID3D11Device> g_dev;
Com<ID3D11DeviceContext> g_ctx;
Com<IDXGIDevice2> g_dxgi;
Com<IDXGISwapChain> g_swap;
Com<ID3D11RenderTargetView> g_rtv;
Com<ID3D11Texture2D> g_tex;
Com<ID3D11ShaderResourceView> g_srv;
UINT g_swap_flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;

const ImVec4 kAccent(0.18f, 0.80f, 0.62f, 1), kWarn(1.0f, 0.72f, 0.25f, 1), kDim(0.62f, 0.66f, 0.70f, 1);
ImU32 u32(ImVec4 c, float alpha = 1) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha)); }

bool create_device(HWND hwnd) {
  DXGI_SWAP_CHAIN_DESC sd{};
  sd.BufferCount = 3;
  sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  sd.OutputWindow = hwnd;
  sd.SampleDesc.Count = 1;
  sd.Windowed = TRUE;
  sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
  // (a screen that cannot tear, then no graphics driver to speak of: each next best)
  for (const auto &[type, flags] : {std::pair{D3D_DRIVER_TYPE_HARDWARE, UINT(DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING)},
                                    {D3D_DRIVER_TYPE_HARDWARE, 0u}, {D3D_DRIVER_TYPE_WARP, 0u}}) {
    sd.Flags = g_swap_flags = flags;
    if (SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd,
                                                g_swap.ReleaseAndGetAddressOf(), g_dev.ReleaseAndGetAddressOf(), nullptr,
                                                g_ctx.ReleaseAndGetAddressOf()))) {
      if (SUCCEEDED(g_dev.As(&g_dxgi))) g_dxgi->SetMaximumFrameLatency(1);
      Com<IDXGIFactory> fac;
      if (SUCCEEDED(g_swap->GetParent(IID_PPV_ARGS(&fac)))) fac->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
      return true;
    }
  }
  return false;
}

// The newest picture onto the texture.
void upload() {
  std::lock_guard<std::mutex> l(g_pic.m);
  if (g_pic.y0 >= g_pic.y1) return;
  D3D11_TEXTURE2D_DESC d{};
  if (g_tex) g_tex->GetDesc(&d);
  if (d.Width != UINT(g_pic.w) || d.Height != UINT(g_pic.h)) {
    d = {};
    d.Width = g_pic.w, d.Height = g_pic.h;
    d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g_dev->CreateTexture2D(&d, nullptr, g_tex.ReleaseAndGetAddressOf())) ||
        FAILED(g_dev->CreateShaderResourceView(g_tex.Get(), nullptr, g_srv.ReleaseAndGetAddressOf())))
      return;
  }
  const UINT row = g_pic.w * 4;
  const D3D11_BOX lines{0, UINT(g_pic.y0), 0, UINT(g_pic.w), UINT(g_pic.y1), 1};
  g_ctx->UpdateSubresource(g_tex.Get(), 0, &lines, g_pic.px.data() + size_t(row) * g_pic.y0, row, 0);
  g_pic.y0 = g_pic.y1 = 0;
}

// ---------------------------------------------------------------------------------------------- what it says
struct Words {
  std::string head, detail;
  ImVec4 tone = kDim;
  bool retry = false;
};
Words words() {
  switch (g_link.load()) {
    case Link::NoAdapter: return {"동글이 없어요", "Archer T3U나 TX20U Plus 동글을 USB 3 포트에 꽂아 주세요."};
    case Link::Switching: return {"USB 3로 바꾸는 중", "동글이 스스로 다시 연결돼요. 몇 초 걸려요.", kWarn};
    case Link::Opening: return {"동글 준비 중", "10초쯤 걸려요.", kWarn};
    case Link::Usb2:
      return {"USB 2로 연결됐어요", "영상은 USB 3에서만 나와요. 허브 없이 USB 3 포트에 꽂아 주세요.", kWarn, true};
    case Link::Driver:
      return {"드라이버를 바꿔야 해요", "Zadig로 이 동글에 WinUSB 드라이버를 설치해 주세요. 방법은 사용법.txt에 있어요.", kWarn, true};
    case Link::Busy: return {"동글을 열지 못했어요", "다른 프로그램이 동글을 쓰고 있는 것 같아요.", kWarn, true};
    case Link::Failed: {
      std::lock_guard<std::mutex> l(g_why_m);
      return {"동글을 열지 못했어요", "자동으로 다시 시도해요. 계속 안 되면 뽑았다가 다시 꽂아 주세요.\n(" + g_why + ")", kWarn, true};
    }
    case Link::Running: break;
  }
  const std::string mode = word(g_st, "mode");
  char s[160];
  if (mode == "scan") {
    std::snprintf(s, sizeof s, "%.0f / %.0f 단계", num(g_st, "scan_step"), num(g_st, "scan_steps"));
    return {"스캔 중", s, kWarn};
  }
  if (mode == "sweep") return {"스펙트럼", "보는 동안 영상은 멈춰요. 신호를 누르면 그 채널로 가요.", kWarn};
  if (mode != "watch") return {"준비됐어요", g_found_none ? "스캔에서 영상을 찾지 못했어요. 채널을 고르거나 다시 스캔하세요." : "채널을 고르거나 스캔하세요."};
  const std::string where = channel_text(num(g_st, "watch_hz") / 1e6);
  if (GetTickCount64() < g_behind_until)
    return {where, g_set.hdz ? "PC가 처리를 따라가지 못하고 있어요." : "PC가 처리를 따라가지 못하고 있어요. 샘플 속도를 20으로 낮춰 보세요.", kWarn};
  if (*val(g_st, "decoded") == 'f') return {where, "이 HDZero 영상 모드는 지원하지 않아요: " + word(val(g_st, "hdz"), "mode"), kWarn};
  if (!locked()) return {where, g_found_none ? "스캔에서 영상을 찾지 못했어요. 이 채널에서 계속 찾고 있어요." : "신호를 찾는 중…", kWarn};
  std::snprintf(s, sizeof s, "%s%s · %.0f fps · 신호 %.0f dB", word(g_st, "std").c_str(),
                !g_set.hdz && !yes(g_st, "colour") ? " 흑백" : "", num(g_st, "fps"), num(g_st, "snr_db"));
  return {where, s, kAccent};
}

std::string stats() {
  char s[320];
  const double drops = num(g_st, "stream_dropped") + num(g_st, "dropped") + num(g_st, "decode_dropped");
  std::snprintf(s, sizeof s, "USB %s · %.0f MS/s%s · 게인 %.0f dB\n처리 부하 %.0f%% · 손실 %.0f · 재시작 %.0f",
                yes(g_st, "usb3") ? "3" : "2", num(g_st, "watch_msps"), yes(g_st, "fallback") ? " (40이 자꾸 끊겨서)" : "",
                num(g_st, "gain_db"), 100 * std::max(num(g_st, "dsp_load"), num(g_st, "decode_load")), drops,
                num(g_st, "restarts"));
  std::string out = s;
  if (const std::string d = word(g_st, "diversity"); d == "combine" || d == "best") {
    std::snprintf(s, sizeof s, "\n안테나 A %.0f dB · B %.0f dB%s", num(g_st, "snr_a"), num(g_st, "snr_b"),
                  d == "combine" ? " · 합침" : num(g_st, "active") == 1 ? " · B 사용" : " · A 사용");
    out += s;
  }
  return out;
}

// ---------------------------------------------------------------------------------------------- drawing
bool lit_button(const char *text, ImVec2 size, bool lit) {
  if (lit) {
    ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAccent);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.02f, 0.08f, 0.06f, 1));
  }
  const bool hit = ImGui::Button(text, size);
  if (lit) ImGui::PopStyleColor(3);
  return hit;
}
// One of several; true when it changed.
bool choose(const char *what, std::initializer_list<const char *> names, int &v) {
  if (*what) ImGui::TextColored(kDim, "%s", what);
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  const float w = (ImGui::GetContentRegionAvail().x - gap * (names.size() - 1)) / names.size();
  const int was = v;
  int i = 0;
  ImGui::PushID(&v);
  for (const char *n : names) {
    if (i) ImGui::SameLine();
    if (lit_button(n, {w, 0}, was == i)) v = i;
    i++;
  }
  ImGui::PopID();
  return v != was;
}
bool check(const char *text, int &v) {
  bool b = v != 0;
  if (!ImGui::Checkbox(text, &b)) return false;
  v = b;
  return true;
}

void draw_menu(float w) {
  ImGui::SetNextWindowPos({0, 0});
  ImGui::SetNextWindowSize({w, ImGui::GetIO().DisplaySize.y});
  ImGui::Begin("menu", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                    ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);
  const Words say = words();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  ImGui::PushFont(nullptr, 21);
  const float dot = 5 * g_dpi;
  ImGui::GetWindowDrawList()->AddCircleFilled({at.x + dot, at.y + ImGui::GetTextLineHeight() / 2}, dot, u32(say.tone));
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + dot * 3);
  ImGui::TextUnformatted(say.head.c_str());
  ImGui::PopFont();
  ImGui::PushStyleColor(ImGuiCol_Text, say.tone.x == kAccent.x ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : kDim);
  ImGui::TextWrapped("%s", say.detail.c_str());
  ImGui::PopStyleColor();
  if (say.retry && ImGui::Button("다시 시도", {-1, 0})) g_retry = true, SetEvent(g_wake);
  ImGui::Spacing();

  if (int sys = g_set.hdz; choose("", {"아날로그", "HDZero"}, sys)) {
    g_set.hdz = sys;
    if (g_set.mhz) {
      if (const int ch = nearest(g_set.mhz, 30); ch >= 0) g_set.ch1 = ch + 1, g_set.mhz = mhz_of(ch);
      if (!g_sweep) tune();
    }
  }
  ImGui::Spacing();

  // the channels, a dot on each the last scan found something on
  const auto pilots = items(g_st, "pilots");
  const float gap = 4 * g_dpi, label = 20 * g_dpi, cell = (ImGui::GetContentRegionAvail().x - label - 7 * gap) / 8;
  const float x0 = ImGui::GetCursorPosX();
  for (int b = 0; b < 6; b++) {
    bool any = false;
    for (int i = 0; i < 8; i++) any |= usable(b * 8 + i);
    if (!any) continue;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kDim, "%c", kBand[b]);
    for (int i = 0; i < 8; i++) {
      const int ch = b * 8 + i;
      char id[16];
      std::snprintf(id, sizeof id, "%d##%d", i + 1, ch);
      ImGui::SameLine(x0 + label + i * (cell + gap));
      ImGui::BeginDisabled(!usable(ch));
      if (lit_button(id, {cell, 0}, g_set.ch1 == ch + 1)) pick(ch);
      ImGui::EndDisabled();
      ImGui::SetItemTooltip("%s · %d MHz", name_of(ch).c_str(), mhz_of(ch));
      for (const auto &p : pilots)
        if (nearest(num(p, "mhz"), 4) == ch) {
          const ImVec2 r = ImGui::GetItemRectMax();
          ImGui::GetWindowDrawList()->AddCircleFilled({r.x - 5 * g_dpi, ImGui::GetItemRectMin().y + 5 * g_dpi}, 3 * g_dpi, u32(kWarn));
        }
    }
  }
  ImGui::Spacing();
  ImGui::BeginDisabled(!running());
  const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
  const bool scanning = word(g_st, "mode") == "scan";
  ImGui::BeginDisabled(scanning);
  if (ImGui::Button(scanning ? "스캔 중…" : "스캔", {half, 0})) scan();
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (lit_button("스펙트럼", {half, 0}, g_sweep)) {
    if (!g_sweep) sweep();
    else g_sweep = false, resume();
  }
  ImGui::EndDisabled();
  if (lit_button(g_rec.on() ? "녹화 멈추기" : "녹화", {half, 0}, g_rec.on())) toggle_recording();
  ImGui::SameLine();
  if (ImGui::Button("녹화 폴더", {half, 0})) ShellExecuteW(nullptr, L"open", recordings().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  for (const auto &p : pilots) {
    const double mhz = num(p, "mhz");
    const bool hdz = word(p, "kind") == "hdzero";
    char s[96];
    std::snprintf(s, sizeof s, "%s %s  %.0f MHz  %.0f dB", hdz ? "HDZero" : "아날로그", word(p, "name").c_str(), mhz, num(p, "snr"));
    if (ImGui::Selectable(s, running() && std::fabs(num(g_st, "watch_hz") / 1e6 - mhz) < 1)) settle_on(mhz, hdz), tune();
  }
  ImGui::Spacing();

  if (ImGui::CollapsingHeader("화면")) {
    if (!g_set.hdz) choose("비율", {"4:3", "16:9"}, g_set.wide);
    choose("크기", {"맞춤", "늘리기", "꽉 채우기"}, g_set.fit);
    bool hit = check("색 번짐 줄이기 (콤 필터)", g_set.comb);
    hit |= check("선 부드럽게", g_set.smooth);
    hit |= check("HDZero OSD 보이기", g_set.osd);
    hit |= check("수직 동기 (찢어짐 없음, 느림)", g_set.vsync);
    if (hit) apply_picture();
  }
  if (ImGui::CollapsingHeader("수신")) {
    bool hit = choose("안테나", {"A만", "합치기", "좋은 쪽"}, g_set.diversity);
    hit |= choose("샘플 속도", {"40 MS/s", "20 MS/s"}, g_set.msps20);
    hit |= choose("게인", {"자동", "수동"}, g_set.manual_gain);
    if (g_set.manual_gain) {
      ImGui::SetNextItemWidth(-1);
      ImGui::SliderInt("##gain", &g_set.gain, 0, 45, "%d dB");
      hit |= ImGui::IsItemDeactivatedAfterEdit();
    }
    hit |= check("중심 비켜 맞추기", g_set.offset);
    hit |= check("사각지대 보정", g_set.blind);
    if (hit && apply_signal() && word(g_st, "mode") == "watch") tune(false);
  }
  if (running() && ImGui::CollapsingHeader("상태")) ImGui::TextWrapped("%s", stats().c_str());
  ImGui::Spacing();
  ImGui::PushStyleColor(ImGuiCol_Text, kDim);
  ImGui::TextWrapped("Tab 메뉴 · F11 전체 화면\n←→ 채널 · ↑↓ 밴드 · S 스캔 · R 녹화");
  ImGui::PopStyleColor();
  ImGui::End();
}

void centred(ImDrawList *d, ImVec2 mid, float size, ImU32 col, const std::string &s) {
  const ImVec2 t = ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, s.c_str());
  d->AddText(nullptr, size, {mid.x - t.x / 2, mid.y - t.y / 2}, col, s.c_str());
}

void draw_picture(ImVec2 at, ImVec2 size) {
  ULONGLONG t = 0;
  {
    std::lock_guard<std::mutex> l(g_pic.m);
    t = g_pic.t_ms;
  }
  const ULONGLONG age = GetTickCount64() - t;
  auto *d = ImGui::GetBackgroundDrawList();
  if (t && g_srv && age < 3000) {  // (the last one stays a while when the signal goes, dimmed)
    const float aspect = shape();
    float w = size.x, h = size.y;
    if (g_set.fit != 1) {
      if ((w / h > aspect) == (g_set.fit == 0)) w = h * aspect;
      else h = w / aspect;
    }
    const ImVec2 p{at.x + (size.x - w) / 2, at.y + (size.y - h) / 2};
    d->PushClipRect(at, {at.x + size.x, at.y + size.y});
    d->AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(g_srv.Get()))), p, {p.x + w, p.y + h},
                {0, 0}, {1, 1}, age < 700 ? IM_COL32_WHITE : IM_COL32(110, 110, 110, 255));
    d->PopClipRect();
    return;
  }
  const Words say = words();
  const ImVec2 mid{at.x + size.x / 2, at.y + size.y / 2};
  centred(d, mid, 34 * g_dpi, u32(ImVec4(1, 1, 1, 1), 0.85f), say.head);
  if (!g_menu) centred(d, {mid.x, mid.y + 40 * g_dpi}, 18 * g_dpi, u32(kDim), say.detail + "   (Tab: 메뉴)");
}

// How the recording is doing, at the top of the picture.
void draw_recording(ImVec2 at, ImVec2 size) {
  const std::string say = g_rec.says();
  if (say.empty()) return;
  const float text = 18 * g_dpi, r = 5 * g_dpi, dot = g_rec.on() ? 4 * r : 0;
  const float half = ImGui::GetFont()->CalcTextSizeA(text, FLT_MAX, 0, say.c_str()).x / 2;
  const ImVec2 mid{at.x + size.x / 2, at.y + 28 * g_dpi};
  auto *d = ImGui::GetForegroundDrawList();
  d->AddRectFilled({mid.x - half - dot - text, mid.y - text}, {mid.x + half + text, mid.y + text}, IM_COL32(0, 0, 0, 180), text);
  if (dot) d->AddCircleFilled({mid.x - half - 2 * r, mid.y}, r, IM_COL32(255, 70, 70, 255));
  centred(d, mid, text, IM_COL32_WHITE, say);
}

void draw_spectrum(ImVec2 at, ImVec2 size) {
  ImGui::SetNextWindowPos(at);
  ImGui::SetNextWindowSize(size);
  ImGui::Begin("spectrum", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                        ImGuiWindowFlags_NoBackground);
  const float pad = 24 * g_dpi, x0 = at.x + pad, x1 = at.x + size.x - pad, y0 = at.y + pad * 2, y1 = at.y + size.y - pad * 2;
  const double lo = span_lo(), hi = span_hi();
  const auto x = [&](double mhz) { return float(x0 + (mhz - lo) / (hi - lo) * (x1 - x0)); };
  const auto y = [&](double db) { return float(y1 - std::clamp((db + 2) / 38, 0.0, 1.0) * (y1 - y0)); };
  const float text = ImGui::GetFontSize();
  auto *d = ImGui::GetWindowDrawList();
  // the step under way, what it has recognised, the channels
  if (const double mid = num(g_band, "at_mhz"), w = num(g_band, "at_width_mhz") / 2; mid > 0)
    d->AddRectFilled({std::max(x0, x(mid - w)), y0}, {std::min(x1, x(mid + w)), y1}, IM_COL32(255, 255, 255, 10));
  for (const auto &s : items(g_band, "signals")) {
    const float a = std::max(x0, x(num(s, "lo_mhz"))), b = std::min(x1, x(num(s, "hi_mhz")));
    d->AddRectFilled({a, y0}, {b, y1}, u32(kWarn, yes(s, "active") ? 0.16f : 0.07f));
    centred(d, {(a + b) / 2, y0 + text}, text, u32(kWarn), word(s, "label"));
  }
  for (int ch = 0; ch < 48; ch++) {
    const bool shown = g_set.hdz ? hdz_has(ch) : ch / 8 == std::max(0, g_set.ch1 - 1) / 8;
    if (!shown || mhz_of(ch) < lo || mhz_of(ch) > hi) continue;
    const bool mine = g_set.ch1 == ch + 1;
    d->AddLine({x(mhz_of(ch)), y0}, {x(mhz_of(ch)), y1}, mine ? u32(kAccent, 0.8f) : IM_COL32(255, 255, 255, 34));
    centred(d, {x(mhz_of(ch)), y1 + text}, text, mine ? u32(kAccent) : u32(kDim), name_of(ch));
  }
  // the spectrum itself, with a gap where nothing has been seen
  d->PushClipRect({x0, y0}, {x1, y1});
  double mhz = num(g_band, "first_mhz");
  const double bin = num(g_band, "bin_mhz");
  ImVec2 last{-1, 0};
  for (const char *p = val(g_band, "db"); bin > 0 && *p && *p != ']'; p++) {
    if (*p == '[' || *p == ',') continue;
    char *e = nullptr;
    const double db = std::strtod(p, &e);
    if (e != p) {
      const ImVec2 now{x(mhz), y(db)};
      if (last.x >= 0) d->AddLine(last, now, u32(kAccent), 1.5f * g_dpi);
      last = now;
      p = e - 1;
    } else {  // null
      last.x = -1;
      p += 3;
    }
    mhz += bin;
  }
  d->PopClipRect();
  d->AddLine({x0, y1}, {x1, y1}, IM_COL32(255, 255, 255, 60));
  const auto carriers = items(g_band, "carriers");
  for (const auto &c : carriers) {
    char s[32];
    std::snprintf(s, sizeof s, "%.0f · %.0f dB", num(c, "mhz"), num(c, "snr"));
    centred(d, {x(num(c, "mhz")), y(num(c, "snr")) - text}, text, IM_COL32_WHITE, s);
  }
  // a click goes to the signal there, or to the channel
  if (ImGui::IsWindowHovered()) {
    const float mx = ImGui::GetIO().MousePos.x;
    double f = std::clamp(lo + (mx - x0) / (x1 - x0) * (hi - lo), lo, hi);
    bool hdz = g_set.hdz;
    for (const auto &c : carriers)
      if (std::fabs(num(c, "mhz") - f) < 8) {
        f = num(c, "mhz");
        hdz |= word(c, "kind") == "hdzero";
        break;
      }
    if (const int ch = nearest(f, 6); ch >= 0) f = mhz_of(ch);
    d->AddLine({x(f), y0}, {x(f), y1}, IM_COL32(255, 255, 255, 110));
    centred(d, {x(f), y0 - text}, text, IM_COL32_WHITE, channel_text(f));
    if (ImGui::IsMouseClicked(0)) settle_on(f, hdz), tune();
  }
  ImGui::End();
}

void toggle_full_screen(HWND hwnd) {
  static WINDOWPLACEMENT was{sizeof was, 0, 0, {}, {}, {}};
  const LONG style = GetWindowLongW(hwnd, GWL_STYLE);
  MONITORINFO mi{sizeof mi, {}, {}, 0};
  if (style & WS_OVERLAPPEDWINDOW) {
    GetWindowPlacement(hwnd, &was);
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi);
    const RECT &r = mi.rcMonitor;
    SetWindowLongW(hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
    SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  } else {
    SetWindowLongW(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
    SetWindowPlacement(hwnd, &was);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  }
}

void keys(HWND hwnd) {
  const ImGuiIO &io = ImGui::GetIO();
  const auto hit = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
  const bool full = !(GetWindowLongW(hwnd, GWL_STYLE) & WS_OVERLAPPEDWINDOW);
  if (hit(ImGuiKey_F11) || (io.KeyAlt && hit(ImGuiKey_Enter)) || (full && hit(ImGuiKey_Escape)) ||
      (!io.WantCaptureMouse && ImGui::IsMouseDoubleClicked(0)))
    toggle_full_screen(hwnd);
  if (hit(ImGuiKey_Tab) || (!io.WantCaptureMouse && ImGui::IsMouseClicked(1))) g_menu = !g_menu;
  if (hit(ImGuiKey_RightArrow)) step_channel(1);
  if (hit(ImGuiKey_LeftArrow)) step_channel(-1);
  if (hit(ImGuiKey_DownArrow)) step_channel(8);
  if (hit(ImGuiKey_UpArrow)) step_channel(-8);
  for (int i = 0; i < 8; i++)
    if (const int ch = std::max(0, g_set.ch1 - 1) / 8 * 8 + i; hit(ImGuiKey(ImGuiKey_1 + i)) && usable(ch)) pick(ch);
  if (hit(ImGuiKey_S) && running()) scan();
  if (hit(ImGuiKey_R)) toggle_recording();
  // the pointer out of the way of the picture
  static double moved = 0;
  if (io.MouseDelta.x || io.MouseDelta.y) moved = ImGui::GetTime();
  if (!g_menu && ImGui::GetTime() - moved > 2) ImGui::SetMouseCursor(ImGuiMouseCursor_None);
}

void draw(HWND hwnd) {
  upload();
  ImGui_ImplDX11_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::NewFrame();
  keys(hwnd);
  const ImVec2 all = ImGui::GetIO().DisplaySize;
  const float w = g_menu ? std::min(330 * g_dpi, all.x) : 0;
  const ImVec2 at{w, 0}, size{std::max(1.f, all.x - w), all.y};
  if (g_sweep && running()) draw_spectrum(at, size);
  else draw_picture(at, size);
  draw_recording(at, size);
  if (g_menu) draw_menu(w);
  ImGui::Render();
  if (!g_rtv) {
    Com<ID3D11Texture2D> back;
    if (FAILED(g_swap->GetBuffer(0, IID_PPV_ARGS(&back)))) return;
    g_dev->CreateRenderTargetView(back.Get(), nullptr, &g_rtv);
  }
  const float black[4] = {0, 0, 0, 1};
  g_ctx->OMSetRenderTargets(1, g_rtv.GetAddressOf(), nullptr);
  g_ctx->ClearRenderTargetView(g_rtv.Get(), black);
  ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
  if (g_set.vsync) g_swap->Present(1, 0);
  else g_swap->Present(0, g_swap_flags ? DXGI_PRESENT_ALLOW_TEARING : 0);
  // until the graphics chip is done with it: where that one is busy or slow, the next to go up is then the newest
  // picture there is by then, not one that has waited behind this
  static const HANDLE drawn = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  if (g_dxgi && SUCCEEDED(g_dxgi->EnqueueSetEvent(drawn))) WaitForSingleObject(drawn, 100);
}

LRESULT CALLBACK on_message(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return TRUE;
  switch (msg) {
    case WM_SIZE:
      if (g_swap && wp != SIZE_MINIMIZED) {
        g_rtv.Reset();
        g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
        g_swap->ResizeBuffers(0, LOWORD(lp), HIWORD(lp), DXGI_FORMAT_UNKNOWN, g_swap_flags);
      }
      return 0;
    case WM_SYSCOMMAND:
      if ((wp & 0xfff0) == SC_KEYMENU) return 0;
      break;
    case WM_ENDSESSION:  // (Windows shuts down)
      if (wp) g_rec.finish();
      return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

// HDZero's OSD font (app.rc: the Android app's assets/osd/BTFL_000.bmp, 24 bits a pixel, bottom line first).
void load_osd_font() {
  auto *bmp = static_cast<HBITMAP>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
  BITMAP b{};
  if (!bmp || !GetObjectW(bmp, sizeof b, &b) || b.bmBitsPixel != 24 || !b.bmBits) return KP_LOGW("osd: no font");
  std::vector<uint32_t> px;
  for (int y = b.bmHeight - 1; y >= 0; y--)
    for (int x = 0; x < b.bmWidth; x++) {
      const uint8_t *p = static_cast<const uint8_t *>(b.bmBits) + size_t(y) * b.bmWidthBytes + x * 3;
      px.push_back(0xff000000u | p[2] << 16 | p[1] << 8 | p[0]);
    }
  if (!g_radio->set_osd_font(px.data(), b.bmWidth, b.bmHeight)) KP_LOGW("osd: font not taken");
  DeleteObject(bmp);
}

// A second of white over red and blue, recorded and read back.
bool recording_works() {
  wchar_t dir[MAX_PATH] = L"";
  GetTempPathW(std::size(dir), dir);
  const std::wstring file = std::wstring(dir) + L"fpvdroid_selftest.mp4";
  std::vector<uint32_t> px(720 * 484);
  for (size_t i = 0; i < px.size(); i++) px[i] = i < px.size() / 4 ? 0xffffff : i % 720 < 360 ? 0x0000ff : 0xff0000;
  Recorder r;
  r.start(file);
  for (int i = 0; i < 60; i++) r.add(reinterpret_cast<uint8_t *>(px.data()), 720, 484, 4.f / 3), Sleep(16);
  r.finish();
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  Com<IMFSourceReader> in;
  Com<IMFMediaType> t;
  constexpr DWORD kVideo = MF_SOURCE_READER_FIRST_VIDEO_STREAM;
  if (FAILED(MFCreateSourceReaderFromURL(file.c_str(), nullptr, &in)) || FAILED(MFCreateMediaType(&t)) ||
      FAILED(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) || FAILED(t->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12)) ||
      FAILED(in->SetCurrentMediaType(kVideo, nullptr, t.Get())))
    return false;
  int n = 0;
  LONGLONG end = 0;
  bool right = true;
  for (;;) {
    DWORD flags = 0;
    LONGLONG at = 0;
    Com<IMFSample> s;
    if (FAILED(in->ReadSample(kVideo, 0, nullptr, &flags, &at, &s)) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
    if (!s) continue;
    n++, end = at;
    UINT32 w = 0, h = 0;  // (with the encoder's margins: 656 x 496)
    Com<IMFMediaBuffer> b;
    BYTE *y = nullptr;
    if (FAILED(in->GetCurrentMediaType(kVideo, t.ReleaseAndGetAddressOf())) ||
        FAILED(MFGetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, &w, &h)) || FAILED(s->ConvertToContiguousBuffer(&b)) ||
        FAILED(b->Lock(&y, nullptr, nullptr)))
      return false;
    const auto is = [&](int col, int row, int grey) { return std::abs(y[row * w + col] - grey) < 10; };
    right &= w == 656 && h == 496 && is(323, 60, 235) && is(160, 300, 82) && is(480, 300, 41);
    b->Unlock();
  }
  in.Reset();
  DeleteFileW(file.c_str());
  return right && n > 50 && end > 8000000 && end < 60000000;
}

// --selftest: what can be told without a window or an adapter (exit code 0: all right).
int self_test() {
  const std::string s = R"({"mode":"watch","open":true,"dead":false,"video":{"locked":true,"fps":59.9},"pilots":[{"mhz":5769.2,"kind":"analog"},{"mhz":5880,"kind":"hdzero"}],"db":[1.5,null,-2]})";
  bool ok = word(s, "mode") == "watch" && yes(s, "open") && !yes(s, "dead") && num(s, "fps") == 59.9 && num(s, "nope") == 0;
  const auto p = items(s, "pilots");
  ok &= p.size() == 2 && num(p[0], "mhz") == 5769.2 && word(p[1], "kind") == "hdzero" && items(s, "nope").empty();
  ok &= nearest(5769.2, 4) == 3 && name_of(3) == "R4" && nearest(5880, 4) == 6 && nearest(5000, 4) == -1;
  g_set.ch1 = 9;  // F1: F8 now comes before R7
  ok &= name_of(nearest(5880, 4)) == "F8";
  g_set.hdz = 1;  // ... but is not HDZero's
  ok &= name_of(nearest(5880, 4)) == "R7";
  ok &= recording_works();
  return ok ? 0 : 1;
}
}  // namespace

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR cmd, int show) {
  if (std::strstr(cmd, "--selftest")) return self_test();
  wchar_t exe[MAX_PATH * 4] = L"";
  GetModuleFileNameW(nullptr, exe, std::size(exe));
  const std::wstring dir(exe, std::max<size_t>(std::wstring(exe).find_last_of(L'\\'), 1));
  SetCurrentDirectoryW(dir.c_str());
  const std::wstring ini = dir + L"\\fpvforlaptap.ini";
  keep(ini, false);
  if (std::freopen("fpvforlaptap.log", "w", stderr)) std::setvbuf(stderr, nullptr, _IONBF, 0);

  // the stream cannot wait: 1 ms timers, and no power saving even behind other windows; and the screen stays on
  timeBeginPeriod(1);
  SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
  PROCESS_POWER_THROTTLING_STATE power{PROCESS_POWER_THROTTLING_CURRENT_VERSION,
                                       PROCESS_POWER_THROTTLING_EXECUTION_SPEED | PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION, 0};
  SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &power, sizeof power);
  SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED);

  ImGui_ImplWin32_EnableDpiAwareness();
  g_dpi = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY));
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof wc;
  wc.lpfnWndProc = on_message;
  wc.hInstance = inst;
  wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
  wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
  wc.lpszClassName = L"fpvforlaptap";
  RegisterClassExW(&wc);
  const HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"fpvforlaptap", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                    int(1290 * g_dpi), int(760 * g_dpi), nullptr, nullptr, inst, nullptr);
  ImmAssociateContext(hwnd, nullptr);  // (the letter keys work with the keyboard on Korean, too)
  const BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
  if (!create_device(hwnd)) {
    MessageBoxW(hwnd, L"그래픽 장치(Direct3D 11)를 열지 못했어요.", L"fpvforlaptap", MB_ICONERROR);
    return 1;
  }

  ImGui::CreateContext();
  ImGuiIO &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  char fonts[MAX_PATH] = "";
  GetWindowsDirectoryA(fonts, sizeof fonts);
  io.Fonts->AddFontFromFileTTF((std::string(fonts) + "\\Fonts\\malgun.ttf").c_str());
  ImGuiStyle &st = ImGui::GetStyle();
  st.FontSizeBase = 16;
  st.FrameRounding = st.GrabRounding = 5;
  st.FramePadding = {8, 5};
  st.ItemSpacing = {6, 6};
  st.WindowPadding = {14, 14};
  st.WindowBorderSize = 0;
  st.Colors[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.08f, 0.09f, 1);
  st.Colors[ImGuiCol_Button] = st.Colors[ImGuiCol_FrameBg] = st.Colors[ImGuiCol_Header] = ImVec4(0.17f, 0.19f, 0.21f, 1);
  st.Colors[ImGuiCol_ButtonHovered] = st.Colors[ImGuiCol_FrameBgHovered] = st.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.24f, 0.27f, 0.30f, 1);
  st.Colors[ImGuiCol_ButtonActive] = st.Colors[ImGuiCol_FrameBgActive] = st.Colors[ImGuiCol_HeaderActive] = ImVec4(0.30f, 0.34f, 0.37f, 1);
  st.Colors[ImGuiCol_CheckMark] = st.Colors[ImGuiCol_SliderGrab] = st.Colors[ImGuiCol_SliderGrabActive] = kAccent;
  st.ScaleAllSizes(g_dpi);
  st.FontScaleDpi = g_dpi;
  ImGui_ImplWin32_Init(hwnd);
  ImGui_ImplDX11_Init(g_dev.Get(), g_ctx.Get());

  g_radio = std::make_unique<kp::Radio>(on_frame);
  load_osd_font();
  std::thread link(link_loop);
  ShowWindow(hwnd, show);

  Link was = Link::NoAdapter;
  ULONGLONG polled = 0;
  for (bool on = true; on;) {
    MsgWaitForMultipleObjects(1, &g_new_frame, FALSE, 33, QS_ALLINPUT);
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
      if (m.message == WM_QUIT) on = false;
      TranslateMessage(&m);
      DispatchMessageW(&m);
    }
    if (!on || IsIconic(hwnd)) continue;
    const Link now = g_link;
    if (now == Link::Running && was != Link::Running) {
      apply_picture();
      apply_signal();
      resume();
    }
    was = now;
    if (GetTickCount64() - polled >= 250) polled = GetTickCount64(), poll_status();
    draw(hwnd);
  }

  keep(ini, true);
  g_rec.finish();
  // the adapter let go of, unless it hangs
  std::thread([] { Sleep(20000), TerminateProcess(GetCurrentProcess(), 1); }).detach();
  g_quit = true;
  SetEvent(g_wake);
  link.join();
  g_radio.reset();
  ImGui_ImplDX11_Shutdown();
  ImGui_ImplWin32_Shutdown();
  return 0;
}
