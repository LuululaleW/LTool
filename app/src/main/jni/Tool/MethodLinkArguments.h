#pragma once
#include "Il2cpp/Il2cpp.h"
#include "Tool/ClassesTab.h"
#include "MethodLinkNumbers.h"
#include <stdexcept>
#include <type_traits>
#include <cctype>

namespace MethodLinkArguments {
inline Il2CppObject *Box(Il2CppType *type, const ClassesTab::ParamValue &param) {
    if (!type || type->byref) throw std::runtime_error("By-reference parameters are not supported by Link.");
    const bool valueType = type->isValueType() || type->isPrimitive() || type->isEnum();
    if (param.explicitNull) {
        if (valueType) throw std::runtime_error("A value parameter cannot be null.");
        return nullptr;
    }
    auto *klass = type->getClass();
    if (!klass) throw std::runtime_error("Parameter class is unavailable.");
    if (type->isEnum()) {
        auto *field = klass->getField(param.value.c_str());
        if (!field) throw std::runtime_error("Choose an enum value.");
        uint64_t raw = 0; Il2cpp::GetFieldStaticValue(field, &raw);
        return Il2cpp::GetBoxedValue(klass, &raw);
    }
    switch (type->type) {
    case IL2CPP_TYPE_BOOLEAN:
        if (param.value != "True" && param.value != "False") throw std::runtime_error("Choose True or False.");
        return ValueType<bool>{param.value == "True"}.box(klass);
    case IL2CPP_TYPE_I1: return ValueType<int8_t>{Integer<int8_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_U1: return ValueType<uint8_t>{Integer<uint8_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_I2: return ValueType<int16_t>{Integer<int16_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_U2: return ValueType<uint16_t>{Integer<uint16_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_CHAR: return ValueType<uint16_t>{param.value.size() == 1 && !std::isdigit(static_cast<unsigned char>(param.value[0]))
        ? static_cast<uint16_t>(static_cast<unsigned char>(param.value[0])) : Integer<uint16_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_I4: return ValueType<int32_t>{Integer<int32_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_U4: return ValueType<uint32_t>{Integer<uint32_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_I8: return ValueType<int64_t>{Integer<int64_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_U8: return ValueType<uint64_t>{Integer<uint64_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_I: return ValueType<intptr_t>{Integer<intptr_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_U: return ValueType<uintptr_t>{Integer<uintptr_t>(param.value)}.box(klass);
    case IL2CPP_TYPE_R4: {
        size_t used; float value = std::stof(param.value, &used);
        if (used != param.value.size()) throw std::runtime_error("Enter a valid float.");
        return ValueType<float>{value}.box(klass);
    }
    case IL2CPP_TYPE_R8: {
        size_t used; double value = std::stod(param.value, &used);
        if (used != param.value.size()) throw std::runtime_error("Enter a valid double.");
        return ValueType<double>{value}.box(klass);
    }
    case IL2CPP_TYPE_STRING: return Il2cpp::NewString(param.value.c_str());
    default: break;
    }
    if (!param.object) throw std::runtime_error("Choose an object or create a struct value.");
    auto *actual = Il2cpp::GetObjectClass(param.object);
    if (!actual || (actual != klass && (valueType || !Il2cpp::IsClassParentOf(actual, klass))))
        throw std::runtime_error("Selected object has an incompatible type.");
    return param.object;
}
} // namespace MethodLinkArguments
