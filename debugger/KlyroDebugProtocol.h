#pragma once
// Shared by the Klyro client and the Klyro Debugger app.
// The debug link is a local named pipe. Each message is one UTF-8 JSON line.
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace klyro::debug
{
inline constexpr int kProtocolVersion = 1;
inline constexpr wchar_t kPipePrefix[] = L"\\\\.\\pipe\\KlyroDebug-";
inline constexpr wchar_t kDebuggerProcessName[] = L"KlyroDebugger.exe";
// Shared key for the debugger handshake. It is public source code, so it only
// stops casual use of the debug link. The client also checks the SHA-256 hash
// of KlyroDebugger.exe that is embedded at build time. Neither check can stop
// a determined attacker.
inline constexpr char kHandshakeKey[] = "klyro-debug-link-v1:8f2c1a7d6be94f0e9d3a5c7b1e2f4a6c";

inline std::uint32_t RotateRight(std::uint32_t value, unsigned int count)
{
    return (value >> count) | (value << (32u - count));
}

inline std::string Sha256Hex(const std::string& input)
{
    static constexpr std::uint32_t kRoundConstants[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
        0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
        0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
        0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
        0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
        0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
        0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
        0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
        0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

    std::uint32_t hash[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

    std::vector<std::uint8_t> data(input.begin(), input.end());
    const std::uint64_t bitLength = static_cast<std::uint64_t>(data.size()) * 8u;
    data.push_back(0x80u);
    while (data.size() % 64u != 56u)
        data.push_back(0u);
    for (int shift = 56; shift >= 0; shift -= 8)
        data.push_back(static_cast<std::uint8_t>((bitLength >> shift) & 0xffu));

    for (std::size_t chunk = 0; chunk < data.size(); chunk += 64u)
    {
        std::uint32_t words[64]{};
        for (int index = 0; index < 16; ++index)
        {
            const std::size_t base = chunk + static_cast<std::size_t>(index) * 4u;
            words[index] = (static_cast<std::uint32_t>(data[base]) << 24)
                | (static_cast<std::uint32_t>(data[base + 1]) << 16)
                | (static_cast<std::uint32_t>(data[base + 2]) << 8)
                | static_cast<std::uint32_t>(data[base + 3]);
        }
        for (int index = 16; index < 64; ++index)
        {
            const std::uint32_t s0 = RotateRight(words[index - 15], 7)
                ^ RotateRight(words[index - 15], 18) ^ (words[index - 15] >> 3);
            const std::uint32_t s1 = RotateRight(words[index - 2], 17)
                ^ RotateRight(words[index - 2], 19) ^ (words[index - 2] >> 10);
            words[index] = words[index - 16] + s0 + words[index - 7] + s1;
        }

        std::uint32_t a = hash[0];
        std::uint32_t b = hash[1];
        std::uint32_t c = hash[2];
        std::uint32_t d = hash[3];
        std::uint32_t e = hash[4];
        std::uint32_t f = hash[5];
        std::uint32_t g = hash[6];
        std::uint32_t h = hash[7];
        for (int index = 0; index < 64; ++index)
        {
            const std::uint32_t sigma1 = RotateRight(e, 6) ^ RotateRight(e, 11)
                ^ RotateRight(e, 25);
            const std::uint32_t choose = (e & f) ^ (~e & g);
            const std::uint32_t t1 = h + sigma1 + choose + kRoundConstants[index]
                + words[index];
            const std::uint32_t sigma0 = RotateRight(a, 2) ^ RotateRight(a, 13)
                ^ RotateRight(a, 22);
            const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = sigma0 + majority;
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        hash[0] += a;
        hash[1] += b;
        hash[2] += c;
        hash[3] += d;
        hash[4] += e;
        hash[5] += f;
        hash[6] += g;
        hash[7] += h;
    }

    static constexpr char kHexDigits[] = "0123456789abcdef";
    std::string result;
    result.reserve(64);
    for (const std::uint32_t value : hash)
    {
        for (int shift = 28; shift >= 0; shift -= 4)
            result.push_back(kHexDigits[(value >> shift) & 0xfu]);
    }
    return result;
}

inline std::string HandshakeResponse(const std::string& nonce)
{
    return Sha256Hex(nonce + ":" + kHandshakeKey);
}

inline std::string MakeNonce()
{
    std::random_device device;
    const std::uint32_t parts[4] = {device(), device(), device(), device()};
    static constexpr char kHexDigits[] = "0123456789abcdef";
    std::string nonce;
    nonce.reserve(32);
    for (const std::uint32_t part : parts)
    {
        for (int shift = 28; shift >= 0; shift -= 4)
            nonce.push_back(kHexDigits[(part >> shift) & 0xfu]);
    }
    return nonce;
}

inline std::wstring PipeNameForProcess(unsigned long processId)
{
    return std::wstring(kPipePrefix) + std::to_wstring(processId);
}
}
