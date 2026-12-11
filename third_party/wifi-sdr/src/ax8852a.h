// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AU (Wi-Fi 6: the TP-Link Archer TX20U Plus) as a receiver, on USB 3 and the 5 GHz band. devourer does not
// know the chip: the bring-up is Linux rtw89's, kept as a list of register operations (ax8852a_tables.h), and in
// place of a firmware the chip's CPU runs a small program (tools/ax8852a/strm.S) that sends what the baseband's logic
// analyser records. The samples come as the 8812BU's do (8 bytes: both paths' 12-bit I and Q), and so do the banks.
// Nothing is transmitted, and nothing permanent (efuse) written.
#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>

#include "session.h"
#include "stream88xx.h"

namespace wsdr {

namespace ax { struct Op; }

// What this chip puts into its samples by itself: a DC (up to ~80 counts, where its noise is 35; another at every
// gain) and tones of its 160 MHz clock (5760 MHz: as strong as the noise of the whole 40 MHz). All of it lies on the
// 5 MHz grid the hardware centres are on, so it comes again every 8 samples (40 MS/s; a fraction of that below): the
// mean of every 8th sample, over some 64 banks, is taken off.
class OwnNoise {
public:
  void start() { _n = 0; } // another gain, or the samples do not follow on
  void take_off(uint64_t *w, size_t n); // a bank's words, in place
  float power() const { return _power; } // the mean of I^2 + Q^2 of the louder path in the last of them

private:
  float _power = 0;
  float _mean[8][4] = {}; // [the sample's place in its 8][A's I, Q, B's I, Q]
  int _n = 0;             // the banks it is of (at most 64)
};

// Its own gain control, under the gain the app asks for: that knows two gains 15 dB apart, where a transmitter a metre
// away wants 32 dB less than the upper one. FM has one size and only must not be clipped (at 2047), so this goes down a
// step of the chip's amplifier (7 to 9 dB) when 20 ms are too large on the whole, and up one after a fifth of a second
// with room: the noise is 12 counts at every gain but the highest two, so what is small is also noisy.
// ponytail: FM's limits for HDZero as well; lower ones (OFDM has peaks) when one is flown a metre away.
class Agc {
public:
  static constexpr float kLoud = 1400, kQuiet = 350; // counts rms
  static constexpr int kStep = 8, kMost = 48;
  int down() const { return _down; } // dB
  bool bank(float power, std::chrono::steady_clock::time_point now); // true: down() has changed

private:
  std::chrono::steady_clock::time_point _t0{};
  float _sum = 0;
  int _n = 0, _calm = 0, _down = 0;
};

class Ax8852a {
public:
  static constexpr int kTopIgi = 0x40; // its highest gain, on Receiver::igi_for's scale (the 8812BU's noise level there)

  explicit Ax8852a(const OpenOpts &o); // the adapter o.pid / bus / port name; throws OpenError
  ~Ax8852a();
  Ax8852a(const Ax8852a &) = delete;
  Ax8852a &operator=(const Ax8852a &) = delete;
  libusb_device_handle *handle() const { return _h; }
  bool superspeed() const;
  bool alive(); // still answering?
  // As Stream8822b::run, on channel ch. Brings the chip up first where it is not (under a second). Throws on a fault.
  StreamStats run(int ch, const StreamCfg &c,
                  const std::function<bool(const uint8_t *bank, const BankInfo &)> &on_bank,
                  const std::atomic<bool> *stop);

private:
  void read(uint32_t a, void *p, uint16_t n);
  void write(uint32_t a, const void *p, uint16_t n);
  uint32_t r32(uint32_t a);
  void w32(uint32_t a, uint32_t v) { write(a, &v, 4); }
  void m32(uint32_t a, uint32_t mask, uint32_t v) { w32(a, (r32(a) & ~mask) | v); }
  void poll(uint32_t a, uint32_t mask, uint32_t want, uint16_t bytes = 4);
  uint32_t mem(uint32_t a); // where the chip's memory address a is to be read and written
  void play(const ax::Op *o, size_t n);
  void bring_up();
  void tune(int ch, bool wide);
  void gain(int down); // dB under its highest

  libusb_context *_ctx = nullptr;
  libusb_device_handle *_h = nullptr;
  uint32_t _page = 0; // mem()'s window
  bool _up = false;
  int _ch = 0;        // as tuned (0: not yet)
  bool _wide = false;
};

} // namespace wsdr
