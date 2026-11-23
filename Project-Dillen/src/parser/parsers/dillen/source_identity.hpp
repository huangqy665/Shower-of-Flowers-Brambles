#pragma once

#include <string>
#include <string_view>

#include "mechanism_ids.hpp"

namespace dillen::authoring {

inline bool ValidSourceIdentityEncoding(std::string_view encoding)
{
    return encoding.empty() || encoding == "symbol" || encoding == "escaped";
}

inline std::string EncodeSourceIdentity(std::string_view source, std::string_view encoding)
{
    const auto normalized = kernel::NormalizeMechanismSymbol(source);
    if (encoding != "escaped") return normalized;
    constexpr char digits[] = "0123456789abcdef";
    std::string output;
    for (const unsigned char byte : normalized)
    {
        if ((byte >= 'a' && byte <= 'z') || (byte >= '0' && byte <= '9') || byte == '_' || byte == '-')
            output.push_back(static_cast<char>(byte));
        else
        {
            output.push_back(':');
            output.push_back(digits[byte >> 4]);
            output.push_back(digits[byte & 15]);
        }
    }
    return output;
}

}
