// The picture into an MP4 file (H.264), by Windows' own encoder (Media Foundation). On a thread of its own: the one the
// pictures come on must not wait for it.
#pragma once
#include <windows.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "log.h"

class Recorder {
  template <class T> using Com = Microsoft::WRL::ComPtr<T>;
  using clk = std::chrono::steady_clock;

public:
  ~Recorder() { finish(); }
  bool on() const { return _on; }
  // Into this file, which the first picture to come opens: it can be told to start before the transmitter is on.
  void start(std::wstring file) {
    finish();
    _file = std::move(file);
    _length = -1;
    {
      std::lock_guard<std::mutex> l(_m);
      _queue.clear();
      _on = true;
    }
    _thread = std::thread([this] { run(); });
  }
  void stop() {
    {
      std::lock_guard<std::mutex> l(_m);
      _on = false;
    }
    _come.notify_one();
  }
  void finish() {  // ... and the file is whole
    stop();
    if (_thread.joinable()) _thread.join();
  }
  // A picture: R, G, B, x; its shape on the screen.
  void add(const uint8_t *px, int w, int h, float aspect) {
    if (!_on) return;
    {
      std::lock_guard<std::mutex> l(_m);
      if (_queue.size() >= 30) return;  // (the encoder does not keep up)
      _queue.push_back({std::vector<uint8_t>(px, px + size_t(w) * h * 4), w, h, aspect, clk::now()});
    }
    _come.notify_one();
  }
  // What there is to say of it on the picture ("": nothing).
  std::string says() {
    if (_on) {
      if (_length < 0) return "영상이 나오면 녹화를 시작해요";
      const int s = static_cast<int>(_length / 10000000);
      char text[32];
      std::snprintf(text, sizeof text, "녹화 %d:%02d", s / 60, s % 60);
      return text;
    }
    std::lock_guard<std::mutex> l(_m);
    return clk::now() < _until ? _said : "";
  }

private:
  struct Shot {
    std::vector<uint8_t> px;
    int w, h;
    float aspect;
    clk::time_point at;
  };

  static void ok(HRESULT hr) {
    if (FAILED(hr)) throw hr;
  }

  bool next(Shot &s) {
    std::unique_lock<std::mutex> l(_m);
    _come.wait(l, [&] { return !_queue.empty() || !_on; });
    if (_queue.empty()) return false;
    s = std::move(_queue.front());
    _queue.pop_front();
    return true;
  }

  // num / den: its pictures a second.
  static Com<IMFSinkWriter> open(const std::wstring &file, int w, int h, int num, int den) {
    Com<IMFSinkWriter> out;
    Com<IMFMediaType> to, from;
    Com<IMFAttributes> how;
    DWORD stream;  // (0)
    ok(MFCreateAttributes(&how, 1));
    ok(how->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE));  // (the graphics chip's encoder, where it has one)
    ok(MFCreateSinkWriterFromURL(file.c_str(), nullptr, how.Get(), &out));
    ok(MFCreateMediaType(&to));
    ok(MFCreateMediaType(&from));
    for (const auto &t : {to, from}) {
      ok(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
      ok(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
      ok(MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, w, h));
      ok(MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, num, den));
      ok(MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    }
    ok(to->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264));
    ok(to->SetUINT32(MF_MT_AVG_BITRATE, w * h * 16));  // (analog 16:9: 6.7 Mbit/s, 50 MB a minute)
    ok(to->SetUINT32(MF_MT_MPEG2_PROFILE, 100));       // (High)
    ok(from->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32));
    ok(from->SetUINT32(MF_MT_DEFAULT_STRIDE, w * 4));  // (its top line first)
    ok(out->AddStream(to.Get(), &stream));
    ok(out->SetInputMediaType(stream, from.Get(), nullptr));
    ok(out->BeginWriting());
    return out;
  }

  // At the file's size, B first.
  static void fit(const Shot &s, uint32_t *to, int w, int h) {
    const int step = (s.w << 16) / w;
    for (int y = 0; y < h; y++) {
      const auto *line = reinterpret_cast<const uint32_t *>(s.px.data()) + static_cast<size_t>(y * s.h / h) * s.w;
      for (int x = 0, at = step / 2 - 32768; x < w; x++, at += step) {
        const int p = std::clamp(at, 0, ((s.w - 1) << 16) - 1);
        const uint32_t a = line[p >> 16], b = line[(p >> 16) + 1], f = p >> 8 & 255;
        const uint32_t rb = ((a & 0xff00ff) * (256 - f) + (b & 0xff00ff) * f) >> 8 & 0xff00ff;
        const uint32_t g = ((a & 0xff00) * (256 - f) + (b & 0xff00) * f) >> 8 & 0xff00;
        *to++ = rb >> 16 | g | rb << 16;
      }
    }
  }

  void run() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Com<IMFSinkWriter> out;
    HRESULT hr = S_OK;
    try {
      ok(MFStartup(MF_VERSION));
      Shot s;
      clk::time_point t0, last;
      int w = 0, h = 0, num = 60000, den = 1001;
      int64_t n = -1;  // the picture's place in the file
      while (next(s)) {
        if (!out) {  // square pixels: an analog picture has 720 across whatever its shape
          h = s.h & ~1;
          w = 2 * static_cast<int>(std::lround(h * s.aspect / 2));
          if (s.h == 576) num = 50, den = 1;  // (PAL)
          out = open(_file, w, h, num, den);
          t0 = last = s.at;
        }
        t0 += std::max(clk::duration::zero(), s.at - last - std::chrono::seconds(1));  // (a second of a time without any)
        last = s.at;
        // Evenly, though they come a little early and late; up to three places from where the clock has it.
        const int64_t now = std::llround(std::chrono::duration<double>(s.at - t0).count() * num / den);
        if (n > now + 3) continue;  // (HDZero at 90 a second)
        n = std::max(n + 1, now - 3);
        const int64_t at = (2 * n + 1) * 5000000 * den / num;  // 100 ns
        Com<IMFMediaBuffer> b;
        Com<IMFSample> sample;
        BYTE *to;
        ok(MFCreateMemoryBuffer(w * h * 4, &b));
        ok(b->Lock(&to, nullptr, nullptr));
        fit(s, reinterpret_cast<uint32_t *>(to), w, h);
        ok(b->Unlock());
        ok(b->SetCurrentLength(w * h * 4));
        ok(MFCreateSample(&sample));
        ok(sample->AddBuffer(b.Get()));
        ok(sample->SetSampleTime(at));
        ok(sample->SetSampleDuration(10000000LL * den / num));
        ok(out->WriteSample(0, sample.Get()));
        _length = at;
      }
    } catch (HRESULT e) {
      hr = e;
    }
    const bool any = out != nullptr;
    if (out) {
      const HRESULT end = out->Finalize();
      if (SUCCEEDED(hr)) hr = end;
      out.Reset();
    }
    CoUninitialize();
    KP_LOGI("record: %lld ms, result 0x%08lx", static_cast<long long>(_length / 10000), static_cast<unsigned long>(hr));
    char failed[64];
    std::snprintf(failed, sizeof failed, "녹화하지 못했어요 (0x%08lX)", static_cast<unsigned long>(hr));
    std::lock_guard<std::mutex> l(_m);
    _on = false;
    _said = FAILED(hr) ? failed : any ? "저장했어요. '녹화 폴더'를 누르면 볼 수 있어요" : "녹화한 영상이 없어요";
    _until = clk::now() + std::chrono::seconds(5);
  }

  std::atomic<bool> _on{false};
  std::atomic<int64_t> _length{-1};  // 100 ns (-1: nothing yet)
  std::wstring _file;
  std::thread _thread;
  std::mutex _m;  // what follows
  std::condition_variable _come;
  std::deque<Shot> _queue;
  std::string _said;
  clk::time_point _until;
};
