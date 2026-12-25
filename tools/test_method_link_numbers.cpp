#include "Tool/MethodLinkNumbers.h"
#include <cassert>
#include <cstdint>
#include <iostream>

template <typename T> void rejects(const char *value) {
    bool rejected = false;
    try { (void)MethodLinkArguments::Integer<T>(value); }
    catch (const std::exception &) { rejected = true; }
    assert(rejected);
}

int main() {
    using MethodLinkArguments::Integer;
    assert(Integer<int8_t>("-128") == -128);
    assert(Integer<uint8_t>("255") == 255);
    rejects<int8_t>("128"); rejects<uint8_t>("256"); rejects<uint8_t>("-1");
    assert(Integer<int32_t>("-2147483648") == INT32_MIN);
    assert(Integer<uint32_t>("4294967295") == UINT32_MAX);
    rejects<int32_t>("2147483648"); rejects<uint32_t>("4294967296");
    assert(Integer<int64_t>("-9223372036854775808") == INT64_MIN);
    assert(Integer<int64_t>("9223372036854775807") == INT64_MAX);
    assert(Integer<uint64_t>("18446744073709551615") == UINT64_MAX);
    rejects<int64_t>("9223372036854775808"); rejects<uint64_t>("18446744073709551616");
    assert(Integer<uint32_t>("0xFFFFFFFF") == UINT32_MAX);
    assert(Integer<int>("08") == 8);
    rejects<int>(""); rejects<int>("17oops"); rejects<int>("1.5");
    std::cout << "PASS: signed/unsigned parameter ranges, 64-bit values, hex and invalid text\n";
}
