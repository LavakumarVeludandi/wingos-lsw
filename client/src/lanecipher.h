// What goes over the fast lane, sealed with AES-256-GCM: frames of a u32
// length (little endian), that many bytes, and a 16-byte tag. The length is
// covered by the tag and every frame has its number, so a frame that was
// changed, repeated, left out or moved doesn't open. An empty frame ends it.
#pragma once

#include <openssl/evp.h>

#include <cstdint>
#include <cstring>
#include <memory>

class LaneCipher
{
public:
    static constexpr uint32_t most = 256 * 1024;  // Bytes in a frame.
    static constexpr int lengthSize = 4, tagSize = 16;

    // key: 32 bytes, for one direction of one connection alone.
    LaneCipher(const char *key, bool seal) : m_context(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free), m_seal(seal)
    {
        m_ok = m_context && EVP_CipherInit_ex(m_context.get(), EVP_aes_256_gcm(), nullptr, reinterpret_cast<const unsigned char *>(key), nullptr, seal) == 1;
    }

    static uint32_t length(const char *frame)
    {
        const auto *p = reinterpret_cast<const unsigned char *>(frame);
        return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
    }

    // frame: room for the length, n bytes that are there already, and the tag.
    bool seal(char *frame, uint32_t n)
    {
        for (int i = 0; i < lengthSize; ++i) {
            frame[i] = char((n >> (8 * i)) & 0xff);
        }
        return run(frame, n) && EVP_CIPHER_CTX_ctrl(m_context.get(), EVP_CTRL_GCM_GET_TAG, tagSize, frame + lengthSize + n) == 1;
    }

    // Opens a whole frame in place; false, for good, when it isn't the next one as it was sent.
    bool open(char *frame) { return run(frame, length(frame)); }

private:
    bool run(char *frame, uint32_t n)
    {
        if (!m_ok || n > most) {
            return m_ok = false;
        }
        unsigned char nonce[12] = {};
        for (int i = 0; i < 8; ++i) {
            nonce[i] = (unsigned char)((m_number >> (8 * i)) & 0xff);
        }
        ++m_number;
        auto *context = m_context.get();
        auto *data = reinterpret_cast<unsigned char *>(frame) + lengthSize;
        int done = 0;
        m_ok = EVP_CipherInit_ex(context, nullptr, nullptr, nullptr, nonce, m_seal) == 1
            && EVP_CipherUpdate(context, nullptr, &done, reinterpret_cast<unsigned char *>(frame), lengthSize) == 1
            && (n == 0 || EVP_CipherUpdate(context, data, &done, data, int(n)) == 1)
            && (m_seal || EVP_CIPHER_CTX_ctrl(context, EVP_CTRL_GCM_SET_TAG, tagSize, data + n) == 1) && EVP_CipherFinal_ex(context, data + n, &done) == 1;
        return m_ok;
    }

    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> m_context;
    uint64_t m_number = 0;
    bool m_seal;
    bool m_ok = false;
};
