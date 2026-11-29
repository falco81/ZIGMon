// ZIGMon ESP32 Gateway - store-and-forward (see core_saf.h). Portable.
#include "core_saf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core_mem.h"

namespace gw {
namespace saf {

namespace {

// Walks the lines of the backend from `off`: fn(offset of the line, its rid, json, len) until it returns false.
template <class F>
void walk(Backend* b, size_t off, F fn) {
  const size_t BUFN = Queue::MAX_LINE + 2;
  static char* buf = (char*)bigAlloc(BUFN);   // (1.3.0, RAM) one per walk<F>, as the static was; in PSRAM, not in .bss
  if (!buf) return;
  const size_t total = b->size();
  while (off < total) {
    size_t n = b->read(off, buf, BUFN - 1);
    if (!n) return;
    buf[n] = 0;
    char* nl = (char*)memchr(buf, '\n', n);
    if (!nl) {
      // a line longer than MAX_LINE (never written) or a torn last line: skip to the next newline
      size_t k = off + n;
      bool found = false;
      while (k < total && !found) {
        size_t m = b->read(k, buf, BUFN - 1);
        if (!m) return;
        char* q = (char*)memchr(buf, '\n', m);
        if (q) { k += (size_t)(q - buf) + 1; found = true; }
        else k += m;
      }
      off = k;
      continue;
    }
    size_t len = (size_t)(nl - buf);
    uint32_t rid;
    const char* json;
    size_t jl;
    if (parseLine(buf, len, &rid, &json, &jl)) {
      if (!fn(off, rid, json, jl)) return;
    }
    off += len + 1;
  }
}

}  // namespace

bool parseLine(const char* line, size_t n, uint32_t* rid, const char** json, size_t* jsonLen) {
  const char* tab = (const char*)memchr(line, '\t', n);
  if (!tab || tab == line || tab - line > 10) return false;
  uint32_t r = 0;
  for (const char* p = line; p < tab; p++) {
    if (*p < '0' || *p > '9') return false;
    r = r * 10 + (uint32_t)(*p - '0');
  }
  const char* j = tab + 1;
  size_t jl = n - (size_t)(j - line);
  if (!r || jl < 2 || j[0] != '{' || j[jl - 1] != '}') return false;
  *rid = r;
  *json = j;
  *jsonLen = jl;
  return true;
}

bool keep(const char* what) {
  if (!what) return false;
  return strcmp(what, "state") == 0 || strcmp(what, "result") == 0 || strcmp(what, "press") == 0 ||
         (strlen(what) > 9 && strcmp(what + strlen(what) - 9, "_received") == 0);
}

void Queue::open(Backend* b, size_t maxBytes) {
  b_ = b;
  max_ = maxBytes;
  next_ = 1;
  dropped_ = 0;
  rescan();
}

void Queue::rescan() {
  count_ = 0;
  first_ = 0;
  uint32_t last = next_ - 1;
  walk(b_, 0, [&](size_t, uint32_t rid, const char*, size_t) {
    if (!first_) first_ = rid;
    if (rid > last) last = rid;
    count_++;
    return true;
  });
  next_ = last + 1;
}

size_t Queue::bytes() { return b_ ? b_->size() : 0; }

uint32_t Queue::push(const char* json) {
  if (!b_ || !json) return 0;
  size_t jl = strlen(json);
  if (jl < 2 || jl + 12 > MAX_LINE || json[0] != '{' || json[jl - 1] != '}' || memchr(json, '\n', jl)) return 0;
  char head[12];
  int hn = snprintf(head, sizeof head, "%lu\t", (unsigned long)next_);
  if (max_ && b_->size() + (size_t)hn + jl + 1 > max_) {
    // full: the oldest quarter goes
    size_t left = 0;
    size_t want = max_ / 4, off = 0;
    uint32_t cut = 0;
    walk(b_, 0, [&](size_t o, uint32_t rid, const char*, size_t) {
      if (o >= want) { off = o; return false; }
      cut = rid;
      return true;
    });
    if (cut) {
      off = offsetAfter(cut, &left);
      size_t before = count_;
      b_->keepFrom(off);
      rescan();
      dropped_ += (uint32_t)(before - count_);
    }
    if (b_->size() + (size_t)hn + jl + 1 > max_) return 0;
  }
  if (!b_->append(head, (size_t)hn) || !b_->append(json, jl) || !b_->append("\n", 1)) return 0;
  if (!first_) first_ = next_;
  count_++;
  return next_++;
}

size_t Queue::offsetAfter(uint32_t rid, size_t* left) {
  size_t found = b_->size();
  size_t n = 0;
  bool got = false;
  walk(b_, 0, [&](size_t o, uint32_t r, const char*, size_t) {
    if (r > rid) {
      if (!got) { found = o; got = true; }
      n++;
    }
    return true;
  });
  if (left) *left = n;
  return found;
}

size_t Queue::read(uint32_t after, size_t max, Fn fn, void* ctx, bool* more) {
  size_t n = 0;
  bool left = false;
  if (b_) {
    walk(b_, 0, [&](size_t, uint32_t rid, const char* json, size_t jl) {
      if (rid <= after) return true;
      if (n >= max) { left = true; return false; }
      char* one = bigScratch<char, MAX_LINE + 1>();   // (1.3.0, RAM) in PSRAM
      if (!one) return false;
      memcpy(one, json, jl);
      one[jl] = 0;
      fn(rid, one, ctx);
      n++;
      return true;
    });
  }
  if (more) *more = left;
  return n;
}

void Queue::ack(uint32_t rid) {
  if (!b_ || !count_ || rid < first_) return;
  size_t left = 0;
  size_t off = offsetAfter(rid, &left);
  if (off >= b_->size()) b_->clear();
  else b_->keepFrom(off);
  rescan();
}

void Queue::clear() {
  if (b_) b_->clear();
  count_ = 0;
  first_ = 0;
}

}  // namespace saf
}  // namespace gw
