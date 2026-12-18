// SPDX-License-Identifier: GPL-3.0-or-later
//
// SMAZ text compression, byte for byte as MeshCore Open sends it: "s:" followed by
// the base64 of the SMAZ stream, used only when that is shorter than the plain text
// (lib/helpers/smaz.dart in MeshCore Open / MeshCore Open TAK). The 254-entry
// codebook is the classic SMAZ one; code 254 is one verbatim byte, 255 a verbatim
// run (length - 1, then the bytes).
//
// Header-only and free of Arduino so the host test (test/test_smaz.cpp) builds it.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace SmazText {

static const char* const kCodebook[254] = {
  " ", "the", "e", "t", "a", "of", "o", "and", "i", "n", "s", "e ", "r", " th", " t", "in", "he",
  "th", "h", "he ", "to", "\r\n", "l", "s ", "d", " a", "an", "er", "c", " o", "d ", "on", " of",
  "re", "of ", "t ", ", ", "is", "u", "at", "   ", "n ", "or", "which", "f", "m", "as", "it",
  "that", "\n", "was", "en", "  ", " w", "es", " an", " i", "\r", "f ", "g", "p", "nd", " s",
  "nd ", "ed ", "w", "ed", "http://", "for", "te", "ing", "y ", "The", " c", "ti", "r ", "his",
  "st", " in", "ar", "nt", ",", " to", "y", "ng", " h", "with", "le", "al", "to ", "b", "ou", "be",
  "were", " b", "se", "o ", "ent", "ha", "ng ", "their", "\"", "hi", "from", " f", "in ", "de",
  "ion", "me", "v", ".", "ve", "all", "re ", "ri", "ro", "is ", "co", "f t", "are", "ea", ". ",
  "her", " m", "er ", " p", "es ", "by", "they", "di", "ra", "ic", "not", "s, ", "d t", "at ",
  "ce", "la", "h ", "ne", "as ", "tio", "on ", "n t", "io", "we", " a ", "om", ", a", "s o", "ur",
  "li", "ll", "ch", "had", "this", "e t", "g ", "e\r\n", " wh", "ere", " co", "e o", "a ", "us",
  " d", "ss", "\n\r\n", "\r\n\r", "=\"", " be", " e", "s a", "ma", "one", "t t", "or ", "but",
  "el", "so", "l ", "e s", "s,", "no", "ter", " wa", "iv", "ho", "e a", " r", "hat", "s t", "ns",
  "ch ", "wh", "tr", "ut", "/", "have", "ly ", "ta", " ha", " on", "tha", "-", " l", "ati", "en ",
  "pe", " re", "there", "ass", "si", " fo", "wa", "ec", "our", "who", "its", "z", "fo", "rs", ">",
  "ot", "un", "<", "im", "th ", "nc", "ate", "><", "ver", "ad", " we", "ly", "ee", " n", "id",
  " cl", "ac", "il", "</", "rt", " wi", "div", "e, ", " it", "whi", " ma", "ge", "x", "e c", "men",
  ".com",
};

inline size_t codeLen(int c) { return strlen(kCodebook[c]); }
inline size_t maxEntryLen() {
  static size_t m = 0;
  if (!m) for (int c = 0; c < 254; ++c) { const size_t l = codeLen(c); if (l > m) m = l; }
  return m;
}

// Compress `n` bytes into out (cap bytes). Returns the length, or -1 if it won't fit.
// Same choice as the app: the longest entry, the lowest code on a tie.
inline int compress(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  size_t o = 0, i = 0;
  uint8_t verb[256];
  size_t vn = 0;
  auto flush = [&]() -> bool {
    if (!vn) return true;
    if (vn == 1) {
      if (o + 2 > cap) return false;
      out[o++] = 254; out[o++] = verb[0];
    } else {
      if (o + 2 + vn > cap) return false;
      out[o++] = 255; out[o++] = (uint8_t)(vn - 1);
      memcpy(out + o, verb, vn); o += vn;
    }
    vn = 0;
    return true;
  };
  const size_t maxe = maxEntryLen();
  while (i < n) {
    size_t best = 0;
    int code = -1;
    const size_t rem = n - i;
    const size_t lim = rem < maxe ? rem : maxe;
    for (int c = 0; c < 254; ++c) {
      const size_t l = codeLen(c);
      if (l == 0 || l > lim || l <= best) continue;
      if (memcmp(in + i, kCodebook[c], l) == 0) {
        best = l; code = c;
        if (best == lim) break;
      }
    }
    if (code >= 0) {
      if (!flush()) return -1;
      if (o + 1 > cap) return -1;
      out[o++] = (uint8_t)code;
      i += best;
      continue;
    }
    verb[vn++] = in[i++];
    if (vn == 256 && !flush()) return -1;
  }
  if (!flush()) return -1;
  return (int)o;
}

// Decompress; -1 on a malformed stream or one that won't fit in cap.
inline int decompress(const uint8_t* in, size_t n, uint8_t* out, size_t cap) {
  size_t o = 0, i = 0;
  while (i < n) {
    const uint8_t c = in[i];
    if (c == 254) {
      if (i + 1 >= n || o + 1 > cap) return -1;
      out[o++] = in[i + 1];
      i += 2;
    } else if (c == 255) {
      if (i + 1 >= n) return -1;
      const size_t len = (size_t)in[i + 1] + 1;
      if (i + 2 + len > n || o + len > cap) return -1;
      memcpy(out + o, in + i + 2, len);
      o += len;
      i += 2 + len;
    } else {
      const size_t l = codeLen(c);
      if (o + l > cap) return -1;
      memcpy(out + o, kCodebook[c], l);
      o += l;
      i += 1;
    }
  }
  return (int)o;
}

inline size_t b64Len(size_t n) { return 4 * ((n + 2) / 3); }

inline size_t b64Encode(const uint8_t* in, size_t n, char* out) {
  static const char* A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  size_t o = 0;
  for (size_t i = 0; i < n; i += 3) {
    const uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
    out[o++] = A[(v >> 18) & 63];
    out[o++] = A[(v >> 12) & 63];
    out[o++] = i + 1 < n ? A[(v >> 6) & 63] : '=';
    out[o++] = i + 2 < n ? A[v & 63] : '=';
  }
  out[o] = '\0';
  return o;
}

// Standard or URL-safe base64, padded or not (as the app accepts). -1 on junk.
inline int b64Decode(const char* s, size_t n, uint8_t* out, size_t cap) {
  while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == '\t')) --n;
  while (n && (*s == ' ' || *s == '\t')) { ++s; --n; }
  size_t pad = 0;
  while (n && s[n - 1] == '=') { --n; ++pad; }
  if (pad > 2 || n % 4 == 1) return -1;
  uint32_t acc = 0;
  int bits = 0;
  size_t o = 0;
  for (size_t i = 0; i < n; ++i) {
    const char ch = s[i];
    int v;
    if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
    else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
    else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
    else if (ch == '+' || ch == '-') v = 62;
    else if (ch == '/' || ch == '_') v = 63;
    else return -1;
    acc = (acc << 6) | (uint32_t)v;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (o >= cap) return -1;
      out[o++] = (uint8_t)(acc >> bits);
    }
  }
  if (pad && (n + pad) % 4 != 0) return -1;
  return (int)o;
}

inline bool validUtf8(const uint8_t* p, size_t n) {
  size_t i = 0;
  while (i < n) {
    const uint8_t c = p[i];
    size_t k;
    uint32_t cp;
    if (c < 0x80)              { k = 0; cp = c; }
    else if ((c & 0xE0) == 0xC0) { k = 1; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { k = 2; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { k = 3; cp = c & 0x07; }
    else return false;
    if (k && i + k > n - 1) return false;
    for (size_t j = 1; j <= k; ++j) {
      if ((p[i + j] & 0xC0) != 0x80) return false;
      cp = (cp << 6) | (p[i + j] & 0x3F);
    }
    // Overlong forms, surrogates and past U+10FFFF are malformed, as Dart's decoder says.
    if ((k == 1 && cp < 0x80) || (k == 2 && cp < 0x800) || (k == 3 && cp < 0x10000)) return false;
    if ((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) return false;
    i += k + 1;
  }
  return true;
}

// `text` as the app would send it: "s:" + base64 when that is strictly shorter than
// the plain text, else false (send it plain). out holds the result.
inline bool encodeIfSmaller(const char* text, char* out, size_t cap) {
  const size_t n = strlen(text);
  if (!n || (n >= 2 && text[0] == 's' && text[1] == ':')) return false;
  uint8_t z[512];
  const int zn = compress((const uint8_t*)text, n, z, sizeof z);
  if (zn <= 0) return false;
  const size_t wire = 2 + b64Len((size_t)zn);
  if (wire >= n || wire + 1 > cap) return false;
  out[0] = 's'; out[1] = ':';
  b64Encode(z, (size_t)zn, out + 2);
  return true;
}

// A "s:" message decoded into out, or false when it isn't one: the same tests as the
// app (valid UTF-8, re-compressing gives the same stream, and the encoded form is
// shorter than the text), so plain text that happens to start "s:" stays as it is.
inline bool tryDecodePrefixed(const char* text, char* out, size_t cap) {
  while (*text == ' ' || *text == '\t' || *text == '\n' || *text == '\r') ++text;
  const size_t n = strlen(text);
  if (n <= 2 || text[0] != 's' || text[1] != ':') return false;
  uint8_t z[512];
  const int zn = b64Decode(text + 2, n - 2, z, sizeof z);
  if (zn <= 0) return false;
  if (cap < 2) return false;
  const int dn = decompress(z, (size_t)zn, (uint8_t*)out, cap - 1);
  if (dn < 0) return false;
  if (!validUtf8((const uint8_t*)out, (size_t)dn)) return false;
  for (int i = 0; i < dn; ++i) if (out[i] == '\0') return false;
  out[dn] = '\0';
  uint8_t re[512];
  const int rn = compress((const uint8_t*)out, (size_t)dn, re, sizeof re);
  if (rn != zn || memcmp(re, z, (size_t)zn) != 0) return false;
  if (2 + b64Len((size_t)zn) >= (size_t)dn) return false;
  return true;
}

}  // namespace SmazText
