#include "Native.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <set>
#include <stdexcept>
#include <type_traits>

extern Il2CppGCHandle (*il2cpp_gchandle_new)(Il2CppObject *, bool);
extern void (*il2cpp_gchandle_free)(Il2CppGCHandle);
extern Il2CppType *(*il2cpp_class_enum_basetype)(Il2CppClass *);
extern int (*il2cpp_class_get_flags)(Il2CppClass *);
extern void *(*il2cpp_gc_alloc_fixed)(size_t);
extern void (*il2cpp_gc_free_fixed)(void *);

namespace Core::Native
{
namespace
{
bool IsObscuredClassName(const std::string &clsName);
Json MakeObscuredScalarEncode(Il2CppClass *klass, const Json &scalarInput, void *existingPtr);
bool TryDecodeObscuredStruct(Il2CppClass *klass, const Json &fields, Json &outDecoded);
FieldInfo *ResolveFieldChain(Il2CppClass *klass, const std::string &fieldName);
struct Argument
{
    std::vector<std::max_align_t> storage;
    void *fixed = nullptr;
    std::vector<Il2CppGCHandle> roots;
    Il2CppObject *reference = nullptr;
    Il2CppType type{};
    bool isReference = false;
    Argument() = default;
    Argument(const Argument &) = delete;
    Argument &operator=(const Argument &) = delete;
    ~Argument()
    {
        for (auto h : roots)
            if (h && il2cpp_gchandle_free)
                il2cpp_gchandle_free(h);
        if (fixed && il2cpp_gc_free_fixed)
            il2cpp_gc_free_fixed(fixed);
    }
    void *Data()
    {
        return fixed ? fixed : storage.data();
    }
    void *Parameter()
    {
        return isReference && !type.byref ? static_cast<void *>(reference) : Data();
    }
    void Keep(Il2CppObject *object)
    {
        if (!object)
            return;
        if (!il2cpp_gchandle_new || !il2cpp_gchandle_free)
            throw std::runtime_error("GC handle APIs unavailable.");
        auto handle = il2cpp_gchandle_new(object, false);
        if (!handle)
            throw std::runtime_error("Could not retain argument.");
        roots.push_back(handle);
    }
};
bool Reference(Il2CppType *type)
{
    switch (type->type)
    {
    case IL2CPP_TYPE_STRING:
    case IL2CPP_TYPE_CLASS:
    case IL2CPP_TYPE_OBJECT:
    case IL2CPP_TYPE_ARRAY:
    case IL2CPP_TYPE_SZARRAY:
        return true;
    case IL2CPP_TYPE_GENERICINST:
        return !Il2cpp::GetClassIsValueType(Il2cpp::GetClassFromType(type));
    default:
        return false;
    }
}
Il2CppType Underlying(Il2CppType *type)
{
    auto copy = *type;
    copy.byref = 0;
    auto klass = Il2cpp::GetClassFromType(&copy);
    if (klass && Il2cpp::GetClassIsEnum(klass))
    {
        if (!il2cpp_class_enum_basetype)
            throw std::runtime_error("Enum base-type API unavailable.");
        auto base = il2cpp_class_enum_basetype(klass);
        if (!base)
            throw std::runtime_error("Enum base type unavailable.");
        copy = *base;
        copy.byref = 0;
    }
    return copy;
}
size_t Size(Il2CppType *type)
{
    auto t = Underlying(type);
    switch (t.type)
    {
    case IL2CPP_TYPE_VOID:
        return 0;
    case IL2CPP_TYPE_BOOLEAN:
    case IL2CPP_TYPE_I1:
    case IL2CPP_TYPE_U1:
        return 1;
    case IL2CPP_TYPE_I2:
    case IL2CPP_TYPE_U2:
    case IL2CPP_TYPE_CHAR:
        return 2;
    case IL2CPP_TYPE_I4:
    case IL2CPP_TYPE_U4:
    case IL2CPP_TYPE_R4:
        return 4;
    case IL2CPP_TYPE_I8:
    case IL2CPP_TYPE_U8:
    case IL2CPP_TYPE_R8:
    case IL2CPP_TYPE_I:
    case IL2CPP_TYPE_U:
        return 8;
    default:
        if (Reference(&t))
            return sizeof(void *);
        if (t.type != IL2CPP_TYPE_VALUETYPE && t.type != IL2CPP_TYPE_GENERICINST)
            throw std::runtime_error("Unsupported unmanaged pointer/function type.");
        auto size = Il2cpp::GetClassValueSize(Il2cpp::GetClassFromType(&t));
        if (size <= 0 || size > 4096)
            throw std::runtime_error("Value type size must be 1..4096 bytes.");
        return static_cast<size_t>(size);
    }
}
template <class T> void Scalar(void *out, const Json &input)
{
    if constexpr (std::is_same<T, bool>::value)
    {
        if (!input.is_boolean())
            throw std::runtime_error("Expected boolean.");
    }
    else
    {
        if (!input.is_number())
            throw std::runtime_error("Expected number.");
        long double n = input.is_number_unsigned()  ? static_cast<long double>(input.get<uint64_t>())
                        : input.is_number_integer() ? static_cast<long double>(input.get<int64_t>())
                                                    : static_cast<long double>(input.get<double>());
        if (!std::isfinite(n) || n < std::numeric_limits<T>::lowest() || n > std::numeric_limits<T>::max())
            throw std::runtime_error("Numeric value outside target type range.");
        if constexpr (std::is_integral<T>::value)
            if (std::trunc(n) != n)
                throw std::runtime_error("Expected integer.");
    }
    T value = input.get<T>();
    std::memcpy(out, &value, sizeof(value));
}
template <class T> Json Number(const void *data)
{
    T value;
    std::memcpy(&value, data, sizeof(value));
    return value;
}
void Encode(void *destination, Il2CppType *original, const Json &input, Argument &owner, int depth = 0)
{
    if (depth > 8)
        throw std::runtime_error("Value nesting limit: 8.");
    Il2CppType type = *original;
    type.byref = 0;
    auto klass = Il2cpp::GetClassFromType(&type);
    Json value = input;
    if (klass && Il2cpp::GetClassIsEnum(klass) && value.is_string())
    {
        auto field = Il2cpp::GetClassField(klass, value.get<std::string>().c_str());
        if (!field || !(Il2cpp::GetFieldFlags(field) & 0x40))
            throw std::runtime_error("Unknown enum member; use enum_values.");
        Il2cpp::GetFieldStaticValue(field, destination);
        return;
    }
    auto t = Underlying(&type);
    switch (t.type)
    {
    case IL2CPP_TYPE_BOOLEAN:
        Scalar<bool>(destination, value);
        return;
    case IL2CPP_TYPE_I1:
        Scalar<int8_t>(destination, value);
        return;
    case IL2CPP_TYPE_U1:
        Scalar<uint8_t>(destination, value);
        return;
    case IL2CPP_TYPE_I2:
        Scalar<int16_t>(destination, value);
        return;
    case IL2CPP_TYPE_U2:
    case IL2CPP_TYPE_CHAR:
        Scalar<uint16_t>(destination, value);
        return;
    case IL2CPP_TYPE_I4:
        Scalar<int32_t>(destination, value);
        return;
    case IL2CPP_TYPE_U4:
        Scalar<uint32_t>(destination, value);
        return;
    case IL2CPP_TYPE_I8:
        Scalar<int64_t>(destination, value);
        return;
    case IL2CPP_TYPE_U8:
        Scalar<uint64_t>(destination, value);
        return;
    case IL2CPP_TYPE_R4:
        Scalar<float>(destination, value);
        return;
    case IL2CPP_TYPE_R8:
        Scalar<double>(destination, value);
        return;
    case IL2CPP_TYPE_I:
    case IL2CPP_TYPE_U:
    {
        uint64_t address = 0;
        if (value.is_string())
        {
            size_t end;
            auto text = value.get<std::string>();
            address = std::stoull(text, &end, 0);
            if (end != text.size())
                throw std::runtime_error("Invalid IntPtr value.");
        }
        else
        {
            Scalar<uint64_t>(destination, value);
            return;
        }
        std::memcpy(destination, &address, 8);
        return;
    }
    default:
        break;
    }
    if (Reference(&type))
    {
        Il2CppObject *object = nullptr;
        if (!value.is_null())
        {
            if (type.type == IL2CPP_TYPE_STRING && value.is_string())
            {
                auto text = value.get<std::string>();
                if (text.size() > 16384)
                    throw std::runtime_error("String limit: 16 KiB.");
                object = Il2cpp::NewString(text.c_str());
                if (!object)
                    throw std::runtime_error("String allocation failed.");
            }
            else if (value.is_object() && value.contains("object_id"))
                object = Object(value, klass);
            else
                throw std::runtime_error(
                    "Reference requires null, string, or {object_id:...} matching the declared type.");
        }
        owner.Keep(object);
        std::memcpy(destination, &object, sizeof(object));
        return;
    }
    if (!value.is_object() || !value.contains("fields") || !value["fields"].is_object())
    {
        if (klass && IsObscuredClassName(Name(klass)) && (value.is_number() || value.is_boolean()))
        {
            Json obsWrapped = MakeObscuredScalarEncode(klass, value, nullptr);
            value = obsWrapped;
        }
        else
        {
            throw std::runtime_error("Struct input requires {fields:{fieldName:value,...}}.");
        }
    }
    auto fields = value["fields"];
    size_t size = Size(&type);
    std::set<std::string> used;
    void *iter = nullptr;
    while (auto field = Il2cpp::GetClassFields(klass, &iter))
    {
        if (Il2cpp::GetFieldFlags(field) & 0x10)
            continue;
        auto name = std::string(Il2cpp::GetFieldName(field));
        if (!fields.contains(name))
            throw std::runtime_error("Struct requires every instance field: " + name);
        auto offset = Il2cpp::GetFieldOffset(field);
        if (offset < sizeof(Il2CppObject))
            throw std::runtime_error("Unsupported value-type field layout.");
        offset -= sizeof(Il2CppObject);
        auto fieldType = Il2cpp::GetFieldType(field);
        auto length = Size(fieldType);
        if (offset > size || length > size - offset)
            throw std::runtime_error("Struct field exceeds declared size.");
        Encode(static_cast<unsigned char *>(destination) + offset, fieldType, fields[name], owner, depth + 1);
        used.insert(name);
    }
    if (used.size() != fields.size())
        throw std::runtime_error("Unknown struct fields.");
}
Json Decode(const void *source, Il2CppType *original, int depth = 0)
{
    static thread_local size_t nodes = 0;
    if (depth == 0)
        nodes = 0;
    if (++nodes > 512)
        throw std::runtime_error("Decoded value node limit: 512.");
    if (depth > 8)
        throw std::runtime_error("Value nesting limit: 8.");
    auto type = *original;
    type.byref = 0;
    auto t = Underlying(&type);
    switch (t.type)
    {
    case IL2CPP_TYPE_VOID:
        return nullptr;
    case IL2CPP_TYPE_BOOLEAN:
        return Number<bool>(source);
    case IL2CPP_TYPE_I1:
        return Number<int8_t>(source);
    case IL2CPP_TYPE_U1:
        return Number<uint8_t>(source);
    case IL2CPP_TYPE_I2:
        return Number<int16_t>(source);
    case IL2CPP_TYPE_U2:
    case IL2CPP_TYPE_CHAR:
        return Number<uint16_t>(source);
    case IL2CPP_TYPE_I4:
        return Number<int32_t>(source);
    case IL2CPP_TYPE_U4:
        return Number<uint32_t>(source);
    case IL2CPP_TYPE_I8:
        return Number<int64_t>(source);
    case IL2CPP_TYPE_U8:
        return Number<uint64_t>(source);
    case IL2CPP_TYPE_R4:
        return Number<float>(source);
    case IL2CPP_TYPE_R8:
        return Number<double>(source);
    case IL2CPP_TYPE_I:
    case IL2CPP_TYPE_U:
        return Hex(Number<uint64_t>(source).get<uint64_t>());
    default:
        break;
    }
    if (Reference(&type))
    {
        Il2CppObject *object;
        std::memcpy(&object, source, sizeof(object));
        if (!object)
            return nullptr;
        auto actual = Il2cpp::GetObjectClass(object);
        auto actualType = Il2cpp::GetClassType(actual);
        if (actualType->type == IL2CPP_TYPE_STRING)
            return static_cast<Il2CppString *>(object)->to_string().substr(0, 16384);
        if (Il2cpp::GetClassIsValueType(actual))
            return Decode(Il2cpp::GetUnboxedValue(object), actualType, depth + 1);
        return Root(object);
    }
    auto klass = Il2cpp::GetClassFromType(&type);
    auto size = Size(&type);
    Json fields = Json::object();
    void *iter = nullptr;
    int count = 0;
    while (auto field = Il2cpp::GetClassFields(klass, &iter))
    {
        if (Il2cpp::GetFieldFlags(field) & 0x10)
            continue;
        if (++count > 64)
            throw std::runtime_error("Struct field limit: 64.");
        auto offset = Il2cpp::GetFieldOffset(field);
        if (offset < sizeof(Il2CppObject))
            throw std::runtime_error("Unsupported struct layout.");
        offset -= sizeof(Il2CppObject);
        auto fieldType = Il2cpp::GetFieldType(field);
        auto length = Size(fieldType);
        if (offset > size || length > size - offset)
            throw std::runtime_error("Invalid struct field range.");
        fields[Il2cpp::GetFieldName(field)] =
            Decode(static_cast<const unsigned char *>(source) + offset, fieldType, depth + 1);
    }
    Json decodedObs;
    if (TryDecodeObscuredStruct(klass, fields, decodedObs))
        return {{"class", Name(klass)}, {"fields", fields}, {"obscured_decoded", decodedObs}};
    return {{"class", Name(klass)}, {"fields", fields}};
}
bool IsObscuredClassName(const std::string &clsName)
{
    return clsName.find("Obscured") != std::string::npos &&
           (clsName.find("ObscuredInt") != std::string::npos ||
            clsName.find("ObscuredUInt") != std::string::npos ||
            clsName.find("ObscuredLong") != std::string::npos ||
            clsName.find("ObscuredULong") != std::string::npos ||
            clsName.find("ObscuredShort") != std::string::npos ||
            clsName.find("ObscuredUShort") != std::string::npos ||
            clsName.find("ObscuredByte") != std::string::npos ||
            clsName.find("ObscuredSByte") != std::string::npos ||
            clsName.find("ObscuredBool") != std::string::npos ||
            clsName.find("ObscuredChar") != std::string::npos ||
            clsName.find("ObscuredFloat") != std::string::npos ||
            clsName.find("ObscuredDouble") != std::string::npos);
}
bool ExtractByteArrayField(const Json &v, std::vector<uint8_t> &bytesOut)
{
    if (!v.is_object() || !v.contains("fields") || !v["fields"].is_object())
        return false;
    const auto &f = v["fields"];
    bytesOut.clear();
    for (int i = 1; i <= 8; ++i)
    {
        std::string key = "b" + std::to_string(i);
        if (!f.contains(key))
            break;
        if (!f[key].is_number_integer() && !f[key].is_number_unsigned())
            return false;
        bytesOut.push_back(static_cast<uint8_t>(f[key].get<int>()));
    }
    return !bytesOut.empty();
}
bool TryDecodeObscuredStruct(Il2CppClass *klass, const Json &fields, Json &outDecoded)
{
    if (!klass || !fields.is_object())
        return false;
    std::string clsName = Name(klass);
    if (!IsObscuredClassName(clsName))
        return false;
    if (!fields.contains("currentCryptoKey") || !fields.contains("hiddenValue"))
        return false;
    if (fields.contains("inited") && fields["inited"].is_boolean() && !fields["inited"].get<bool>())
    {
        if (fields.contains("fakeValue"))
        {
            outDecoded = fields["fakeValue"];
            return true;
        }
        return false;
    }

    const Json &keyJ = fields["currentCryptoKey"];
    const Json &hidJ = fields["hiddenValue"];
    if (!keyJ.is_number_integer() && !keyJ.is_number_unsigned())
        return false;
    uint64_t key = keyJ.is_number_unsigned() ? keyJ.get<uint64_t>() : static_cast<uint64_t>(keyJ.get<int64_t>());

    if (clsName.find("ObscuredFloat") != std::string::npos)
    {
        uint32_t raw = 0;
        std::vector<uint8_t> b4;
        if (hidJ.is_number_integer() || hidJ.is_number_unsigned())
            raw = static_cast<uint32_t>(hidJ.get<int64_t>());
        else if (ExtractByteArrayField(hidJ, b4) && b4.size() >= 4)
            std::memcpy(&raw, b4.data(), 4);
        else
            return false;
        uint32_t dec = raw ^ static_cast<uint32_t>(key);
        float f = 0.f;
        std::memcpy(&f, &dec, sizeof(f));
        if (!std::isfinite(f))
            return false;
        outDecoded = f;
        return true;
    }
    if (clsName.find("ObscuredDouble") != std::string::npos)
    {
        uint64_t raw = 0;
        std::vector<uint8_t> b8;
        if (hidJ.is_number_unsigned())
            raw = hidJ.get<uint64_t>();
        else if (hidJ.is_number_integer())
            raw = static_cast<uint64_t>(hidJ.get<int64_t>());
        else if (ExtractByteArrayField(hidJ, b8) && b8.size() >= 8)
            std::memcpy(&raw, b8.data(), 8);
        else
            return false;
        uint64_t dec = raw ^ key;
        double d = 0.0;
        std::memcpy(&d, &dec, sizeof(d));
        if (!std::isfinite(d))
            return false;
        outDecoded = d;
        return true;
    }
    if (!hidJ.is_number_integer() && !hidJ.is_number_unsigned())
        return false;
    uint64_t hid = hidJ.is_number_unsigned() ? hidJ.get<uint64_t>() : static_cast<uint64_t>(hidJ.get<int64_t>());
    if (clsName.find("ObscuredUInt") != std::string::npos) { outDecoded = static_cast<uint32_t>(hid ^ key); return true; }
    if (clsName.find("ObscuredInt") != std::string::npos) { outDecoded = static_cast<int32_t>(static_cast<uint32_t>(hid ^ key)); return true; }
    if (clsName.find("ObscuredULong") != std::string::npos) { outDecoded = static_cast<uint64_t>(hid ^ key); return true; }
    if (clsName.find("ObscuredLong") != std::string::npos) { outDecoded = static_cast<int64_t>(hid ^ key); return true; }
    if (clsName.find("ObscuredUShort") != std::string::npos || clsName.find("ObscuredChar") != std::string::npos) { outDecoded = static_cast<uint16_t>(hid ^ key); return true; }
    if (clsName.find("ObscuredShort") != std::string::npos) { outDecoded = static_cast<int16_t>(static_cast<uint16_t>(hid ^ key)); return true; }
    if (clsName.find("ObscuredByte") != std::string::npos) { outDecoded = static_cast<uint8_t>(hid ^ key); return true; }
    if (clsName.find("ObscuredSByte") != std::string::npos) { outDecoded = static_cast<int8_t>(static_cast<uint8_t>(hid ^ key)); return true; }
    if (clsName.find("ObscuredBool") != std::string::npos) { outDecoded = (static_cast<uint8_t>(hid ^ key) != 0); return true; }
    return false;
}
Json MakeObscuredScalarEncode(Il2CppClass *klass, const Json &scalarInput, void *existingPtr)
{
    std::string clsName = Name(klass);
    uint64_t key = 444444;
    if (existingPtr)
    {
        if (auto *kf = ResolveFieldChain(klass, "currentCryptoKey"))
        {
            auto off = Il2cpp::GetFieldOffset(kf);
            auto *kt = Il2cpp::GetFieldType(kf);
            if (off >= sizeof(Il2CppObject) && kt)
            {
                off -= sizeof(Il2CppObject);
                size_t ksz = Size(kt);
                if (ksz == 1 || ksz == 2 || ksz == 4 || ksz == 8)
                {
                    uint64_t existingKey = 0;
                    std::memcpy(&existingKey, static_cast<const unsigned char *>(existingPtr) + off, ksz);
                    if (existingKey != 0)
                        key = existingKey;
                }
            }
        }
    }

    Json fields = Json::object();
    void *iter = nullptr;
    while (auto f = Il2cpp::GetClassFields(klass, &iter))
    {
        if (Il2cpp::GetFieldFlags(f) & 0x10)
            continue;
        std::string fn = Il2cpp::GetFieldName(f);
        auto *ft = Il2cpp::GetFieldType(f);
        if (fn == "currentCryptoKey")
        {
            fields[fn] = key;
        }
        else if (fn == "inited" || fn == "fakeValueActive")
        {
            fields[fn] = true;
        }
        else if (fn == "fakeValue")
        {
            fields[fn] = scalarInput;
        }
        else if (fn == "hiddenValue")
        {
            uint64_t rawPlain = 0;
            if (clsName.find("ObscuredFloat") != std::string::npos)
            {
                float fv = scalarInput.get<float>();
                uint32_t u32 = 0;
                std::memcpy(&u32, &fv, 4);
                rawPlain = u32;
            }
            else if (clsName.find("ObscuredDouble") != std::string::npos)
            {
                double dv = scalarInput.get<double>();
                std::memcpy(&rawPlain, &dv, 8);
            }
            else if (clsName.find("ObscuredBool") != std::string::npos)
            {
                rawPlain = scalarInput.is_boolean() ? (scalarInput.get<bool>() ? 1 : 0) : (scalarInput.get<int64_t>() ? 1 : 0);
            }
            else if (scalarInput.is_number_unsigned())
            {
                rawPlain = scalarInput.get<uint64_t>();
            }
            else
            {
                rawPlain = static_cast<uint64_t>(scalarInput.get<int64_t>());
            }
            uint64_t enc = rawPlain ^ key;
            size_t fsz = Size(ft);
            if (!ft || fsz == 1 || fsz == 2 || fsz == 4 || fsz == 8)
            {
                auto *fk = ft ? Il2cpp::GetClassFromType(ft) : nullptr;
                if (fk && Il2cpp::GetClassIsValueType(fk) &&
                    std::string(Il2cpp::GetClassName(fk)).find("ACTkByte") != std::string::npos)
                {
                    Json bytesObj = Json::object();
                    for (size_t i = 0; i < fsz; ++i)
                        bytesObj["b" + std::to_string(i + 1)] = static_cast<uint8_t>((enc >> (i * 8)) & 0xFFu);
                    fields[fn] = {{"fields", bytesObj}};
                }
                else
                {
                    if (fsz == 1) fields[fn] = static_cast<uint8_t>(enc);
                    else if (fsz == 2) fields[fn] = static_cast<uint16_t>(enc);
                    else if (fsz == 4) fields[fn] = static_cast<uint32_t>(enc);
                    else fields[fn] = enc;
                }
            }
            else
            {
                fields[fn] = enc;
            }
        }
    }
    return {{"fields", fields}};
}
void Prepare(Argument &argument, Il2CppType *type, const Json &value)
{
    argument.type = *type;
    argument.isReference = Reference(type);
    auto size = Size(type);
    auto bytes = std::max(size, sizeof(void *));
    if (type->byref)
    {
        if (!il2cpp_gc_alloc_fixed || !il2cpp_gc_free_fixed)
            throw std::runtime_error(
                "This runtime does not expose fixed GC allocation required for ref/out argument storage.");
        argument.fixed = il2cpp_gc_alloc_fixed(bytes);
        if (!argument.fixed)
            throw std::runtime_error("Could not allocate rooted ref/out storage.");
    }
    else
        argument.storage.resize((bytes + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
    std::memset(argument.Data(), 0, bytes);
    if (!(value.is_object() && value.value("out", false)))
        Encode(argument.Data(), type, value, argument);
    else if (!type->byref)
        throw std::runtime_error("out marker requires a byref parameter.");
    if (argument.isReference)
        std::memcpy(&argument.reference, argument.Data(), sizeof(argument.reference));
}
Json Boxed(Il2CppObject *object, Il2CppType *type)
{
    if (!object)
        return nullptr;
    auto copy = *type;
    copy.byref = 0;
    if (Reference(&copy))
    {
        Il2CppObject *ref = object;
        return Decode(&ref, &copy);
    }
    return Decode(Il2cpp::GetUnboxedValue(object), &copy);
}
void *InvokeReceiver(Il2CppClass *klass, Il2CppObject *instance)
{
    if (!instance)
        return nullptr;
    auto *actual = Il2cpp::GetObjectClass(instance);
    if (Il2cpp::GetClassIsValueType(actual ? actual : klass))
        return Il2cpp::GetUnboxedValue(instance);
    return instance;
}
FieldInfo *ResolveFieldChain(Il2CppClass *klass, const std::string &fieldName)
{
    for (Il2CppClass *c = klass; c; c = Il2cpp::GetClassParent(c))
        if (auto *f = Il2cpp::GetClassField(c, fieldName.c_str()))
            return f;
    return nullptr;
}
MethodInfo *FindMethodOnChain(Il2CppClass *klass, const char *name, int paramCount)
{
    for (Il2CppClass *c = klass; c; c = Il2cpp::GetClassParent(c))
    {
        void *iter = nullptr;
        while (auto *m = Il2cpp::GetClassMethods(c, &iter))
        {
            if (std::strcmp(Il2cpp::GetMethodName(m), name) == 0 &&
                (paramCount < 0 || static_cast<int>(Il2cpp::GetMethodParamCount(m)) == paramCount))
                return m;
        }
    }
    return nullptr;
}
std::string LowerAscii(std::string s)
{
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
bool ReadLightweightField(FieldInfo *field, Il2CppObject *instance, Json &out)
{
    if (!field)
        return false;
    bool isStatic = (Il2cpp::GetFieldFlags(field) & 0x10) != 0;
    if (!isStatic && !instance)
        return false;
    Il2CppObject *valObj = Il2cpp::GetFieldValueObject(isStatic ? nullptr : instance, field);
    auto *ft = Il2cpp::GetFieldType(field);
    if (!ft)
        return false;
    Il2CppType copy = *ft;
    copy.byref = 0;
    auto base = Underlying(&copy);
    if (!valObj)
    {
        out = nullptr;
        return true;
    }
    if (base.type >= IL2CPP_TYPE_BOOLEAN && base.type <= IL2CPP_TYPE_R8)
    {
        out = Decode(Il2cpp::GetUnboxedValue(valObj), &copy);
        return true;
    }
    if (base.type == IL2CPP_TYPE_STRING || Il2cpp::GetObjectClass(valObj) == Il2cpp::FindClass("System.String"))
    {
        out = static_cast<Il2CppString *>(valObj)->to_string().substr(0, 512);
        return true;
    }
    if (base.type == IL2CPP_TYPE_I || base.type == IL2CPP_TYPE_U)
    {
        out = Decode(Il2cpp::GetUnboxedValue(valObj), &copy);
        return true;
    }
    out = Hex(reinterpret_cast<uintptr_t>(valObj));
    return true;
}
bool MatchesPredicate(const Json &actual, const std::string &op, const Json &expected)
{
    if (op == "contains")
    {
        std::string a = actual.is_string() ? actual.get<std::string>() : actual.dump();
        std::string b = expected.is_string() ? expected.get<std::string>() : expected.dump();
        return LowerAscii(a).find(LowerAscii(b)) != std::string::npos;
    }
    if (actual.is_number() && expected.is_number())
    {
        double a = actual.get<double>();
        double b = expected.get<double>();
        if (op == "eq" || op.empty()) return std::abs(a - b) <= 1e-6;
        if (op == "ne") return std::abs(a - b) > 1e-6;
        if (op == "gt") return a > b;
        if (op == "gte") return a >= b;
        if (op == "lt") return a < b;
        if (op == "lte") return a <= b;
    }
    if (op == "eq" || op.empty())
        return actual == expected;
    if (op == "ne")
        return actual != expected;
    return false;
}
Json SummarizeValueNoRoot(Il2CppObject *obj, Il2CppType *hintType, Argument &keepOwner)
{
    if (!obj)
        return nullptr;
    keepOwner.Keep(obj);
    auto *actual = Il2cpp::GetObjectClass(obj);
    auto *t = actual ? Il2cpp::GetClassType(actual) : hintType;
    if (!t)
        return Hex(reinterpret_cast<uintptr_t>(obj));
    if (t->type == IL2CPP_TYPE_STRING)
        return static_cast<Il2CppString *>(obj)->to_string().substr(0, 512);
    if (actual && Il2cpp::GetClassIsValueType(actual))
        return Decode(Il2cpp::GetUnboxedValue(obj), t);
    // Reference object: read common identifier fields safely without creating root handles
    Json summary = Json::object();
    summary["class"] = Name(actual);
    summary["address"] = Hex(reinterpret_cast<uintptr_t>(obj));
    for (const char *idField : {"id", "ID", "Id", "itemId", "ItemId", "name", "Name", "_name"})
    {
        if (auto *f = ResolveFieldChain(actual, idField))
        {
            Json fv;
            if (ReadLightweightField(f, obj, fv) && !fv.is_null())
                summary[idField] = fv;
        }
    }
    return summary;
}
Json CreateArrayTool(const Json &args)
{
    Json clsArgs = {{"class", args.at("element_class").get<std::string>()}};
    if (args.contains("image") && args["image"].is_string() && !args["image"].get_ref<const std::string &>().empty())
        clsArgs["image"] = args["image"];
    auto *elemKlass = Class(clsArgs);
    if (Il2cpp::GetClassIsStatic(elemKlass) || Il2cpp::GetClassIsGeneric(elemKlass))
        throw std::runtime_error("Cannot create array of static or open generic class.");

    const bool hasElems = args.contains("elements") && args["elements"].is_array();
    size_t len = 0;
    if (args.contains("length"))
    {
        int req = args["length"].get<int>();
        if (req < 0 || req > 512)
            throw std::runtime_error("Array length must be 0..512.");
        len = static_cast<size_t>(req);
    }
    else if (hasElems)
    {
        len = args["elements"].size();
    }
    if (len > 512)
        throw std::runtime_error("Array length must be 0..512.");
    if (hasElems && args["elements"].size() > len)
        throw std::runtime_error("elements count exceeds length.");

    auto *arr = Il2cpp::ArrayNew(elemKlass, static_cast<il2cpp_array_size_t>(len));
    if (!arr)
        throw std::runtime_error("Array allocation failed.");
    auto *arrObj = reinterpret_cast<Il2CppObject *>(arr);
    Argument owner;
    owner.Keep(arrObj);

    if (hasElems && !args["elements"].empty())
    {
        auto *sysArray = Il2cpp::FindClass("System.Array");
        MethodInfo *setValue = nullptr;
        void *iter = nullptr;
        if (sysArray)
        {
            while (auto *m = Il2cpp::GetClassMethods(sysArray, &iter))
            {
                if (std::strcmp(Il2cpp::GetMethodName(m), "SetValue") == 0 &&
                    Il2cpp::GetMethodParamCount(m) == 2 && !Il2cpp::GetIsMethodGeneric(m))
                {
                    auto *p0 = Il2cpp::GetMethodParam(m, 0);
                    auto *p1 = Il2cpp::GetMethodParam(m, 1);
                    if (p0 && p1 && p0->type == IL2CPP_TYPE_OBJECT && p1->type == IL2CPP_TYPE_I4)
                    {
                        setValue = m;
                        break;
                    }
                }
            }
        }
        if (!setValue)
            throw std::runtime_error("System.Array.SetValue(object, int) unavailable.");

        Il2CppType *elemType = Il2cpp::GetClassType(elemKlass);
        const bool isRef = Reference(elemType);
        const auto &elems = args["elements"];
        for (size_t i = 0; i < elems.size(); ++i)
        {
            Il2CppObject *valObj = nullptr;
            if (isRef)
            {
                Encode(&valObj, elemType, elems[i], owner);
            }
            else
            {
                valObj = Il2cpp::NewObject(elemKlass);
                if (!valObj)
                    throw std::runtime_error("Failed to allocate boxed element for array.");
                owner.Keep(valObj);
                Encode(Il2cpp::GetUnboxedValue(valObj), elemType, elems[i], owner);
            }
            int32_t idx = static_cast<int32_t>(i);
            void *params[2] = {valObj, &idx};
            Il2CppException *exc = nullptr;
            Il2cpp::RuntimeInvoke(setValue, arrObj, params, &exc);
            if (exc)
                throw std::runtime_error("Array.SetValue raised a managed exception.");
        }
    }

    Json out = Root(arrObj);
    out["element_class"] = Name(elemKlass);
    out["length"] = len;
    return out;
}
Json BatchReadFieldsTool(const Json &args)
{
    if (!args.contains("fields") || !args["fields"].is_array() || args["fields"].empty() ||
        args["fields"].size() > 24)
        throw std::runtime_error("fields must be a non-empty array of up to 24 field names.");
    std::vector<std::string> fieldNames;
    for (const auto &f : args["fields"])
        fieldNames.push_back(f.get<std::string>());

    std::vector<Il2CppObject *> targets;
    std::vector<std::shared_ptr<Il2CppObject>> retained;
    Il2CppClass *hintKlass =
        (args.contains("class") && args["class"].is_string() && !args["class"].get_ref<const std::string &>().empty())
            ? Class(args)
            : nullptr;

    if (args.contains("object_id"))
    {
        auto *obj = ObjectById(args.at("object_id").get<uint64_t>());
        if (hintKlass)
            Object(args, hintKlass); // reuse type validation
        targets.push_back(obj);
    }
    else if (args.contains("object_ids") && args["object_ids"].is_array())
    {
        for (const auto &oid : args["object_ids"])
        {
            if (targets.size() >= 64)
                break;
            auto *obj = ObjectById(oid.get<uint64_t>());
            if (hintKlass)
            {
                Json single = {{"object_id", oid}};
                Object(single, hintKlass);
            }
            targets.push_back(obj);
        }
    }
    else
    {
        if (!hintKlass)
            throw std::runtime_error("Provide object_id, object_ids, or class.");
        const std::string scope = args.value("scope", "managed");
        const int offset = std::max(0, args.value("offset", 0));
        const int limit = std::clamp(args.value("limit", 32), 1, 64);
        if (scope == "managed")
        {
            auto snap = Il2cpp::GC::FindObjectsForTypeSnapshot(hintKlass, static_cast<size_t>(offset + limit));
            for (size_t i = static_cast<size_t>(offset);
                 i < snap.objects.size() && targets.size() < static_cast<size_t>(limit); ++i)
            {
                if (snap.objects[i])
                {
                    retained.push_back(snap.objects[i]);
                    targets.push_back(snap.objects[i].get());
                }
            }
        }
        else if (scope == "unity")
        {
            auto *resCls = Il2cpp::FindClass("UnityEngine.Resources");
            MethodInfo *finder = resCls ? FindMethodOnChain(resCls, "FindObjectsOfTypeAll", 1) : nullptr;
            if (!finder)
                throw std::runtime_error("Unity Resources finder unavailable; try scope=managed.");
            void *fparams[] = {Il2cpp::GetTypeObject(Il2cpp::GetClassType(hintKlass))};
            Il2CppException *exc = nullptr;
            auto *res = Il2cpp::RuntimeInvoke(finder, nullptr, fparams, &exc);
            auto *arr = (!exc && res) ? reinterpret_cast<Il2CppArray<Il2CppObject *> *>(res) : nullptr;
            if (arr)
            {
                auto *data = reinterpret_cast<Il2CppObject **>(
                    reinterpret_cast<unsigned char *>(arr) + sizeof(_Il2CppArray));
                for (uint32_t i = static_cast<uint32_t>(offset);
                     i < arr->length() && targets.size() < static_cast<size_t>(limit); ++i)
                {
                    if (data[i])
                    {
                        retained.push_back(Il2cpp::GC::RetainObject(data[i]));
                        targets.push_back(data[i]);
                    }
                }
            }
        }
        else
            throw std::runtime_error("scope must be managed or unity.");
    }

    Json rows = Json::array();
    for (auto *obj : targets)
    {
        if (!obj)
            continue;
        auto *objKlass = Il2cpp::GetObjectClass(obj);
        Json row = Root(obj);
        row["address"] = Hex(reinterpret_cast<uintptr_t>(obj));
        Json values = Json::object();
        for (const auto &fname : fieldNames)
        {
            auto *f = ResolveFieldChain(objKlass, fname);
            if (!f)
            {
                values[fname] = nullptr;
                continue;
            }
            bool isStatic = (Il2cpp::GetFieldFlags(f) & 0x10) != 0;
            try
            {
                values[fname] = FieldValue(f, isStatic ? nullptr : obj);
            }
            catch (const std::exception &)
            {
                values[fname] = nullptr;
            }
        }
        row["fields"] = std::move(values);
        rows.push_back(std::move(row));
    }
    return {{"count", rows.size()}, {"objects", std::move(rows)}};
}
Json InspectDictionaryTool(const Json &args)
{
    Il2CppObject *dictObj = nullptr;
    Argument owner;
    if (args.contains("field") && args["field"].is_string() && !args["field"].get_ref<const std::string &>().empty())
    {
        auto fname = args["field"].get<std::string>();
        Il2CppObject *container = args.contains("object_id") ? ObjectById(args.at("object_id").get<uint64_t>()) : nullptr;
        Il2CppClass *containerKlass = container ? Il2cpp::GetObjectClass(container)
                                                : (args.contains("class") ? Class(args) : nullptr);
        if (!containerKlass)
            throw std::runtime_error("Provide class or object_id when reading dictionary field.");
        auto *f = ResolveFieldChain(containerKlass, fname);
        if (!f)
            throw std::runtime_error("Dictionary field not found.");
        bool isStatic = (Il2cpp::GetFieldFlags(f) & 0x10) != 0;
        if (!isStatic && !container)
            throw std::runtime_error("Instance dictionary field requires object_id.");
        dictObj = Il2cpp::GetFieldValueObject(isStatic ? nullptr : container, f);
    }
    else if (args.contains("object_id"))
    {
        dictObj = ObjectById(args.at("object_id").get<uint64_t>());
    }
    else
    {
        throw std::runtime_error("Provide object_id or class+field.");
    }

    if (!dictObj)
        return {{"count", 0}, {"entries", Json::array()}, {"null", true}};
    owner.Keep(dictObj);

    auto *dictKlass = Il2cpp::GetObjectClass(dictObj);
    auto *getEnum = FindMethodOnChain(dictKlass, "GetEnumerator", 0);
    if (!getEnum)
        throw std::runtime_error("Object does not expose GetEnumerator().");

    Il2CppException *exc = nullptr;
    auto *enumerator = Il2cpp::RuntimeInvoke(getEnum, InvokeReceiver(dictKlass, dictObj), nullptr, &exc);
    if (exc || !enumerator)
        throw std::runtime_error("GetEnumerator() failed.");
    owner.Keep(enumerator);

    auto *enKlass = Il2cpp::GetObjectClass(enumerator);
    auto *moveNext = FindMethodOnChain(enKlass, "MoveNext", 0);
    auto *getCurrent = FindMethodOnChain(enKlass, "get_Current", 0);
    if (!moveNext || !getCurrent)
        throw std::runtime_error("Enumerator lacks MoveNext/get_Current.");

    const std::string keyFilter = LowerAscii(args.value("key_filter", ""));
    const int offset = std::max(0, args.value("offset", 0));
    const int limit = std::clamp(args.value("limit", 50), 1, 100);
    const int maxScan = std::clamp(args.value("max_scan", 4096), 64, 16384);
    const bool rootObjects = args.value("root_objects", true);

    Json entries = Json::array();
    int totalMatched = 0;
    int totalIterated = 0;
    bool truncated = false;

    while (totalIterated < maxScan)
    {
        Il2CppException *mExc = nullptr;
        auto *hasMoreObj = Il2cpp::RuntimeInvoke(moveNext, InvokeReceiver(enKlass, enumerator), nullptr, &mExc);
        if (mExc || !hasMoreObj)
            break;
        bool hasMore = *static_cast<bool *>(Il2cpp::GetUnboxedValue(hasMoreObj));
        if (!hasMore)
            break;
        ++totalIterated;

        Il2CppException *cExc = nullptr;
        auto *kvpObj = Il2cpp::RuntimeInvoke(getCurrent, InvokeReceiver(enKlass, enumerator), nullptr, &cExc);
        if (cExc || !kvpObj)
            continue;
        owner.Keep(kvpObj);
        auto *kvpKlass = Il2cpp::GetObjectClass(kvpObj);
        FieldInfo *kf = ResolveFieldChain(kvpKlass, "key");
        if (!kf) kf = ResolveFieldChain(kvpKlass, "Key");
        FieldInfo *vf = ResolveFieldChain(kvpKlass, "value");
        if (!vf) vf = ResolveFieldChain(kvpKlass, "Value");
        if (!kf || !vf)
            continue;

        Argument rowKeep;
        auto *kObj = Il2cpp::GetFieldValueObject(kvpObj, kf);
        auto *vObj = Il2cpp::GetFieldValueObject(kvpObj, vf);
        Json kSummary = SummarizeValueNoRoot(kObj, Il2cpp::GetFieldType(kf), rowKeep);
        Json vSummary = SummarizeValueNoRoot(vObj, Il2cpp::GetFieldType(vf), rowKeep);

        if (!keyFilter.empty())
        {
            std::string hay = LowerAscii(kSummary.dump() + " " + vSummary.dump());
            if (hay.find(keyFilter) == std::string::npos)
                continue;
        }

        if (totalMatched >= offset && static_cast<int>(entries.size()) < limit)
        {
            Json kOut = kSummary;
            Json vOut = vSummary;
            if (rootObjects)
            {
                auto *kt = Il2cpp::GetFieldType(kf);
                auto *vt = Il2cpp::GetFieldType(vf);
                if (kObj && kt && Reference(kt) &&
                    Il2cpp::GetObjectClass(kObj) != Il2cpp::FindClass("System.String"))
                {
                    Json rk = Root(kObj);
                    if (kSummary.is_object())
                        for (auto it = kSummary.begin(); it != kSummary.end(); ++it)
                            rk[it.key()] = it.value();
                    kOut = std::move(rk);
                }
                if (vObj && vt && Reference(vt) &&
                    Il2cpp::GetObjectClass(vObj) != Il2cpp::FindClass("System.String"))
                {
                    Json rv = Root(vObj);
                    if (vSummary.is_object())
                        for (auto it = vSummary.begin(); it != vSummary.end(); ++it)
                            rv[it.key()] = it.value();
                    vOut = std::move(rv);
                }
            }
            entries.push_back({{"key", std::move(kOut)}, {"value", std::move(vOut)}});
        }
        ++totalMatched;
    }
    if (totalIterated >= maxScan)
        truncated = true;
    else if (offset + static_cast<int>(entries.size()) < totalMatched)
        truncated = true;

    return {{"class", Name(dictKlass)},
            {"scanned", totalIterated},
            {"matched", totalMatched},
            {"offset", offset},
            {"limit", limit},
            {"truncated", truncated},
            {"entries", std::move(entries)}};
}
Json FindObjectsWhereTool(const Json &args)
{
    auto *klass = Class(args);
    const std::string fieldName = args.at("field").get<std::string>();
    const std::string op = args.value("op", "eq");
    const Json expected = args.at("value");
    const std::string scope = args.value("scope", "managed");
    const int offset = std::max(0, args.value("offset", 0));
    const int limit = std::clamp(args.value("limit", 50), 1, 100);
    const int maxScan = std::clamp(args.value("max_scan", 2048), 16, 4096);

    std::vector<std::string> extraFields;
    if (args.contains("read_fields") && args["read_fields"].is_array())
    {
        for (const auto &f : args["read_fields"])
        {
            if (extraFields.size() >= 16)
                break;
            extraFields.push_back(f.get<std::string>());
        }
    }

    std::vector<Il2CppObject *> candidates;
    std::vector<std::shared_ptr<Il2CppObject>> retained;
    bool sourceTruncated = false;

    if (scope == "managed")
    {
        auto snap = Il2cpp::GC::FindObjectsForTypeSnapshot(klass, static_cast<size_t>(maxScan));
        sourceTruncated = snap.truncated;
        for (const auto &obj : snap.objects)
        {
            if (obj)
            {
                retained.push_back(obj);
                candidates.push_back(obj.get());
            }
        }
    }
    else if (scope == "unity")
    {
        auto *resCls = Il2cpp::FindClass("UnityEngine.Resources");
        MethodInfo *finder = resCls ? FindMethodOnChain(resCls, "FindObjectsOfTypeAll", 1) : nullptr;
        if (!finder)
            throw std::runtime_error("Unity Resources finder unavailable; try scope=managed.");
        void *fparams[] = {Il2cpp::GetTypeObject(Il2cpp::GetClassType(klass))};
        Il2CppException *exc = nullptr;
        auto *res = Il2cpp::RuntimeInvoke(finder, nullptr, fparams, &exc);
        auto *arr = (!exc && res) ? reinterpret_cast<Il2CppArray<Il2CppObject *> *>(res) : nullptr;
        if (arr)
        {
            auto *data = reinterpret_cast<Il2CppObject **>(
                reinterpret_cast<unsigned char *>(arr) + sizeof(_Il2CppArray));
            uint32_t cap = std::min<uint32_t>(arr->length(), static_cast<uint32_t>(maxScan));
            sourceTruncated = cap < arr->length();
            for (uint32_t i = 0; i < cap; ++i)
            {
                if (data[i])
                {
                    retained.push_back(Il2cpp::GC::RetainObject(data[i]));
                    candidates.push_back(data[i]);
                }
            }
        }
    }
    else
        throw std::runtime_error("scope must be managed or unity.");

    Json matches = Json::array();
    int totalMatched = 0;
    for (auto *obj : candidates)
    {
        auto *objKlass = Il2cpp::GetObjectClass(obj);
        auto *f = ResolveFieldChain(objKlass, fieldName);
        if (!f)
            continue;
        Json actualVal;
        if (!ReadLightweightField(f, obj, actualVal))
            continue;
        if (!MatchesPredicate(actualVal, op, expected))
            continue;

        if (totalMatched >= offset && static_cast<int>(matches.size()) < limit)
        {
            Json row = Root(obj);
            row["address"] = Hex(reinterpret_cast<uintptr_t>(obj));
            row["matched_value"] = actualVal;
            if (!extraFields.empty())
            {
                Json vals = Json::object();
                for (const auto &fn : extraFields)
                {
                    auto *ef = ResolveFieldChain(objKlass, fn);
                    if (!ef) { vals[fn] = nullptr; continue; }
                    bool isStat = (Il2cpp::GetFieldFlags(ef) & 0x10) != 0;
                    try { vals[fn] = FieldValue(ef, isStat ? nullptr : obj); }
                    catch (const std::exception &) { vals[fn] = nullptr; }
                }
                row["fields"] = std::move(vals);
            }
            matches.push_back(std::move(row));
        }
        ++totalMatched;
    }

    return {{"class", Name(klass)},
            {"field", fieldName},
            {"scanned", candidates.size()},
            {"matched", totalMatched},
            {"offset", offset},
            {"truncated", sourceTruncated || offset + static_cast<int>(matches.size()) < totalMatched},
            {"objects", std::move(matches)}};
}
} // namespace

std::function<Il2CppObject *(void *)> PrepareRedirectCall(MethodInfo *method, const Json &values)
{
    if (!values.is_array() || values.size() > 16 || values.size() != Il2cpp::GetMethodParamCount(method))
        throw std::runtime_error("Enter one JSON value per target argument (maximum 16).");
    std::vector<std::shared_ptr<Argument>> storage;
    std::vector<void *> params;
    for (size_t i = 0; i < values.size(); ++i)
    {
        auto *type = Il2cpp::GetMethodParam(method, i);
        if (!type || type->byref)
            throw std::runtime_error("An adapted redirect requires by-value target arguments.");
        auto arg = std::make_shared<Argument>();
        Prepare(*arg, type, values[i]);
        params.push_back(arg->Parameter());
        storage.push_back(std::move(arg));
    }
    return [method, storage = std::move(storage), params = std::move(params)](void *receiver) mutable {
        Il2CppException *exception = nullptr;
        auto *result = Il2cpp::RuntimeInvoke(method, receiver, params.data(), &exception);
        return exception ? nullptr : result;
    };
}

bool PatchableField(FieldInfo *field)
{
    if (!field || (Il2cpp::GetFieldFlags(field) & (0x10 | 0x20 | 0x40))) return false;
    auto type = Il2cpp::GetFieldType(field);
    if (!type || type->byref) return false;
    auto base = Underlying(type);
    return (base.type >= IL2CPP_TYPE_BOOLEAN && base.type <= IL2CPP_TYPE_R8) ||
           base.type == IL2CPP_TYPE_STRING;
}

EncodedFieldWrite PrepareFieldWrite(FieldInfo *field, const Json &input)
{
    if (!PatchableField(field))
        throw std::runtime_error("Select a writable scalar, enum or string instance field.");
    if (input.is_string() && input.get_ref<const std::string &>().find('\0') != std::string::npos)
        throw std::runtime_error("Embedded NUL characters are unsupported.");
    auto value = std::make_shared<Argument>();
    Prepare(*value, Il2cpp::GetFieldType(field), input);
    EncodedFieldWrite result;
    result.write = [field, value](Il2CppObject *instance) {
        Il2cpp::SetFieldValue(instance, field, value->Parameter());
    };
    if (value->isReference) result.reference = Il2cpp::GC::RetainObject(value->reference);
    else {
        const auto size = Size(Il2cpp::GetFieldType(field));
        if (size > sizeof(result.scalarBits)) throw std::runtime_error("Scalar field exceeds encoded storage.");
        std::memcpy(&result.scalarBits, value->Data(), size);
    }
    return result;
}
std::function<void(Il2CppObject *)> FieldWriter(FieldInfo *field, const Json &input)
{
    return PrepareFieldWrite(field, input).write;
}

Json FieldValue(FieldInfo *field, Il2CppObject *instance)
{
    return Boxed(Il2cpp::GetFieldValueObject(instance, field), Il2cpp::GetFieldType(field));
}

MethodInfo *Method(const Json &args, int count, Il2CppClass *klassOverride)
{
    auto klass = klassOverride ? klassOverride : Class(args);
    MethodInfo *found = nullptr;
    void *iter = nullptr;
    auto name = args.at("method").get<std::string>();
    auto signature = args.value("signature", "");
    while (auto candidate = Il2cpp::GetClassMethods(klass, &iter))
    {
        if (name != Il2cpp::GetMethodName(candidate) ||
            (count >= 0 && Il2cpp::GetMethodParamCount(candidate) != static_cast<uint32_t>(count)))
            continue;
        if (!signature.empty() && signature != Il2cpp::GetMethodSignature(candidate))
            continue;
        if (found)
            throw std::runtime_error("Ambiguous overload; provide exact inspect_class signature.");
        found = candidate;
    }
    if (!found || Il2cpp::GetIsMethodGeneric(found))
        throw std::runtime_error("Method unavailable or generic definition unsupported.");
    return found;
}
Json TypedTool(const std::string &name, const Json &args)
{
    if (name == "create_array")
        return CreateArrayTool(args);
    if (name == "batch_read_fields")
        return BatchReadFieldsTool(args);
    if (name == "inspect_dictionary")
        return InspectDictionaryTool(args);
    if (name == "find_objects_where")
        return FindObjectsWhereTool(args);
    auto klass = ClassForInstance(args, Class(args));
    if (name == "enum_values")
    {
        if (!Il2cpp::GetClassIsEnum(klass))
            throw std::runtime_error("Class is not an enum.");
        Json values = Json::object();
        void *iter = nullptr;
        auto type = Il2cpp::GetClassType(klass);
        Argument storage;
        Prepare(storage, type, 0);
        while (auto field = Il2cpp::GetClassFields(klass, &iter))
            if (Il2cpp::GetFieldFlags(field) & 0x40)
            {
                Il2cpp::GetFieldStaticValue(field, storage.Data());
                values[Il2cpp::GetFieldName(field)] = Decode(storage.Data(), type);
                if (values.size() >= 256)
                    break;
            }
        return {{"values", values}};
    }
    if (name == "new_object")
    {
        if (!il2cpp_class_get_flags || (il2cpp_class_get_flags(klass) & (0x20 | 0x80)) ||
            Il2cpp::GetClassIsStatic(klass) || Il2cpp::GetClassIsGeneric(klass))
            throw std::runtime_error(
                "Cannot allocate static, abstract, interface or generic-definition classes.");
        auto object = Il2cpp::NewObject(klass);
        if (!object)
            throw std::runtime_error("Object allocation failed.");
        Argument owner;
        owner.Keep(object);
        if (args.value("constructor", true))
        {
            auto ctor = Il2cpp::GetClassMethod(klass, ".ctor", 0);
            if (!ctor)
                throw std::runtime_error("No parameterless constructor; set constructor=false explicitly for "
                                         "uninitialized allocation.");
            Il2CppException *exception = nullptr;
            Il2cpp::RuntimeInvoke(ctor, InvokeReceiver(klass, object), nullptr, &exception);
            if (exception)
                throw std::runtime_error("Constructor raised a managed exception.");
        }
        return Root(object);
    }
    if (name == "read_field" || name == "write_field")
    {
        auto field = ResolveFieldChain(klass, args.at("field").get<std::string>());
        if (!field)
            throw std::runtime_error("Field not found.");
        auto flags = Il2cpp::GetFieldFlags(field);
        bool stat = flags & 0x10;
        auto instance = stat ? nullptr : Object(args, klass);
        auto type = Il2cpp::GetFieldType(field);
        if (name == "write_field")
        {
            if (flags & (0x20 | 0x40))
                throw std::runtime_error("Readonly/literal fields cannot be written.");
            Argument value;
            Json inputVal = args.at("value");
            if (type && !stat && instance && (inputVal.is_number() || inputVal.is_boolean()))
            {
                auto *fk = Il2cpp::GetClassFromType(type);
                if (fk && IsObscuredClassName(Name(fk)))
                {
                    auto foff = Il2cpp::GetFieldOffset(field);
                    void *livePtr = reinterpret_cast<unsigned char *>(instance) + foff;
                    inputVal = MakeObscuredScalarEncode(fk, inputVal, livePtr);
                }
            }
            Prepare(value, type, inputVal);
            // IL2CPP's setter performs the required GC write barriers for references and structs.
            if (stat)
                Il2cpp::SetFieldStaticValue(field, value.Parameter());
            else
                Il2cpp::SetFieldValue(instance, field, value.Parameter());
        }
        return {{"value", Boxed(Il2cpp::GetFieldValueObject(instance, field), type)}};
    }
    if (name == "invoke_method")
    {
        auto values = args.value("arguments", Json::array());
        if (!values.is_array() || values.size() > 16)
            throw std::runtime_error("Argument limit: 16.");
        auto method = Method(args, values.size(), klass);
        auto instance = Il2cpp::GetIsMethodStatic(method) ? nullptr : Object(args, klass);
        std::vector<std::unique_ptr<Argument>> storage;
        std::vector<void *> params;
        for (size_t i = 0; i < values.size(); ++i)
        {
            auto value = std::make_unique<Argument>();
            Prepare(*value, Il2cpp::GetMethodParam(method, i), values[i]);
            params.push_back(value->Parameter());
            storage.push_back(std::move(value));
        }
        Il2CppException *exception = nullptr;
        auto result =
            Il2cpp::RuntimeInvoke(method, InvokeReceiver(klass, instance), params.empty() ? nullptr : params.data(), &exception);
        if (exception)
            throw std::runtime_error("Invoked method raised a managed exception.");
        Argument returned;
        returned.Keep(result);
        Json out = Json::object();
        for (size_t i = 0; i < storage.size(); ++i)
            if (storage[i]->type.byref)
            {
                auto &a = *storage[i];
                out[std::to_string(i)] = Decode(a.Data(), &a.type);
            }
        return {{"result", Boxed(result, Il2cpp::GetMethodReturnType(method))}, {"byref", out}};
    }
    if (name == "invoke_method_batch")
    {
        auto values = args.value("arguments", Json::array());
        if (!values.is_array() || values.size() > 16)
            throw std::runtime_error("Argument limit: 16.");
        auto method = Method(args, values.size(), klass);
        const bool isStatic = Il2cpp::GetIsMethodStatic(method);
        const int callCount = std::clamp(args.value("call_count", 1), 1, 64);
        const bool allInstances = args.value("all_instances", false);
        const int maxInstances = std::clamp(args.value("max_instances", 64), 1, 128);

        std::vector<Il2CppObject *> receivers;
        std::vector<std::shared_ptr<Il2CppObject>> retained;
        if (isStatic)
        {
            receivers.push_back(nullptr);
        }
        else if (args.contains("object_ids") && args["object_ids"].is_array() && !args["object_ids"].empty())
        {
            for (const auto &oid : args["object_ids"])
            {
                if (static_cast<int>(receivers.size()) >= maxInstances)
                    break;
                Json single = {{"object_id", oid}};
                receivers.push_back(Object(single, klass));
            }
        }
        else if (allInstances)
        {
            const std::string scope = args.value("scope", "unity");
            if (scope == "managed")
            {
                auto snap = Il2cpp::GC::FindObjectsForTypeSnapshot(klass, static_cast<size_t>(maxInstances));
                for (const auto &obj : snap.objects)
                {
                    if (obj)
                    {
                        retained.push_back(obj);
                        receivers.push_back(obj.get());
                    }
                }
            }
            else
            {
                auto *resources = Il2cpp::FindClass("UnityEngine.Resources");
                MethodInfo *finder = nullptr;
                void *iter = nullptr;
                if (resources)
                    while (auto *cand = Il2cpp::GetClassMethods(resources, &iter))
                        if (std::string(Il2cpp::GetMethodName(cand)) == "FindObjectsOfTypeAll" &&
                            Il2cpp::GetMethodParamCount(cand) == 1 && !Il2cpp::GetIsMethodGeneric(cand))
                        {
                            finder = cand;
                            break;
                        }
                if (finder)
                {
                    void *fparams[] = {Il2cpp::GetTypeObject(Il2cpp::GetClassType(klass))};
                    Il2CppException *fexc = nullptr;
                    auto *res = Il2cpp::RuntimeInvoke(finder, nullptr, fparams, &fexc);
                    auto *arr = (!fexc && res) ? reinterpret_cast<Il2CppArray<Il2CppObject *> *>(res) : nullptr;
                    if (arr)
                    {
                        auto *data = reinterpret_cast<Il2CppObject **>(
                            reinterpret_cast<unsigned char *>(arr) + sizeof(_Il2CppArray));
                        for (uint32_t i = 0; i < arr->length() && static_cast<int>(receivers.size()) < maxInstances; ++i)
                        {
                            if (data[i])
                            {
                                retained.push_back(Il2cpp::GC::RetainObject(data[i]));
                                receivers.push_back(data[i]);
                            }
                        }
                    }
                }
            }
            if (receivers.empty())
                throw std::runtime_error("No live instances found for batch invocation.");
        }
        else
        {
            receivers.push_back(Object(args, klass));
        }

        const size_t totalPlanned = receivers.size() * static_cast<size_t>(callCount);
        if (totalPlanned > 256)
            throw std::runtime_error("Batch invocation limit is 256 total calls (instances * call_count).");

        std::vector<std::unique_ptr<Argument>> storage;
        std::vector<void *> params;
        for (size_t i = 0; i < values.size(); ++i)
        {
            auto value = std::make_unique<Argument>();
            Prepare(*value, Il2cpp::GetMethodParam(method, i), values[i]);
            params.push_back(value->Parameter());
            storage.push_back(std::move(value));
        }

        int okCount = 0;
        int failCount = 0;
        Json sampleResults = Json::array();
        auto *retType = Il2cpp::GetMethodReturnType(method);
        for (Il2CppObject *recv : receivers)
        {
            for (int r = 0; r < callCount; ++r)
            {
                Il2CppException *exception = nullptr;
                auto *result = Il2cpp::RuntimeInvoke(method, InvokeReceiver(klass, recv), params.empty() ? nullptr : params.data(), &exception);
                if (exception)
                {
                    ++failCount;
                    continue;
                }
                ++okCount;
                if (sampleResults.size() < 16)
                {
                    Argument returned;
                    returned.Keep(result);
                    sampleResults.push_back(Boxed(result, retType));
                }
            }
        }
        return {{"class", Name(klass)},
                {"method", Il2cpp::GetMethodName(method)},
                {"instances", receivers.size()},
                {"call_count", callCount},
                {"ok", okCount},
                {"failed", failCount},
                {"sample_results", sampleResults}};
    }
    throw std::runtime_error("Unknown typed runtime tool.");
}
} // namespace Core::Native
