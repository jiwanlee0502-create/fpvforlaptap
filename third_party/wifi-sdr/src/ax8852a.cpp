// SPDX-License-Identifier: GPL-2.0-only
#include "ax8852a.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "ax8852a_tables.h"
#include "bulkin88xx.h"

namespace wsdr {

using clk = std::chrono::steady_clock;

namespace {
constexpr uint32_t kProgramAt = 0x18970000; // the chip program, ...
constexpr uint32_t kState = 0x18E20000;     // ... and the block it shares with us (strm.S):
constexpr uint32_t kAlive = kState, kHeld = kState + 20, kDesc = kState + 64, kLaCfg = kState + 68, kRun = kState + 76;
constexpr uint32_t kLaRing = 0x31801;       // LA_CFG: on, its ring the packet memory's 0x30000..0x70000
constexpr size_t kChunk = 16384;            // the program sends that ring in chunks of this size, ...
constexpr uint32_t kHead = 0x0a003ff0;      // ... each with this (its packet descriptor) and its number on its first sample
constexpr int kPacket = 17 * 1024;          // a transfer's size: room for the empty packet that ends a chunk

constexpr uint32_t rf(int path, uint32_t reg) { return 0x1c000 + 0x1000 * path + 4 * reg; }
} // namespace

void OwnNoise::take_off(uint64_t *w, size_t n) {
  typedef uint64_t Two __attribute__((vector_size(16)));
  typedef int16_t Eight __attribute__((vector_size(16)));
  typedef uint16_t Wrap __attribute__((vector_size(16)));
  constexpr size_t kStride = 64; // 8 samples in so many are looked at
  _n = std::min(_n + 1, 64); // (256: the clock's tones wander too much for it)
  Eight mean[4]; // of two samples each, in 16ths of a count
  float power[2] = {};
  for (int j = 0; j < 8; j++)
    for (int k = 0; k < 4; k++) {
      int32_t sum = 0;
      int64_t squares = 0;
      for (size_t i = j; i < n; i += kStride) {
        const int32_t v = static_cast<int32_t>(static_cast<uint32_t>(w[i] >> 12 * k) << 20) >> 20;
        sum += v;
        squares += v * v;
      }
      power[k / 2] += static_cast<float>(squares);
      _mean[j][k] += (static_cast<float>(sum) * kStride / n - _mean[j][k]) / _n;
      mean[j / 2][j % 2 * 4 + k] = static_cast<int16_t>(std::lround(_mean[j][k] * 16));
    }
  _power = std::max(power[0], power[1]) * kStride / (8 * n);
  for (size_t i = 0; i + 2 <= n; i += 2) {
    Two x;
    std::memcpy(&x, w + i, 16);
    // the four 12-bit values at the top of 16 bits each, where a subtraction saturates as the ADC does
    x = (x << 4 & 0xfff0) | (x << 8 & 0xfff00000) | (x << 12 & 0xfff000000000) | (x << 16 & 0xfff0000000000000);
    const Eight a = (Eight)x, m = mean[i / 2 % 4], t = (Eight)((Wrap)a - (Wrap)m), over = ((a ^ m) & (a ^ t)) >> 15;
    x = (Two)((t & ~over) | ((a >> 15 ^ 0x7fff) & over));
    x = (x >> 4 & 0xfff) | (x >> 8 & 0xfff000) | (x >> 12 & 0xfff000000) | (x >> 16 & 0xfff000000000);
    std::memcpy(w + i, &x, 16);
  }
}

bool Agc::bank(float power, clk::time_point now) {
  _sum += power;
  _n++;
  if (now - _t0 < std::chrono::milliseconds(20))
    return false;
  const float p = _sum / _n;
  _sum = 0;
  _n = 0;
  _t0 = now;
  _calm = p < kQuiet * kQuiet ? _calm + 1 : 0;
  const int to = p > kLoud * kLoud ? std::min(_down + kStep, kMost) : _calm >= 10 ? std::max(_down - kStep, 0) : _down;
  if (to == _down)
    return false;
  _down = to;
  _calm = 0;
  return true;
}

Ax8852a::Ax8852a(const OpenOpts &o) {
  if (libusb_init(&_ctx) < 0)
    throw std::runtime_error("libusb_init failed");
  std::unique_ptr<libusb_context, void (*)(libusb_context *)> ctx(_ctx, libusb_exit);
  _h = open_adapter(_ctx, o);
  if (const int rc = libusb_claim_interface(_h, 0)) {
    libusb_close(_h);
    throw OpenError(OpenError::Busy, std::string("claim failed (adapter busy?): ") + libusb_error_name(rc));
  }
  ctx.release();
}

Ax8852a::~Ax8852a() {
  libusb_close(_h);
  libusb_exit(_ctx);
}

bool Ax8852a::superspeed() const { return libusb_get_device_speed(libusb_get_device(_h)) >= LIBUSB_SPEED_SUPER; }

bool Ax8852a::alive() {
  try {
    r32(0xf0);
    return true;
  } catch (const std::exception &) {
    return false;
  }
}

// (n: at most 256, the chip refuses more at USB 3)
void Ax8852a::read(uint32_t a, void *p, uint16_t n) {
  const int rc = libusb_control_transfer(_h, 0xc0, 5, a & 0xffff, a >> 16, static_cast<uint8_t *>(p), n, 500);
  if (rc != n)
    throw std::runtime_error("register read: " + std::string(rc < 0 ? libusb_error_name(rc) : "short"));
}

void Ax8852a::write(uint32_t a, const void *p, uint16_t n) {
  const int rc = libusb_control_transfer(_h, 0x40, 5, a & 0xffff, a >> 16,
                                         static_cast<uint8_t *>(const_cast<void *>(p)), n, 500);
  if (rc != n)
    throw std::runtime_error("register write: " + std::string(rc < 0 ? libusb_error_name(rc) : "short"));
}

uint32_t Ax8852a::r32(uint32_t a) {
  uint32_t v;
  read(a, &v, 4);
  return v;
}

void Ax8852a::poll(uint32_t a, uint32_t mask, uint32_t want, uint16_t bytes) {
  const auto end = clk::now() + std::chrono::milliseconds(500);
  uint32_t v = 0;
  for (read(a, &v, bytes); (v & mask) != want; read(a, &v, bytes))
    if (clk::now() > end) {
      char s[80];
      std::snprintf(s, sizeof s, "bring-up: register %x has %x, not %x (of %x)", a, v & mask, want, mask);
      throw std::runtime_error(s);
    }
}

uint32_t Ax8852a::mem(uint32_t a) {
  if (const uint32_t page = a & ~0x3ffffu; page != _page)
    w32(0xc04, _page = page);
  return 0x40000 + (a & 0x3ffff);
}

void Ax8852a::play(const ax::Op *o, size_t n) {
  for (const ax::Op *const end = o + n; o < end; o++)
    switch (o->k) {
    case ax::W8: write(o->a, &o->v, 1); break;
    case ax::W16: write(o->a, &o->v, 2); break;
    case ax::W32: w32(o->a, o->v); break;
    case ax::M8: {
      uint8_t v;
      read(o->a, &v, 1);
      v = static_cast<uint8_t>((v & ~o->m) | o->v);
      write(o->a, &v, 1);
      break;
    }
    case ax::M32: m32(o->a, o->m, o->v); break;
    case ax::P8: poll(o->a, o->m, o->v, 1); break;
    case ax::P32: poll(o->a, o->m, o->v); break;
    case ax::US:
      for (const auto until = clk::now() + std::chrono::microseconds(o->a); clk::now() < until;) {
      }
      break;
    case ax::CP: { // one field copied into the next row's
      const uint32_t v = (r32(o->a) & o->m) >> std::countr_zero(o->m);
      o++;
      m32(o->a, o->m, v << std::countr_zero(o->m));
      break;
    }
    case ax::CPD: break;
    }
}

void Ax8852a::bring_up() {
  if (r32(0x40) & 1u << 19) { // left in its boot mode
    m32(0x04, 1u << 8, 0);
    m32(0xf4, 1u << 10, 0);
    m32(0x40, 1u << 19, 0);
    m32(0x1c, 1u << 6, 0);
  }
  try {
    play(ax::kOff, std::size(ax::kOff));
  } catch (const std::exception &) { // (it was off, or as good as)
  }
  play(ax::kInit, std::size(ax::kInit));
  _page = 0;
  _ch = 0;
  // its CPU: the ROM jumps where 0x18E0BFB4 says
  const auto *prog = reinterpret_cast<const uint8_t *>(ax::kProgram);
  for (size_t i = 0; i < sizeof ax::kProgram; i += 256)
    write(mem(kProgramAt + i), prog + i, static_cast<uint16_t>(std::min<size_t>(256, sizeof ax::kProgram - i)));
  for (uint32_t i = 0; i < 96; i += 4)
    w32(mem(kState + i), 0);
  w32(mem(kDesc), kHead);
  w32(mem(kLaCfg), kLaRing);
  w32(mem(0x18E0BFB4), kProgramAt | 0xA0000000);
  m32(0x08, 1u << 14, 1u << 14);
  m32(0x1e0, 7, 0);
  uint16_t why;
  read(0x1e6, &why, 2);
  why = static_cast<uint16_t>((why & ~7) | 1);
  write(0x1e6, &why, 2);
  m32(0x88, 2, 2);
  poll(mem(kAlive), ~0u, 1);
}

void Ax8852a::tune(int ch, bool wide) {
  for (int p : {0, 1})
    m32(rf(p, 0x18), 0x303ff, 0x10100 | ch);
  m32(0x14974, 3u << 30, wide ? 1u << 30 : 0);
  for (int p : {0, 1})
    m32(rf(p, 0x18), 0xc00, wide ? 0x800 : 0xc00);
  for (uint32_t v : {2, 0, 2}) // the baseband's reset
    m32(0x10704, 2, v);
  play(ax::kDck, std::size(ax::kDck));
  _ch = ch;
  _wide = wide;
}

// The first stage's steps (3 bits) and the last one's (5 bits).
void Ax8852a::gain(int down) {
  down = std::clamp(down, 0, 55);
  const int lna = 6 - down / 8, last = 31 - down % 8; // steps of some 8 dB and of 1 dB
  for (int p : {0, 1}) {
    m32(rf(p, 5), 1, 0); // by hand
    m32(rf(p, 0), 0xfffff, 0x34401 | lna << 11 | last << 5);
  }
}

StreamStats Ax8852a::run(int ch, const StreamCfg &c,
                         const std::function<bool(const uint8_t *bank, const BankInfo &)> &on_bank,
                         const std::atomic<bool> *stop) {
  StreamStats ss;
  if (!_up)
    bring_up();
  _up = false; // (until this run has ended well)
  const bool wide = c.la.rate_sel <= 1;
  if (ch != _ch || wide != _wide)
    tune(ch, wide);
  m32(0x12090, 7u << 26, static_cast<uint32_t>(c.la.rate_sel) << 26);
  int igi = c.la.igi;
  Agc agc;
  gain(igi - kTopIgi);

  InOrderReader rd(_h, _ctx, c.depth, kPacket);
  InOrderReader::Done d;
  rd.start();
  ss.depth = static_cast<unsigned>(rd.depth());
  std::vector<uint64_t> bank(Stream8822b::kBankSamples);
  OwnNoise own;
  size_t have = 0;   // bytes of the bank
  uint32_t next = 0; // the number of the chunk to come
  bool began = false;
  BankInfo bi;
  w32(mem(kRun), 1);
  for (bool go = true; go && !(stop && *stop); rd.release()) {
    if (!rd.next(d, c.pkt_timeout_ms))
      throw std::runtime_error("no samples from the adapter");
    if (d.status != LIBUSB_TRANSFER_COMPLETED)
      throw std::runtime_error("bulk-IN: transfer status " + std::to_string(d.status));
    uint32_t head[2] = {};
    if (d.len == static_cast<int>(kChunk))
      std::memcpy(head, d.data, sizeof head);
    if (head[0] != kHead) {
      ss.strays++;
      continue;
    }
    if (began && head[1] != next) { // the program had to wait for us
      have = 0;
      own.start();
      bi.seq++;
      ss.mid_drops++;
      if (c.on_drop)
        c.on_drop(false);
    }
    began = true;
    next = head[1] + 1;
    uint8_t *const to = reinterpret_cast<uint8_t *>(bank.data()) + have;
    std::memcpy(to, d.data, kChunk);
    std::memcpy(to, d.data + 8, 8); // the sample the head lies on: as the one after it
    if ((have += kChunk) < Stream8822b::kBankBytes)
      continue;
    have = 0;
    own.take_off(bank.data(), bank.size());
    bi.igi = igi;
    if (c.live_igi && (agc.bank(own.power(), clk::now()) | (*c.live_igi != igi))) {
      igi = *c.live_igi;
      gain(std::max(igi - kTopIgi, agc.down()));
      own.start();
    }
    go = on_bank(reinterpret_cast<const uint8_t *>(bank.data()), bi);
    bi.seq++;
    ss.banks++;
  }
  // until the program has every chunk back: nothing of this run is left on the chip for the next one
  w32(mem(kRun), 0);
  for (const auto end = clk::now() + std::chrono::milliseconds(200); r32(mem(kHeld)) != 16;) {
    if (clk::now() > end)
      throw std::runtime_error("the adapter's program does not come to rest");
    while (rd.next(d, 1))
      rd.release();
  }
  _up = true;
  return ss;
}

} // namespace wsdr
