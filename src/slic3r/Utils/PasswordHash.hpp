#pragma once

#include <array>
#include <cstddef>
#include <string>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

namespace Slic3r { namespace Utils {

// Salted PBKDF2-SHA256, kept as "<salt>:<hash>" in hexadecimal, so the configuration file never holds the password itself.
namespace password_hash_detail {

constexpr size_t salt_length = 16;
constexpr size_t hash_length = 32;
constexpr int    iterations  = 200000;

inline std::string to_hex(const unsigned char *data, size_t length)
{
    static const char digits[] = "0123456789abcdef";
    std::string       hex;
    hex.reserve(length * 2);
    for (size_t i = 0; i < length; ++i) {
        hex += digits[data[i] >> 4];
        hex += digits[data[i] & 0x0f];
    }
    return hex;
}

// The salt is used in its hexadecimal form. Empty on failure.
inline std::string derive(const std::string &password, const std::string &salt)
{
    std::array<unsigned char, hash_length> hash{};
    if (PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()), reinterpret_cast<const unsigned char *>(salt.data()),
                          static_cast<int>(salt.size()), iterations, EVP_sha256(), static_cast<int>(hash.size()), hash.data()) != 1)
        return {};
    return to_hex(hash.data(), hash.size());
}

} // namespace password_hash_detail

// Empty on failure.
inline std::string hash_password(const std::string &password)
{
    using namespace password_hash_detail;
    std::array<unsigned char, salt_length> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
        return {};
    const std::string salt = to_hex(bytes.data(), bytes.size());
    const std::string hash = derive(password, salt);
    return hash.empty() ? std::string() : salt + ":" + hash;
}

inline bool check_password(const std::string &password, const std::string &stored)
{
    const size_t separator = stored.find(':');
    if (separator == std::string::npos)
        return false;
    const std::string expected = stored.substr(separator + 1);
    const std::string hash     = password_hash_detail::derive(password, stored.substr(0, separator));
    return !hash.empty() && hash.size() == expected.size() && CRYPTO_memcmp(hash.data(), expected.data(), hash.size()) == 0;
}

}} // namespace Slic3r::Utils
