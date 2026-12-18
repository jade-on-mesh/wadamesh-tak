// SPDX-License-Identifier: GPL-3.0-or-later
//
// SmazText against the sizes MeshCore Open's own test asserts
// (test/helpers/smaz_test.dart), so a standalone sends and reads exactly what the app does.
// g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -I src -o /tmp/t test/test_smaz.cpp
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "ui-touch/SmazText.h"

struct M { int plain, raw, wire, sent; };
static M measure(const char* t) {
  uint8_t z[512];
  const int raw = SmazText::compress((const uint8_t*)t, strlen(t), z, sizeof z);
  char out[600];
  const bool comp = SmazText::encodeIfSmaller(t, out, sizeof out);
  return {(int)strlen(t), raw, (int)(2 + SmazText::b64Len((size_t)raw)), comp ? (int)strlen(out) : (int)strlen(t)};
}
static bool same(M a, M b) { return a.plain == b.plain && a.raw == b.raw && a.wire == b.wire && a.sent == b.sent; }
static void roundTrip(const char* t) {
  char enc[600], dec[600];
  assert(SmazText::encodeIfSmaller(t, enc, sizeof enc));
  assert(SmazText::tryDecodePrefixed(enc, dec, sizeof dec));
  assert(strcmp(dec, t) == 0);
}

int main() {
  assert(same(measure("hello there, how are you doing today?"), {37, 20, 30, 30}));
  assert(same(measure("Hello there, how are you doing today?"), {37, 22, 34, 34}));
  const M mixed = measure("Meeting at Headquarters on Monday afternoon");
  const M lower = measure("meeting at headquarters on monday afternoon");
  assert(mixed.wire == 42 && mixed.plain == 43 && mixed.sent == 42);
  assert(lower.wire == 34 && lower.raw == 24 && mixed.raw - lower.raw == 4);
  assert(same(measure("HELLO THERE, HOW ARE YOU DOING TODAY?"), {37, 50, 70, 37}));
  const M reply = measure("@[Alice] hello there, how are you?");
  assert(reply.wire == reply.plain && reply.sent == reply.plain);   // not strictly smaller: plain
  assert(same(measure("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82, \xD0\xBA\xD0\xB0\xD0\xBA "
                      "\xD0\xB4\xD0\xB5\xD0\xBB\xD0\xB0 \xD1\x81\xD0\xB5\xD0\xB3\xD0\xBE\xD0\xB4\xD0\xBD\xD1\x8F?"),
              {45, 52, 74, 45}));

  roundTrip("hello there, how are you doing today?");
  roundTrip("Meeting at Headquarters on Monday afternoon");
  roundTrip("the quick brown fox jumps over the lazy dog, and then the other one did too");

  // Byte-level codec is lossless even where it doesn't pay (Cyrillic, long verbatim runs).
  {
    std::string t;
    for (int i = 0; i < 300; ++i) t += (char)('A' + i % 26);
    uint8_t z[700], d[700];
    const int zn = SmazText::compress((const uint8_t*)t.data(), t.size(), z, sizeof z);
    const int dn = SmazText::decompress(z, (size_t)zn, d, sizeof d);
    assert(dn == (int)t.size() && memcmp(d, t.data(), t.size()) == 0);
  }

  char dec[600];
  // Plain text that starts "s:" stays plain.
  assert(!SmazText::tryDecodePrefixed("s:test", dec, sizeof dec));
  assert(!SmazText::tryDecodePrefixed("s: see you there", dec, sizeof dec));
  assert(!SmazText::tryDecodePrefixed("hello", dec, sizeof dec));
  assert(!SmazText::tryDecodePrefixed("s:", dec, sizeof dec));
  // URL-safe, unpadded base64 is read too.
  {
    char enc[600];
    assert(SmazText::encodeIfSmaller("hello there, how are you doing today?", enc, sizeof enc));
    std::string u(enc);
    for (char& c : u) { if (c == '+') c = '-'; else if (c == '/') c = '_'; }
    while (!u.empty() && u.back() == '=') u.pop_back();
    assert(SmazText::tryDecodePrefixed(u.c_str(), dec, sizeof dec));
    assert(strcmp(dec, "hello there, how are you doing today?") == 0);
  }
  // A message already starting "s:" is never re-encoded.
  {
    char enc[600];
    assert(!SmazText::encodeIfSmaller("s:already", enc, sizeof enc));
  }
  printf("smaz: app sizes match, round trips pass\n");
  return 0;
}
