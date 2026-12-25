#pragma once

// Compare numeric runs without conversion or overflow (Lv.2 precedes Lv.10).
inline bool PickerNameLess(const char *left, const char *right) {
    while (*left && *right) {
        if (*left >= '0' && *left <= '9' && *right >= '0' && *right <= '9') {
            auto a = left, b = right;
            while (*a == '0') ++a;
            while (*b == '0') ++b;
            auto endA = a, endB = b;
            while (*endA >= '0' && *endA <= '9') ++endA;
            while (*endB >= '0' && *endB <= '9') ++endB;
            if (endA - a != endB - b) return endA - a < endB - b;
            while (a != endA) {
                if (*a != *b) return *a < *b;
                ++a; ++b;
            }
            left = endA; right = endB;
            continue;
        }
        if (*left != *right) return static_cast<unsigned char>(*left) < static_cast<unsigned char>(*right);
        ++left; ++right;
    }
    return !*left && *right;
}
