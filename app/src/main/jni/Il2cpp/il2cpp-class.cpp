//
// Created by misman on 02/09/23.
//

#include <algorithm>
#include <string>
#include <locale>
#include <codecvt>
#include <unordered_map>
#include "il2cpp-class.h"
#include "Il2cpp.h"
#include "Il2cpp/il2cpp-tabledefs.h"
#include "Tool/Util.h"
#include <cstring>
#include "sstream"

extern Il2CppClass *(*il2cpp_class_get_element_class)(Il2CppClass *);
extern int (*il2cpp_array_element_size)(Il2CppClass *);
extern int (*il2cpp_class_get_rank)(Il2CppClass *);

std::string toHex(uintptr_t my_integer)
{

    std::stringstream sstream;
    sstream << "0x" << std::uppercase << std::hex << my_integer;
    return sstream.str();
}

bool isVisited(std::vector<uintptr_t> &visited, Il2CppObject *object)
{
    return visited.size() > 0 && std::find(visited.begin(), visited.end(), (uintptr_t)object) != visited.end();
}

std::vector<std::function<nlohmann::ordered_json(Il2CppObject *, Il2CppType *, size_t)>> callbacks;
void AddCustomDumpHandler(std::function<nlohmann::ordered_json(Il2CppObject *, Il2CppType *, size_t)> handler)
{
    callbacks.push_back(handler);
}

nlohmann::ordered_json Handler(Il2CppObject *object, Il2CppType *type, size_t maxDepth)
{
    for (auto callback : callbacks)
    {
        auto res = callback(object, type, maxDepth);
        if (!res.empty())
        {
            return res;
        }
    }
    return nlohmann::ordered_json{};
}

int ListArraySize = 5;
bool NoCircularReference = true;
bool IncludeProperties = false;

namespace Il2cpp {
void SetIncludeProperties(bool enabled) { IncludeProperties = enabled; }
bool GetIncludeProperties() { return IncludeProperties; }
void SetArrayMaxLength(int length) { ListArraySize = std::clamp(length, 1, 512); }
int GetArrayMaxLength() { return ListArraySize; }
} // namespace Il2cpp

void ChangeMaxListArraySize(size_t size, std::function<void()> callback)
{
    auto tmp = ListArraySize;
    ListArraySize = size;
    callback();
    ListArraySize = tmp;
}

// object may be null
nlohmann::ordered_json DumpObject(Il2CppObject *object, Il2CppType *type, std::vector<uintptr_t> &visited,
                                  size_t maxDepth)
{
    // LOGD(("DumpObject %llX %s"), object, type->getName());

    if (type->isPointer())
    {
        return "(unhandled-pointer)";
    }

    auto custom = Handler(object, type, maxDepth);
    if (!custom.empty())
    {
        return custom;
    }

    // THE ORDER OF THIS IS IMPORTANT!
    if (std::string(type->getName()) == "System.String")
    {
        auto strObj = (Il2CppString *)object;
        if (strObj)
        {
            return strObj->to_string();
        }
        else
        {
            return "(null-string)";
        }
    }
    else if (type->isPrimitive())
    {
        if (strcmp(type->getName(), "System.Int32") == 0)
        {
            return Il2cpp::GetUnboxedValue<int32_t>(object);
        }
        else if (strcmp(type->getName(), "System.Byte") == 0)
        {
            return Il2cpp::GetUnboxedValue<uint8_t>(object);
        }
        else if (strcmp(type->getName(), "System.Char") == 0)
        {
            return Il2cpp::GetUnboxedValue<wchar_t>(object);
        }
        else if (strcmp(type->getName(), "System.UInt32") == 0)
        {
            return Il2cpp::GetUnboxedValue<uint32_t>(object);
        }
        else if (strcmp(type->getName(), "System.Int64") == 0)
        {
            return Il2cpp::GetUnboxedValue<int64_t>(object);
        }
        else if (strcmp(type->getName(), "System.UInt64") == 0)
        {
            return Il2cpp::GetUnboxedValue<uint64_t>(object);
        }
        else if (strcmp(type->getName(), "System.Single") == 0)
        {
            return Il2cpp::GetUnboxedValue<float>(object);
        }
        else if (strcmp(type->getName(), "System.Double") == 0)
        {
            return Il2cpp::GetUnboxedValue<double>(object);
        }
        else if (strcmp(type->getName(), "System.Boolean") == 0)
        {
            return Il2cpp::GetUnboxedValue<bool>(object);
        }
        else if (strcmp(type->getName(), "System.Int16") == 0)
        {
            return Il2cpp::GetUnboxedValue<int16_t>(object);
        }
        else if (strcmp(type->getName(), "System.UInt16") == 0)
        {
            return Il2cpp::GetUnboxedValue<uint16_t>(object);
        }
        else
        {
            LOGD("Unhandled primitive type: %s", type->getName());
            // Handle other primitive types here
            auto str = object->invoke_method<Il2CppString *>("ToString")->to_string();
            return str;
        }
    }
    else if (type->isEnum())
    {
        if (object)
        {
            auto str = object->invoke_method<Il2CppString *>("ToString")->to_string();
            return str;
        }
        else
        {
            return "(null-enum)";
        }
    }
    else if (type->isValueType())
    {
        if (object)
        {
            return object->dump(visited, maxDepth - 1);
        }
        else
        {
            return "(null-value-type)";
        }
    }
    else if (type->isObject() && !(type->isList() || type->isArray()))
    {
        if (object)
        {
            // addVisited(visited, object);
            return object->dump(visited, maxDepth - 1);
        }
        else
        {
            return "(null-object)";
        }
    }
    else if (type->isArray())
    {
        if (object)
        {
            // addVisited(visited, object);
            if (strstr(type->getName(), "[,]"))
            {
                return "(unhandled-multi-dimensional-array)";
            }
            auto arr = (Il2CppArray<ValueType<uintptr_t>> *)object;
            nlohmann::ordered_json array = nlohmann::ordered_json::array();
            auto arrLen = arr->length();
            for (int i = 0; i < std::min(arrLen, uint32_t(ListArraySize)); i++)
            {
                auto current = arr->invoke_method<Il2CppObject *>("System.Collections.IList.get_Item", i);
                if (current)
                {
                    auto currentType = Il2cpp::GetClassType(current->klass);
                    if (currentType->isPrimitive() || currentType->isEnum())
                    {
                        array.push_back(DumpObject(current, currentType, visited, maxDepth - 1));
                    }
                    else
                    {
                        auto custom = Handler(current, currentType, maxDepth);
                        if (!custom.empty())
                        {
                            array.push_back(custom);
                        }
                        else
                        {
                            // FIXME: "System.Int32[]": "(no-fields)"
                            array.push_back(current->dump(visited, maxDepth - 1));
                        }
                    }
                }
                else
                {
                    array.push_back("(null-array-item)");
                }
            }

            if (arrLen > ListArraySize)
            {
                array.push_back(std::to_string(arrLen - ListArraySize) + " more...");
            }
            return array;
        }
        else
        {
            return "(null-array)";
        }
    }
    else if (type->isList())
    {
        auto list = (List<uintptr_t> *)object;
        if (list)
        {
            // addVisited(visited, object);
            nlohmann::ordered_json arr = nlohmann::ordered_json::array();
            auto listLen = list->size();
            for (int i = 0; i < std::min(listLen, ListArraySize); i++)
            {
                auto current = list->invoke_method<Il2CppObject *>("System.Collections.IList.get_Item", i);
                if (current)
                {
                    auto currentType = Il2cpp::GetClassType(current->klass);
                    if (currentType->isPrimitive() || currentType->isEnum())
                    {
                        arr.push_back(DumpObject(current, currentType, visited, maxDepth - 1));
                    }
                    else
                    {

                        auto custom = Handler(current, currentType, maxDepth);
                        if (!custom.empty())
                        {
                            arr.push_back({{currentType->getName(), custom}});
                        }
                        else
                        {
                            arr.push_back({{currentType->getName(), current->dump(visited, maxDepth - 1)}});
                        }
                    }
                    // arr.push_back(DumpObject(current, currentType, maxDepth - 1));
                }
                else
                {
                    arr.push_back("(null-list-item)");
                }
            }
            if (listLen > ListArraySize)
            {
                arr.push_back(std::to_string(listLen - ListArraySize) + " more...");
            }
            return arr;
        }
        else
        {
            return "(null-list)";
        }
    }
    // return "(unhandled) (" + std ::string(to_hex(type->type)) + ")";
    // return "(unhandled) (" + std ::string(type->getName()) + ")";
    return "(unhandled)";
}

nlohmann::ordered_json Il2CppObject::dump(std::vector<uintptr_t> &visited, int maxDepth, bool direct)
{
    if (NoCircularReference)
    {
        if (isVisited(visited, this))
        {
            return "(circular-reference (" + toHex((uintptr_t)this) + "))";
        }
        else
        {
            visited.push_back((uintptr_t)this);
        }
    }

    if (maxDepth == 0)
        return "(" + toHex((uintptr_t)this) + ")";

    auto thisType = Il2cpp::GetClassType(this->klass);

    if (direct || (thisType->isArray() || thisType->isList() || thisType->isEnum() ||
                   std::string(thisType->getName()) == "System.String"))
        return DumpObject(this, thisType, visited, maxDepth);

    // if (thisType->isPrimitive())
    // {
    //     auto str = this->invoke_method<Il2CppString *>("ToString")->to_string();
    //     return str;
    // }
    // else if (thisType->isValueType())
    // {
    //     // auto str = this->invoke_method<Il2CppString *>("ToString")->to_string();
    //     // return str;
    //     return "(value-type)";
    // }
    // else if (std::string(thisType->getName()) == "System.String")
    // {
    //     auto str = ((Il2CppString *)this)->to_string();
    //     return str;
    // }

    auto fields = this->klass->getFields(true);
    auto props = IncludeProperties ? this->klass->getProperties(false) : std::vector<PropertyInfo *>{};
    if (fields.empty() && props.empty())
        return "(no-fields)";

    nlohmann::ordered_json j;
    for (auto field : fields)
    {

        auto fieldType = field->getType();
        auto fieldName = field->getName();

        if (Il2cpp::GetTypeIsStatic(fieldType) || Il2cpp::GetFieldFlags(field) & FIELD_ATTRIBUTE_STATIC)
        {
            continue;
        }

        auto jsonKey = Util::extractClassNameFromTypename(fieldType->getName()) + " " + fieldName;
        auto fieldObject = Il2cpp::GetFieldValueObject(this, field);
        j[jsonKey] = DumpObject(fieldObject, fieldType, visited, maxDepth);
    }
    if (IncludeProperties && !props.empty())
    {
        for (auto prop : props)
        {
            auto *getMethod = Il2cpp::GetPropertyGetMethod(prop);
            const char *propName = Il2cpp::GetPropertyName(prop);
            if (!getMethod || !propName || Il2cpp::GetIsMethodStatic(getMethod) ||
                Il2cpp::GetMethodParamCount(getMethod) != 0)
                continue;
            auto *retType = Il2cpp::GetMethodReturnType(getMethod);
            if (!retType || !retType->getName()) continue;
            auto jsonKey = "[Prop] " + Util::extractClassNameFromTypename(retType->getName()) + " " + propName;
            Il2CppException *exc = nullptr;
            void *targetPtr = thisType->isValueType() ? Il2cpp::GetUnboxedValue(this) : this;
            auto *valObj = Il2cpp::RuntimeInvokeConvertArgs(getMethod, targetPtr, nullptr, 0, &exc);
            if (exc)
            {
                j[jsonKey] = "(exception)";
                continue;
            }
            j[jsonKey] = DumpObject(valObj, retType, visited, maxDepth);
        }
    }
    if (j.empty()) return "(no-fields)";
    return j;
}

// bool isValidPtr(void *ptr)
// {
//     if constexpr (sizeof(uintptr_t) == 4)
//     {
//         return true;
//     }
//     else
//     {
//         return ((uint32_t)(uintptr_t)ptr) > 0x10000 &&
//                (uint32_t)((uintptr_t)ptr >> (4 * sizeof(uintptr_t))) != 0xFFFFFFFF;
//     }
// }

// TODO: create another function that will returns the object given a paths
std::pair<Il2CppObject *, nlohmann::ordered_json> Il2CppObject::dump(const std::vector<std::string> &paths, bool noDump)
{
    Il2CppObject *object = this;
    for (size_t i = 0; i < paths.size() && object != nullptr; ++i)
    {
        object = object->resolveChild(paths[i]);
    }
    if (!object)
    {
        return {nullptr, nlohmann::ordered_json()};
    }
    std::vector<uintptr_t> visited;
    ListArraySize = 100;
    NoCircularReference = false;
    nlohmann::ordered_json result;
    if (!noDump)
    {
        result = object->dump(visited, 2);
    }
    NoCircularReference = true;
    ListArraySize = 5;
    return {object, result};
}

namespace {
bool IsStaticField(FieldInfo *field)
{
    if (!field) return true;
    auto *ft = field->getType();
    return (ft && Il2cpp::GetTypeIsStatic(ft)) ||
           ((Il2cpp::GetFieldFlags(field) & FIELD_ATTRIBUTE_STATIC) != 0);
}

std::string ExtractInspectorMemberName(const std::string &path)
{
    std::string body = (path.rfind("[Prop] ", 0) == 0) ? path.substr(7) : path;
    size_t sp = body.rfind(' ');
    return (sp != std::string::npos) ? body.substr(sp + 1) : body;
}

FieldInfo *FindInstanceFieldByKey(Il2CppClass *klass, const std::string &path)
{
    if (!klass) return nullptr;
    auto fields = klass->getFields(true);
    // Pass 1: exact "ShortType fieldName" match, derived-most first (matches dumpShallow overwrite order).
    for (auto it = fields.rbegin(); it != fields.rend(); ++it)
    {
        auto *f = *it;
        if (!f || IsStaticField(f)) continue;
        auto *ft = f->getType();
        const char *fn = f->getName();
        if (!ft || !fn) continue;
        auto fullKey = Util::extractClassNameFromTypename(ft->getName()) + " " + fn;
        if (fullKey == path) return f;
    }
    // Pass 2: exact instance field name match (using rfind(' ') so generic types with ", " work).
    const std::string memberName = ExtractInspectorMemberName(path);
    for (auto it = fields.rbegin(); it != fields.rend(); ++it)
    {
        auto *f = *it;
        if (!f || IsStaticField(f)) continue;
        const char *fn = f->getName();
        if (fn && memberName == fn) return f;
    }
    // Pass 3: runtime lookup fallback (still rejecting static fields).
    if (auto *f = klass->getField(memberName.c_str()); f && !IsStaticField(f))
        return f;
    return nullptr;
}

FieldInfo *FindInstanceFieldByName(Il2CppClass *klass, const char *name)
{
    if (!klass || !name || !*name) return nullptr;
    auto fields = klass->getFields(true);
    for (auto it = fields.rbegin(); it != fields.rend(); ++it)
    {
        auto *f = *it;
        if (!f || IsStaticField(f)) continue;
        const char *fn = f->getName();
        if (fn && std::strcmp(fn, name) == 0) return f;
    }
    if (auto *f = klass->getField(name); f && !IsStaticField(f))
        return f;
    return nullptr;
}

Il2CppObject *InvokeIndexGetter(Il2CppObject *obj, Il2CppClass *klass, const char *methodName, int index)
{
    if (!obj || !klass || !methodName) return nullptr;
    MethodInfo *m = klass->getMethod(methodName, 1);
    if (!m) return nullptr;
    int32_t idx = index;
    void *params[] = {&idx};
    Il2CppException *exc = nullptr;
    Il2CppObject *res = Il2cpp::RuntimeInvoke(m, obj, params, &exc);
    return exc ? nullptr : res;
}

Il2CppObject *ReadArrayElementObject(Il2CppObject *arrObj, int index)
{
    if (!arrObj || index < 0) return nullptr;
    auto *arrKlass = Il2cpp::GetObjectClass(arrObj);
    if (!arrKlass) return nullptr;
    auto *arr = reinterpret_cast<Il2CppArray<Il2CppObject *> *>(arrObj);
    uint32_t arrLen = arr->length();
    if (static_cast<uint32_t>(index) >= arrLen) return nullptr;

    const int rank = il2cpp_class_get_rank ? il2cpp_class_get_rank(arrKlass) : 1;
    if (rank <= 1 && il2cpp_class_get_element_class)
    {
        if (auto *elemKlass = il2cpp_class_get_element_class(arrKlass))
        {
            const bool isVal = Il2cpp::GetClassIsValueType(elemKlass);
            const int stride = isVal
                ? (il2cpp_array_element_size ? il2cpp_array_element_size(arrKlass) : 0)
                : static_cast<int>(sizeof(void *));
            if (stride > 0)
            {
                auto *data = reinterpret_cast<uint8_t *>(arr->data);
                if (isVal)
                    return Il2cpp::GetBoxedValue(elemKlass, data + static_cast<size_t>(index) * stride);
                Il2CppObject *elemObj = nullptr;
                std::memcpy(&elemObj, data + static_cast<size_t>(index) * stride, sizeof(elemObj));
                return elemObj;
            }
        }
    }
    if (auto *res = InvokeIndexGetter(arrObj, arrKlass, "System.Collections.IList.get_Item", index))
        return res;
    return InvokeIndexGetter(arrObj, arrKlass, "GetValue", index);
}

int ReadListCount(Il2CppObject *listObj)
{
    if (!listObj) return 0;
    auto *listKlass = Il2cpp::GetObjectClass(listObj);
    if (!listKlass) return 0;
    if (auto *sizeField = FindInstanceFieldByName(listKlass, "_size"))
    {
        int32_t sz = 0;
        Il2cpp::GetFieldValue(listObj, sizeField, &sz);
        return sz > 0 ? sz : 0;
    }
    if (auto *m = listKlass->getMethod("get_Count", 0))
    {
        Il2CppException *exc = nullptr;
        auto *boxed = Il2cpp::RuntimeInvoke(m, listObj, nullptr, &exc);
        if (!exc && boxed)
        {
            int32_t sz = Il2cpp::GetUnboxedValue<int32_t>(boxed);
            return sz > 0 ? sz : 0;
        }
    }
    return 0;
}

Il2CppObject *ReadListElementObject(Il2CppObject *listObj, int index)
{
    if (!listObj || index < 0) return nullptr;
    auto *listKlass = Il2cpp::GetObjectClass(listObj);
    if (!listKlass) return nullptr;
    const int count = ReadListCount(listObj);
    if (index >= count) return nullptr;

    if (auto *itemsField = FindInstanceFieldByName(listKlass, "_items"))
    {
        if (auto *itemsArr = Il2cpp::GetFieldValueObject(listObj, itemsField))
            return ReadArrayElementObject(itemsArr, index);
    }
    if (auto *res = InvokeIndexGetter(listObj, listKlass, "get_Item", index))
        return res;
    return InvokeIndexGetter(listObj, listKlass, "System.Collections.IList.get_Item", index);
}

nlohmann::ordered_json DumpShallowValue(Il2CppObject *object, Il2CppType *type)
{
    if (!type) return "(unhandled)";
    if (type->isPointer()) return "(unhandled-pointer)";
    const char *tname = type->getName();
    if (tname && std::strcmp(tname, "System.String") == 0)
    {
        return object ? static_cast<Il2CppString *>(object)->to_string() : std::string("(null-string)");
    }
    if (type->isPrimitive())
    {
        if (!object) return "(null-primitive)";
        std::vector<uintptr_t> v;
        return DumpObject(object, type, v, 1);
    }
    if (type->isEnum())
    {
        if (!object) return "(null-enum)";
        auto *str = object->invoke_method<Il2CppString *>("ToString");
        return str ? str->to_string() : std::string("<enum>");
    }
    if (type->isArray())
    {
        if (!object) return "(null-array)";
        if (tname && std::strstr(tname, "[,]")) return "(unhandled-multi-dimensional-array)";
        auto *arr = reinterpret_cast<_Il2CppArray *>(object);
        uint32_t len = arr->length();
        if (len == 0) return nlohmann::ordered_json::array();
        return nlohmann::ordered_json{{"__array", true}, {"__count", len}};
    }
    if (type->isList())
    {
        if (!object) return "(null-list)";
        int len = ReadListCount(object);
        if (len <= 0) return nlohmann::ordered_json::array();
        return nlohmann::ordered_json{{"__list", true}, {"__count", len}};
    }
    if (type->isValueType() || type->isObject())
    {
        if (!object) return type->isValueType() ? "(null-value-type)" : "(null-object)";
        Il2CppClass *ck = Il2cpp::GetObjectClass(object);
        const char *cn = ck ? ck->getName() : "Object";
        return nlohmann::ordered_json{{"__ref", cn ? cn : "Object"}, {"__addr", toHex(reinterpret_cast<uintptr_t>(object))}};
    }
    return "(unhandled)";
}
} // namespace

// Primitive reads avoid allocating a managed box for every inspector cell.
static nlohmann::ordered_json DumpShallowField(Il2CppObject *object, FieldInfo *field, Il2CppType *type)
{
    if (!type->byref) switch (type->type) {
    case IL2CPP_TYPE_BOOLEAN: { bool v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_I1: { int8_t v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_U1: { uint8_t v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_I2: { int16_t v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_U2:
    case IL2CPP_TYPE_CHAR: { uint16_t v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_I4: { int32_t v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_U4: { uint32_t v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_I8: { int64_t v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_U8: { uint64_t v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_R4: { float v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    case IL2CPP_TYPE_R8: { double v{}; Il2cpp::GetFieldValue(object, field, &v); return v; }
    default: break;
    }
    return DumpShallowValue(Il2cpp::GetFieldValueObject(object, field), type);
}
nlohmann::ordered_json Il2CppObject::dumpShallow()
{
    auto *thisKlass = Il2cpp::GetObjectClass(this);
    if (!thisKlass) return nlohmann::ordered_json();
    auto *thisType = Il2cpp::GetClassType(thisKlass);
    if (!thisType) return nlohmann::ordered_json();

    const int maxElems = std::max(1, Il2cpp::GetArrayMaxLength());
    if (thisType->isArray())
    {
        const char *tn = thisType->getName();
        if (tn && std::strstr(tn, "[,]")) return "(unhandled-multi-dimensional-array)";
        auto *arr = reinterpret_cast<_Il2CppArray *>(this);
        uint32_t arrLen = arr->length();
        nlohmann::ordered_json out = nlohmann::ordered_json::array();
        uint32_t take = std::min<uint32_t>(arrLen, static_cast<uint32_t>(maxElems));
        for (uint32_t i = 0; i < take; ++i)
        {
            auto *current = ReadArrayElementObject(this, static_cast<int>(i));
            if (!current) { out.push_back("(null-array-item)"); continue; }
            auto *ck = Il2cpp::GetObjectClass(current);
            auto *ct = ck ? Il2cpp::GetClassType(ck) : nullptr;
            out.push_back(DumpShallowValue(current, ct));
        }
        if (arrLen > take) out.push_back(std::to_string(arrLen - take) + " more...");
        return out;
    }
    if (thisType->isList())
    {
        int listLen = ReadListCount(this);
        nlohmann::ordered_json out = nlohmann::ordered_json::array();
        int take = std::min<int>(listLen, maxElems);
        for (int i = 0; i < take; ++i)
        {
            auto *current = ReadListElementObject(this, i);
            if (!current) { out.push_back("(null-list-item)"); continue; }
            auto *ck = Il2cpp::GetObjectClass(current);
            auto *ct = ck ? Il2cpp::GetClassType(ck) : nullptr;
            out.push_back(DumpShallowValue(current, ct));
        }
        if (listLen > take) out.push_back(std::to_string(listLen - take) + " more...");
        return out;
    }
    if (thisType->isEnum() || (thisType->getName() && std::strcmp(thisType->getName(), "System.String") == 0))
    {
        std::vector<uintptr_t> v;
        return DumpObject(this, thisType, v, 1);
    }

    auto fields = thisKlass->getFields(true);
    auto props = IncludeProperties ? thisKlass->getProperties(false) : std::vector<PropertyInfo *>{};
    if (fields.empty() && props.empty()) return "(no-fields)";

    nlohmann::ordered_json j = nlohmann::ordered_json::object();
    auto &members = j.get_ref<nlohmann::ordered_json::object_t &>();
    members.reserve(fields.size() + props.size());
    std::unordered_map<std::string, size_t> positions;
    positions.reserve(fields.size() + props.size());
    auto append = [&](std::string key, nlohmann::ordered_json value) {
        auto inserted = positions.emplace(key, members.size());
        if (inserted.second) members.emplace_back(std::move(key), std::move(value));
        else (members.begin() + inserted.first->second)->second = std::move(value);
    };
    for (auto *field : fields)
    {
        auto *fieldType = field->getType();
        auto *fieldName = field->getName();
        if (!fieldType || !fieldName) continue;
        if (Il2cpp::GetTypeIsStatic(fieldType) || (Il2cpp::GetFieldFlags(field) & FIELD_ATTRIBUTE_STATIC)) continue;
        auto jsonKey = Util::extractClassNameFromTypename(fieldType->getName()) + " " + fieldName;
        append(std::move(jsonKey), DumpShallowField(this, field, fieldType));
    }
    if (IncludeProperties && !props.empty())
    {
        for (auto *prop : props)
        {
            auto *getMethod = Il2cpp::GetPropertyGetMethod(prop);
            const char *propName = Il2cpp::GetPropertyName(prop);
            if (!getMethod || !propName || Il2cpp::GetIsMethodStatic(getMethod) ||
                Il2cpp::GetMethodParamCount(getMethod) != 0)
                continue;
            auto *retType = Il2cpp::GetMethodReturnType(getMethod);
            if (!retType || !retType->getName()) continue;
            auto jsonKey = "[Prop] " + Util::extractClassNameFromTypename(retType->getName()) + " " + propName;
            Il2CppException *exc = nullptr;
            void *targetPtr = thisType->isValueType() ? Il2cpp::GetUnboxedValue(this) : this;
            auto *valObj = Il2cpp::RuntimeInvokeConvertArgs(getMethod, targetPtr, nullptr, 0, &exc);
            if (exc) { append(std::move(jsonKey), "(exception)"); continue; }
            append(std::move(jsonKey), DumpShallowValue(valObj, retType));
        }
    }
    if (j.empty()) return "(no-fields)";
    return j;
}

Il2CppObject *Il2CppObject::resolveChild(const std::string &path)
{
    auto *objKlass = Il2cpp::GetObjectClass(this);
    if (!objKlass) return nullptr;
    auto *type = Il2cpp::GetClassType(objKlass);
    if (!type) return nullptr;
    if (type->isArray() || type->isList())
    {
        try {
            int index = std::stoi(path);
            if (index < 0) return nullptr;
            if (type->isArray())
                return ReadArrayElementObject(this, index);
            return ReadListElementObject(this, index);
        } catch (...) {
            return nullptr;
        }
    }
    if (path.rfind("[Prop] ", 0) == 0)
    {
        std::string propName = ExtractInspectorMemberName(path);
        for (auto *cls = objKlass; cls; cls = Il2cpp::GetClassParent(cls))
        {
            void *iter = nullptr;
            while (auto *p = Il2cpp::GetClassProperties(cls, &iter))
            {
                const char *pn = Il2cpp::GetPropertyName(p);
                if (pn && propName == pn)
                {
                    auto *gm = Il2cpp::GetPropertyGetMethod(p);
                    if (!gm || Il2cpp::GetIsMethodStatic(gm) || Il2cpp::GetMethodParamCount(gm) != 0)
                        return nullptr;
                    Il2CppException *exc = nullptr;
                    void *target = type->isValueType() ? Il2cpp::GetUnboxedValue(this) : this;
                    auto *res = Il2cpp::RuntimeInvokeConvertArgs(gm, target, nullptr, 0, &exc);
                    return exc ? nullptr : res;
                }
            }
        }
        return nullptr;
    }
    auto *f = FindInstanceFieldByKey(objKlass, path);
    return f ? Il2cpp::GetFieldValueObject(this, f) : nullptr;
}

const char *Il2CppClass::getName()
{
    return Il2cpp::GetClassName(this);
}

std::string Il2CppClass::getFullName()
{
    auto typeName = Il2cpp::GetClassType(this)->getName();
    // im sure i've encounter a case where `typeName` is nullptr
    if (typeName && strlen(typeName) > 0)
    {
        return typeName;
    }
    else
    {
        std::string name = this->getName();
        std::string_view namespaze = getNamespace();
        if (!namespaze.empty())
        {
            name.insert(0, ".");
            name.insert(0, namespaze);
        }
        return name;
    }
}

Il2CppImage *Il2CppAssembly::getImage()
{
    return Il2cpp::GetImage(this);
}

Il2CppClass *Il2CppImage::getClass(const char *name)
{
    return Il2cpp::GetClass(this, name);
}

std::vector<Il2CppClass *> Il2CppImage::getClasses(const char *filter)
{
    return Il2cpp::GetClasses(this, filter);
}

const char *Il2CppImage::getName()
{
    return Il2cpp::GetImageName(this);
}

MethodInfo *Il2CppClass::getMethod(const char *name, size_t argsCount)
{
    return Il2cpp::GetClassMethod(this, name, argsCount);
}

MethodInfo *Il2CppClass::getMethod(const char *name, std::vector<std::string> args)
{

    for (auto m : this->getMethods())
    {
        int matched = 0;
        const char *methodName = m->getName();
        if (strcmp(methodName, name) == 0)
        {
            for (int i = 0; i < args.size(); i++)
            {
                Il2CppType *arg = Il2cpp::GetMethodParam(m, i);
                if (arg)
                {
                    auto typeName = arg->getName();
                    if (strcmp(typeName, args[i].c_str()) == 0)
                    {
                        matched++;
                    }
                    else
                    {
                        LOGD("Argument at index %d didn't matched requested "
                             "argument!\n\tRequested: %s\n\tActual: "
                             "%s\nnSkipping function...",
                             i, args[i].c_str(), typeName);
                        matched = 0;
                        break;
                    }
                }
            }
        }
        if (matched == args.size())
        {
            LOGD("%s - [%s] %s::%s: %p", getImage()->getName(), getNamespace(), getName(), name, m);
            return m;
        }
    }
    return nullptr;
}

std::vector<MethodInfo *> Il2CppClass::getMethods(const char *filter, bool includeParents)
{
    std::vector<MethodInfo *> methods{};

    std::vector<Il2CppClass *> classes{};

    classes.push_back(this);

    if (includeParents)
    {
        auto parent = Il2cpp::GetClassParent(this);
        while (parent)
        {
            classes.push_back(parent);
            parent = Il2cpp::GetClassParent(parent);
        }
    }

    std::reverse(classes.begin(), classes.end());

    for (auto klass : classes)
    {
        void *iter = nullptr;
        while (auto method = Il2cpp::GetClassMethods(klass, &iter))
        {
            if (filter != nullptr && strstr(method->getName(), filter) == nullptr)
            {
                continue;
            }
            methods.push_back(method);
        }
    }
    return methods;
}

const char *MethodInfo::getName()
{
    return Il2cpp::GetMethodName(this);
}

Il2CppType *MethodInfo::getReturnType()
{
    return Il2cpp::GetMethodReturnType(this);
}

std::unordered_map<uintptr_t, intptr_t> alreadyHooked{};

bool MethodInfo::_isAlreadyHooked(uintptr_t ptr)
{
    if (alreadyHooked.find(ptr) != alreadyHooked.end())
    {
        return true;
    }
    return false;
}

void MethodInfo::_addToHookedMap(uintptr_t ptr, uintptr_t oPtr)
{
    alreadyHooked[ptr] = oPtr;
}

std::vector<std::pair<const char *, Il2CppType *>> MethodInfo::getParamsInfo()
{
    auto count = Il2cpp::GetMethodParamCount(this);
    std::vector<std::pair<const char *, Il2CppType *>> params{};
    for (int i = 0; i < count; i++)
    {
        params.emplace_back(Il2cpp::GetMethodParamName(this, i), Il2cpp::GetMethodParam(this, i));
    }
    return params;
}

MethodInfo *MethodInfo::inflate(std::initializer_list<Il2CppClass *> types)
{
    if (types.size() != Il2cpp::GetMethodGenericCount(this))
    {
        LOGE("Types generic count doesn't match");
        return nullptr;
    }
    static auto corlib = Il2cpp::GetCorlib();
    static auto systemType = corlib->getClass("System.Type");
    auto array = Il2cpp::ArrayNewGeneric<Il2CppObject *>(systemType, types.size());
    int i = 0;
    for (auto type : types)
    {
        auto typeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(type));
        array->data[i] = typeObj;
        i++;
    }
    auto methodObj = this->getObject();
    auto result = methodObj->invoke_method<Il2CppReflectionMethod *>("MakeGenericMethod", array);
    return Il2cpp::GetMethodFromReflection(result);
}

Il2CppClass *Il2CppClass::inflate(std::initializer_list<Il2CppClass *> types)
{
    // TODO: check generic count
    // if (types.size() != Il2cpp::GetMethodGenericCount(this))
    // {
    //     LOGE("Types generic count doesn't match");
    //     return nullptr;
    // }
    static auto corlib = Il2cpp::GetCorlib();
    static auto systemType = corlib->getClass("System.Type");
    auto array = Il2cpp::ArrayNewGeneric<Il2CppObject *>(systemType, types.size());
    int i = 0;
    for (auto type : types)
    {
        auto typeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(type));
        array->data[i] = typeObj;
        i++;
    }
    // auto methodObj = this->getObject();
    auto obj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(this));
    auto result = obj->invoke_method<Il2CppReflectionType *>("MakeGenericType", array);
    return Il2cpp::GetClassFromSystemType(result);
}

Il2CppObject *MethodInfo::getObject()
{
    return (Il2CppObject *)Il2cpp::GetMethodObject(this);
}

uintptr_t MethodInfo::_getHookedMap(uintptr_t ptr)
{
    auto it = alreadyHooked.find(ptr);
    if (it != alreadyHooked.end())
    {
        return it->second;
    }
    return ptr;
}

uintptr_t Il2CppObject::_getFieldOffset(const char *name)
{
    return Il2cpp::GetFieldOffset(this->klass->getField(name));
}

FieldInfo *Il2CppClass::getField(const char *fieldName)
{
    return Il2cpp::GetClassField(this, fieldName);
}

size_t Il2CppClass::getSize()
{
    return Il2cpp::GetClassSize(this);
}

Il2CppImage *Il2CppClass::getImage()
{
    return Il2cpp::GetClassImage(this);
}

const char *Il2CppClass::getNamespace()
{
    return Il2cpp::GetClassNamespace(this);
}

std::vector<FieldInfo *> Il2CppClass::getFields(bool includeParents)
{
    std::vector<FieldInfo *> fields{};

    std::vector<Il2CppClass *> classes{};

    classes.push_back(this);

    if (includeParents)
    {
        auto parent = Il2cpp::GetClassParent(this);
        while (parent)
        {
            classes.push_back(parent);
            parent = Il2cpp::GetClassParent(parent);
        }
    }

    std::reverse(classes.begin(), classes.end());

    for (auto klass : classes)
    {
        void *iter = nullptr;
        while (auto field = Il2cpp::GetClassFields(klass, &iter))
        {
            fields.push_back(field);
        }
    }

    // void *iter = nullptr;
    // while (auto field = Il2cpp::GetClassFields(this, &iter))
    // {
    //     fields.push_back(field);
    // }
    return fields;
}

std::vector<PropertyInfo *> Il2CppClass::getProperties(bool includeParents)
{
    std::vector<PropertyInfo *> props{};
    std::vector<Il2CppClass *> classes{this};
    if (includeParents)
    {
        auto parent = Il2cpp::GetClassParent(this);
        while (parent)
        {
            classes.push_back(parent);
            parent = Il2cpp::GetClassParent(parent);
        }
    }
    std::reverse(classes.begin(), classes.end());
    for (auto klass : classes)
    {
        void *iter = nullptr;
        while (auto prop = Il2cpp::GetClassProperties(klass, &iter))
        {
            props.push_back(prop);
        }
    }
    return props;
}

MethodInfo *Il2CppClass::findMethod(const char *name, size_t idx)
{
    std::vector<MethodInfo *> found{};
    for (auto m : this->getMethods())
    {
        const char *methodName = m->getName();
        if (strstr(name, methodName) != nullptr)
        {
            found.push_back(m);
        }
    }

    if (idx >= found.size())
    {
        return found.back();
    }

    return found.at(idx);
}

bool Il2CppClass::isGeneric()
{
    return Il2cpp::GetClassIsGeneric(this);
}

Il2CppType *FieldInfo::getType()
{
    return Il2cpp::GetFieldType(this);
}

uintptr_t FieldInfo::getOffset()
{
    return Il2cpp::GetFieldOffset(this);
}

const char *FieldInfo::getName()
{
    return Il2cpp::GetFieldName(this);
}

bool Il2CppType::isPointer()
{
    return Il2cpp::GetTypeIsPointer(this);
}

bool Il2CppType::isPrimitive()
{
    static std::vector<const char *> CSPrimitive = {
        "System.Boolean", "System.Char",   "System.SByte", "System.Byte",   "System.Int16",  "System.UInt16",
        "System.Int32",   "System.UInt32", "System.Int64", "System.UInt64", "System.Single", "System.Double"};
    return std::find_if(CSPrimitive.begin(), CSPrimitive.end(),
                        [this](const char *primitiveName)
                        { return strcmp(this->getName(), primitiveName) == 0; }) != CSPrimitive.end();
}

bool Il2CppType::isValueType()
{
    auto klass = this->getClass();
    return klass && Il2cpp::GetClassIsValueType(klass);
}

bool Il2CppType::isEnum()
{
    auto klass = this->getClass();
    return klass && Il2cpp::GetClassIsEnum(klass);
}

bool Il2CppType::isList()
{
    std::string name = this->getName();
    const std::string prefix = "System.Collections.Generic.List";

    return name.size() >= prefix.size() && name.compare(0, prefix.size(), prefix) == 0;
}

bool Il2CppType::isArray()
{
    switch (this->type)
    {
        case IL2CPP_TYPE_SZARRAY:
        case IL2CPP_TYPE_ARRAY:
            return true;
        default:
            return false;
    }
}

bool Il2CppType::isObject()
{
    switch (this->type)
    {
        case IL2CPP_TYPE_STRING:
        case IL2CPP_TYPE_SZARRAY:
        case IL2CPP_TYPE_CLASS:
        case IL2CPP_TYPE_OBJECT:
        case IL2CPP_TYPE_ARRAY:
        case IL2CPP_TYPE_GENERICINST:
            return true;
        default:
            return false;
    }
}

const char *Il2CppType::getName()
{
    return Il2cpp::GetTypeName(this);
}

Il2CppClass *Il2CppType::getClass()
{
    return Il2cpp::GetClassFromType(this);
}

extern int32_t (*il2cpp_string_length)(Il2CppString *);

std::string Il2CppString::to_string()
{
    auto *chars = reinterpret_cast<const uint16_t *>(Il2cpp::GetChars(this));
    if (!chars)
        return "";
    int32_t maxLen = il2cpp_string_length ? il2cpp_string_length(this) : 65536;
    if (maxLen <= 0 || maxLen > 65536)
        maxLen = 0;

    std::string out;
    out.reserve(static_cast<size_t>(maxLen));
    for (int32_t i = 0; i < maxLen; ++i)
    {
        uint32_t cp = chars[i];
        if (cp == 0 && !il2cpp_string_length)
            break;
        if (cp >= 0xD800 && cp <= 0xDBFF && (i + 1) < maxLen)
        {
            uint32_t low = chars[i + 1];
            if (low >= 0xDC00 && low <= 0xDFFF)
            {
                cp = 0x10000 + (((cp - 0xD800) << 10) | (low - 0xDC00));
                ++i;
            }
            else
            {
                cp = 0xFFFD;
            }
        }
        else if (cp >= 0xD800 && cp <= 0xDFFF)
        {
            cp = 0xFFFD;
        }
        if (cp < 0x80)
        {
            out.push_back(static_cast<char>(cp));
        }
        else if (cp < 0x800)
        {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else if (cp < 0x10000)
        {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
        else
        {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

uint32_t _Il2CppArray::length()
{
    return Il2cpp::GetArrayLength(this);
}
Il2CppObject *Il2CppClass::New()
{
    return Il2cpp::NewObject(this);
}

Il2CppClass *MethodInfo::getClass()
{
    return Il2cpp::GetMethodClass(this);
}

extern uint64_t il2cpp_base;
uintptr_t MethodInfo::getAbsAddress()
{
    return (uintptr_t)methodPointer - il2cpp_base;
}
