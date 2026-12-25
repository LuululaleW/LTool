#pragma once
#include "json/json.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace InspectorUI {
// Single-line, bounded cells are required for fixed-height table clipping.
inline std::string Preview(std::string_view text, size_t limit = 256) {
    size_t end = std::min(text.size(), limit);
    while (end && end < text.size() && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
    std::string out(text.substr(0, end));
    for (char &c : out) if (static_cast<unsigned char>(c) < 32) c = ' ';
    if (end < text.size()) out += " ...";
    return out;
}
inline std::string Lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}
enum class FieldKind : uint8_t {
    All = 0,
    Int,
    Float,
    Bool,
    String,
    Object,
    Others
};

inline FieldKind ClassifyField(const std::string &type, const nlohmann::ordered_json &value) {
    if (value.is_boolean()) return FieldKind::Bool;
    if (value.is_number_float()) return FieldKind::Float;
    if (value.is_number_integer() || value.is_number_unsigned()) return FieldKind::Int;
    std::string lowType = Lower(type);
    if (lowType.rfind("[prop] ", 0) == 0) lowType = lowType.substr(7);
    auto containsWord = [&](const char *token) {
        return lowType == token || lowType.find(std::string(".") + token) != std::string::npos ||
               lowType.find(std::string(" ") + token) != std::string::npos;
    };
    if (containsWord("bool") || containsWord("boolean")) return FieldKind::Bool;
    if (containsWord("float") || containsWord("single") || containsWord("double") || containsWord("decimal"))
        return FieldKind::Float;
    if (containsWord("int") || containsWord("int32") || containsWord("int64") || containsWord("int16") ||
        containsWord("uint") || containsWord("uint32") || containsWord("uint64") || containsWord("uint16") ||
        containsWord("long") || containsWord("ulong") || containsWord("short") || containsWord("ushort") ||
        containsWord("byte") || containsWord("sbyte"))
        return FieldKind::Int;
    if (value.is_object() || value.is_array()) return FieldKind::Object;
    if (value.is_string()) {
        if (containsWord("string")) return FieldKind::String;
        const auto &s = value.get_ref<const std::string &>();
        if (s == "(null)" || s.rfind("0x", 0) == 0) return FieldKind::Object;
        if (containsWord("object") || lowType.find("[]") != std::string::npos ||
            lowType.find("list") != std::string::npos)
            return FieldKind::Object;
        return FieldKind::Others;
    }
    return FieldKind::Others;
}

struct Row {
    std::string key, type, name, preview, search;
    const nlohmann::ordered_json *value = nullptr;
    FieldKind kind = FieldKind::Others;
    bool property = false, arrayElement = false;
};
struct Rows {
    std::vector<Row> rows;
    std::vector<size_t> visible;
    std::string query;
    FieldKind category = FieldKind::All;
    bool filtered = false;
    void Build(const nlohmann::ordered_json &snapshot, bool managedArray, const std::string &elementType) {
        rows.clear(); visible.clear(); filtered = false;
        rows.reserve(snapshot.size());
        for (const auto &entry : snapshot.items()) {
            Row row;
            row.key = entry.key(); row.value = &entry.value();
            const auto &value = *row.value;
            row.property = row.key.rfind("[Prop] ", 0) == 0;
            row.arrayElement = managedArray && snapshot.is_array() &&
                (value.is_string() || value.is_boolean() || value.is_number());
            if (snapshot.is_array()) {
                row.type = elementType.empty() ? "Item" : elementType;
                row.name = "[" + row.key + "]";
            } else {
                auto body = row.property ? row.key.substr(7) : row.key;
                auto split = body.rfind(' ');
                row.type = split == std::string::npos ? (row.property ? "[Prop]" : "-") :
                    (row.property ? "[Prop] " : "") + body.substr(0, split);
                row.name = split == std::string::npos ? body : body.substr(split + 1);
            }
            if (value.is_object()) {
                if (value.contains("__ref")) row.preview = Preview(value.value("__ref", std::string("Object"))) +
                    " (" + Preview(value.value("__addr", std::string())) + ")";
                else if (value.contains("__array") || value.contains("__list"))
                    row.preview = "[" + std::to_string(value.value("__count", 0)) + " items]";
                else row.preview = "{" + std::to_string(value.size()) + " fields}";
            } else if (value.is_array()) row.preview = "[" + std::to_string(value.size()) + " items]";
            else if (value.is_string()) row.preview = Preview(value.get_ref<const std::string &>());
            else if (value.is_boolean()) row.preview = value.get<bool>() ? "True" : "False";
            else if (value.is_number_float()) { char number[64]; std::snprintf(number, sizeof(number), "%.6g", value.get<double>()); row.preview = number; }
            else row.preview = Preview(value.dump());
            row.kind = ClassifyField(row.type, value);
            row.search = Lower(row.type + '\n' + row.name + '\n' + row.preview);
            rows.push_back(std::move(row));
        }
    }
    void Filter(std::string needle, FieldKind kindFilter = FieldKind::All) {
        needle = Lower(std::move(needle));
        const auto first = needle.find_first_not_of(" \r\n\t");
        if (first == std::string::npos) needle.clear();
        else needle = needle.substr(first, needle.find_last_not_of(" \r\n\t") - first + 1);
        if (filtered && needle == query && kindFilter == category) return;
        query = std::move(needle); category = kindFilter; filtered = true;
        visible.clear(); visible.reserve(rows.size());
        for (size_t i = 0; i < rows.size(); ++i) {
            if (category != FieldKind::All && rows[i].kind != category) continue;
            if (query.empty() || rows[i].search.find(query) != std::string::npos) visible.push_back(i);
        }
    }
};
}
