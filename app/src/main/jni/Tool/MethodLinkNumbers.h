#pragma once
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>

namespace MethodLinkArguments {
template <typename T> T Integer(const std::string &text) {
    size_t used = 0;
    const int base = text.find("0x") != std::string::npos || text.find("0X") != std::string::npos ? 0 : 10;
    if constexpr (std::is_signed<T>::value) {
        const auto number = std::stoll(text, &used, base);
        if (used != text.size() || number < std::numeric_limits<T>::min() || number > std::numeric_limits<T>::max())
            throw std::runtime_error("Integer is outside the parameter range.");
        return static_cast<T>(number);
    } else {
        if (text.find('-') != std::string::npos) throw std::runtime_error("Unsigned value cannot be negative.");
        const auto number = std::stoull(text, &used, base);
        if (used != text.size() || number > std::numeric_limits<T>::max())
            throw std::runtime_error("Integer is outside the parameter range.");
        return static_cast<T>(number);
    }
}
} // namespace MethodLinkArguments
