// ============================================================================
//  ndef.h  -  minimal NDEF message builders.
//
//  Just enough to wrap a URI or a short text string in a single NDEF record,
//  for the Type 4 tag emulation mode. Short-record form only (payload < 256 B),
//  which is all a tap-to-read phone interaction needs.
// ============================================================================
#pragma once

#include <Arduino.h>

namespace ndef {

// Common URI prefixes (NFC Forum URI record abbreviation codes). Using one of
// these shaves bytes off the payload, e.g. code 0x04 == "https://".
enum class UriPrefix : uint8_t {
    None        = 0x00,
    HttpWww     = 0x01,  // http://www.
    HttpsWww    = 0x02,  // https://www.
    Http        = 0x03,  // http://
    Https       = 0x04,  // https://
    Tel         = 0x05,  // tel:
    Mailto      = 0x06,  // mailto:
};

// Build a single well-known URI record into `out` (max `cap` bytes).
// `rest` is the URI with the prefix stripped (e.g. "example.com/x").
// Returns the number of bytes written, or 0 if it won't fit.
inline uint16_t buildUri(uint8_t* out, uint16_t cap,
                         UriPrefix prefix, const String& rest) {
    const uint16_t payloadLen = 1 + rest.length();      // prefix byte + text
    if (payloadLen > 255) return 0;                     // short-record only
    const uint16_t total = 4 + payloadLen;              // hdr+typelen+paylen+type
    if (total > cap) return 0;

    uint16_t i = 0;
    out[i++] = 0xD1;                       // MB=1 ME=1 SR=1 TNF=0x01 (well-known)
    out[i++] = 0x01;                       // type length = 1
    out[i++] = (uint8_t)payloadLen;        // payload length
    out[i++] = 'U';                        // type = "U" (URI)
    out[i++] = (uint8_t)prefix;            // URI abbreviation code
    for (uint16_t k = 0; k < rest.length(); ++k)
        out[i++] = (uint8_t)rest[k];
    return i;
}

// Build a single well-known Text record (UTF-8, language code `lang`).
inline uint16_t buildText(uint8_t* out, uint16_t cap,
                          const String& text, const char* lang = "en") {
    const uint8_t langLen = strlen(lang);
    const uint16_t payloadLen = 1 + langLen + text.length();  // status+lang+text
    if (payloadLen > 255) return 0;
    const uint16_t total = 4 + payloadLen;
    if (total > cap) return 0;

    uint16_t i = 0;
    out[i++] = 0xD1;                       // MB=1 ME=1 SR=1 TNF=0x01
    out[i++] = 0x01;                       // type length = 1
    out[i++] = (uint8_t)payloadLen;        // payload length
    out[i++] = 'T';                        // type = "T" (Text)
    out[i++] = langLen;                    // status byte: UTF-8 + lang length
    for (uint8_t k = 0; k < langLen; ++k) out[i++] = (uint8_t)lang[k];
    for (uint16_t k = 0; k < text.length(); ++k) out[i++] = (uint8_t)text[k];
    return i;
}

}  // namespace ndef
