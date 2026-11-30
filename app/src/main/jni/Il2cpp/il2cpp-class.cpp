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
#include "sstream"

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
    if (!type)
        return nlohmann::ordered_json{};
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
    // AUDIT: type was dereferenced unchecked (getName()/isPointer()...).
    // A field whose type resolution failed, or a null object walked from a
    // half-initialised class, crashed here. Null type/object now degrade
    // to a placeholder string instead of SIGSEGV.
    if (!type)
    {
        return "(null-type)";
    }
    // LOGD(("DumpObject %llX %s"), object, type->getName());

    const char *typeName = type->getName();
    if (!typeName)
    {
        return "(null-type-name)";
    }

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
    if (std::string(typeName) == "System.String")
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
        if (strcmp(typeName, "System.Int32") == 0)
        {
            return Il2cpp::GetUnboxedValue<int32_t>(object);
        }
        else if (strcmp(typeName, "System.Byte") == 0)
        {
            return Il2cpp::GetUnboxedValue<uint8_t>(object);
        }
        else if (strcmp(typeName, "System.Char") == 0)
        {
            return Il2cpp::GetUnboxedValue<wchar_t>(object);
        }
        else if (strcmp(typeName, "System.UInt32") == 0)
        {
            return Il2cpp::GetUnboxedValue<uint32_t>(object);
        }
        else if (strcmp(typeName, "System.Int64") == 0)
        {
            return Il2cpp::GetUnboxedValue<int64_t>(object);
        }
        else if (strcmp(typeName, "System.UInt64") == 0)
        {
            return Il2cpp::GetUnboxedValue<uint64_t>(object);
        }
        else if (strcmp(typeName, "System.Single") == 0)
        {
            return Il2cpp::GetUnboxedValue<float>(object);
        }
        else if (strcmp(typeName, "System.Double") == 0)
        {
            return Il2cpp::GetUnboxedValue<double>(object);
        }
        else if (strcmp(typeName, "System.Boolean") == 0)
        {
            return Il2cpp::GetUnboxedValue<bool>(object);
        }
        else if (strcmp(typeName, "System.Int16") == 0)
        {
            return Il2cpp::GetUnboxedValue<int16_t>(object);
        }
        else if (strcmp(typeName, "System.UInt16") == 0)
        {
            return Il2cpp::GetUnboxedValue<uint16_t>(object);
        }
        else
        {
            LOGD("Unhandled primitive type: %s", typeName);
            // Handle other primitive types here
            if (!object)
                return "(null-primitive)";
            auto toStringResult = object->invoke_method<Il2CppString *>("ToString");
            if (!toStringResult)
                return "(null-tostring)";
            auto str = toStringResult->to_string();
            return str;
        }
    }
    else if (type->isEnum())
    {
        if (object)
        {
            auto toStringResult = object->invoke_method<Il2CppString *>("ToString");
            if (!toStringResult)
                return "(null-tostring)";
            auto str = toStringResult->to_string();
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
            if (strstr(typeName, "[,]"))
            {
                return "(unhandled-multi-dimensional-array)";
            }
            auto arr = (Il2CppArray<ValueType<uintptr_t>> *)object;
            nlohmann::ordered_json array = nlohmann::ordered_json::array();
            auto arrLen = arr->length();
            for (int i = 0; i < std::min(arrLen, uint32_t(ListArraySize)); i++)
            {
                auto current = arr->invoke_method<Il2CppObject *>("System.Collections.IList.get_Item", i);
                if (current && current->klass)
                {
                    auto currentType = Il2cpp::GetClassType(current->klass);
                    if (currentType && (currentType->isPrimitive() || currentType->isEnum()))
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
                if (current && current->klass)
                {
                    auto currentType = Il2cpp::GetClassType(current->klass);
                    if (currentType && (currentType->isPrimitive() || currentType->isEnum()))
                    {
                        arr.push_back(DumpObject(current, currentType, visited, maxDepth - 1));
                    }
                    else
                    {

                        auto custom = Handler(current, currentType, maxDepth);
                        const char *typeNameForKey =
                            (currentType && currentType->getName()) ? currentType->getName() : "(null-type)";
                        if (!custom.empty())
                        {
                            arr.push_back({{typeNameForKey, custom}});
                        }
                        else
                        {
                            arr.push_back({{typeNameForKey, current->dump(visited, maxDepth - 1)}});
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
    if (!this || !klass)
        return "(null-object)";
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
    if (!thisType)
        return "(null-type)";

    if (direct || (thisType->isArray() || thisType->isList() || thisType->isEnum() ||
                   (thisType->getName() && std::string(thisType->getName()) == "System.String")))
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
    if (fields.size() == 0)
        return "(no-fields)";

    nlohmann::ordered_json j;
    for (auto field : fields)
    {
        if (!field)
            continue;
        auto fieldType = field->getType();
        auto fieldName = field->getName();
        if (!fieldType || !fieldName)
            continue;

        if (Il2cpp::GetTypeIsStatic(fieldType) || Il2cpp::GetFieldFlags(field) & FIELD_ATTRIBUTE_STATIC)
        {
            continue;
        }

        const char *fieldTypeName = fieldType->getName();
        auto jsonKey = Util::extractClassNameFromTypename(fieldTypeName ? fieldTypeName : "(null-type)") + " " + fieldName;
        auto fieldObject = Il2cpp::GetFieldValueObject(this, field);
        j[jsonKey] = DumpObject(fieldObject, fieldType, visited, maxDepth);
    }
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
    if (!paths.empty())
    {
        for (int i = 0; i < paths.size() && object != nullptr; i++)
        {
            const std::string &path = paths[i];
            std::istringstream iss(path);
            std::string _, val;
            iss >> _ >> val;
            auto objKlass = Il2cpp::GetObjectClass(object);
            if (!objKlass)
            {
                object = nullptr;
                break;
            }
            // LOGPTR(objKlass);
            // LOGPTR(klass);
            // LOGD("%s | %s %s", objKlass->getFullName().c_str(), _.c_str(), val.c_str());
            auto type = Il2cpp::GetClassType(objKlass);
            if (!type)
            {
                object = nullptr;
                break;
            }
            if (type->isArray())
            {
                auto arr = (Il2CppArray<Il2CppObject *> *)object;
                // AUDIT: std::stoi threw std::invalid_argument on a
                // non-numeric path segment (uncaught -> std::terminate ->
                // crash). Validate first; a bad segment ends the walk.
                int index = 0;
                try
                {
                    index = std::stoi(path);
                }
                catch (...)
                {
                    object = nullptr;
                    break;
                }
                if (index < 0 || (uint32_t)index >= arr->length())
                {
                    object = nullptr;
                    break;
                }
                object = arr->invoke_method<Il2CppObject *>("System.Collections.IList.get_Item", index);
            }
            else if (type->isList())
            {
                auto list = (List<Il2CppObject *> *)object;
                int index = 0;
                try
                {
                    index = std::stoi(path);
                }
                catch (...)
                {
                    object = nullptr;
                    break;
                }
                if (index < 0 || index >= list->size())
                {
                    object = nullptr;
                    break;
                }
                object = list->invoke_method<Il2CppObject *>("System.Collections.IList.get_Item", index);
            }
            else
            {
                if (val.empty())
                {
                    object = nullptr;
                    break;
                }
                auto field = objKlass->getField(val.c_str());
                if (!field)
                {
                    object = nullptr;
                    break;
                }
                object = Il2cpp::GetFieldValueObject(object, field);
            }
            // LOGPTR(object);
        }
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

const char *Il2CppClass::getName()
{
    return Il2cpp::GetClassName(this);
}

std::string Il2CppClass::getFullName()
{
    if (!this)
        return "(null-class)";
    auto klassType = Il2cpp::GetClassType(this);
    const char *typeName = klassType ? klassType->getName() : nullptr;
    // im sure i've encounter a case where `typeName` is nullptr
    if (typeName && strlen(typeName) > 0)
    {
        return typeName;
    }
    else
    {
        const char *rawName = this->getName();
        std::string name = rawName ? rawName : "(null)";
        const char *rawNs = getNamespace();
        std::string_view namespaze = rawNs ? std::string_view(rawNs) : std::string_view();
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
    if (!this || !name)
        return nullptr;
    return Il2cpp::GetClassMethod(this, name, argsCount);
}

MethodInfo *Il2CppClass::getMethod(const char *name, std::vector<std::string> args)
{
    if (!this || !name)
        return nullptr;
    for (auto m : this->getMethods())
    {
        if (!m)
            continue;
        int matched = 0;
        const char *methodName = m->getName();
        if (methodName && strcmp(methodName, name) == 0)
        {
            for (int i = 0; i < args.size(); i++)
            {
                if (i >= (int)Il2cpp::GetMethodParamCount(m))
                {
                    matched = 0;
                    break;
                }
                Il2CppType *arg = Il2cpp::GetMethodParam(m, i);
                if (arg)
                {
                    auto typeName = arg->getName();
                    if (typeName && strcmp(typeName, args[i].c_str()) == 0)
                    {
                        matched++;
                    }
                    else
                    {
                        LOGD("Argument at index %d didn't matched requested "
                             "argument!\n\tRequested: %s\n\tActual: "
                             "%s\nnSkipping function...",
                             i, args[i].c_str(), typeName ? typeName : "(null)");
                        matched = 0;
                        break;
                    }
                }
            }
        }
        if (matched == args.size())
        {
            auto img = getImage();
            LOGD("%s - [%s] %s::%s: %p", img ? img->getName() : "(null-image)", getNamespace(), getName(), name, m);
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
    if (!this)
        return nullptr;
    if (types.size() != Il2cpp::GetMethodGenericCount(this))
    {
        LOGE("Types generic count doesn't match");
        return nullptr;
    }
    // AUDIT: Il2CppArray<T> has a fixed data[32] — writing more than 32
    // type arguments overflows the array object. Reject instead of corrupting
    // the heap.
    if (types.size() > 32)
    {
        LOGE("MethodInfo::inflate: too many generic args (%zu > 32)", types.size());
        return nullptr;
    }
    // AUDIT: `static auto corlib = ...` cached a null forever when inflate()
    // was first called before il2cpp was ready. Retry the lookup instead.
    static Il2CppImage *corlib = nullptr;
    if (!corlib)
        corlib = Il2cpp::GetCorlib();
    if (!corlib)
        return nullptr;
    static Il2CppClass *systemType = nullptr;
    if (!systemType)
        systemType = corlib->getClass("System.Type");
    if (!systemType)
        return nullptr;
    auto array = Il2cpp::ArrayNewGeneric<Il2CppObject *>(systemType, types.size());
    if (!array)
        return nullptr;
    int i = 0;
    for (auto type : types)
    {
        if (!type)
            return nullptr;
        auto typeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(type));
        if (!typeObj)
            return nullptr;
        array->data[i] = typeObj;
        i++;
    }
    auto methodObj = this->getObject();
    if (!methodObj)
        return nullptr;
    auto result = methodObj->invoke_method<Il2CppReflectionMethod *>("MakeGenericMethod", array);
    if (!result)
        return nullptr;
    return Il2cpp::GetMethodFromReflection(result);
}

Il2CppClass *Il2CppClass::inflate(std::initializer_list<Il2CppClass *> types)
{
    if (!this)
        return nullptr;
    // TODO: check generic count
    // if (types.size() != Il2cpp::GetMethodGenericCount(this))
    // {
    //     LOGE("Types generic count doesn't match");
    //     return nullptr;
    // }
    if (types.size() > 32)
    {
        LOGE("Il2CppClass::inflate: too many generic args (%zu > 32)", types.size());
        return nullptr;
    }
    static Il2CppImage *corlib = nullptr;
    if (!corlib)
        corlib = Il2cpp::GetCorlib();
    if (!corlib)
        return nullptr;
    static Il2CppClass *systemType = nullptr;
    if (!systemType)
        systemType = corlib->getClass("System.Type");
    if (!systemType)
        return nullptr;
    auto array = Il2cpp::ArrayNewGeneric<Il2CppObject *>(systemType, types.size());
    if (!array)
        return nullptr;
    int i = 0;
    for (auto type : types)
    {
        if (!type)
            return nullptr;
        auto typeObj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(type));
        if (!typeObj)
            return nullptr;
        array->data[i] = typeObj;
        i++;
    }
    // auto methodObj = this->getObject();
    auto obj = Il2cpp::GetTypeObject(Il2cpp::GetClassType(this));
    if (!obj)
        return nullptr;
    auto result = obj->invoke_method<Il2CppReflectionType *>("MakeGenericType", array);
    if (!result)
        return nullptr;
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
    if (!this || !klass || !name)
        return 0;
    auto field = this->klass->getField(name);
    if (!field)
        return 0;
    return Il2cpp::GetFieldOffset(field);
}

FieldInfo *Il2CppClass::getField(const char *fieldName)
{
    if (!this || !fieldName)
        return nullptr;
    return Il2cpp::GetClassField(this, fieldName);
}

size_t Il2CppClass::getSize()
{
    if (!this)
        return 0;
    return Il2cpp::GetClassSize(this);
}

Il2CppImage *Il2CppClass::getImage()
{
    if (!this)
        return nullptr;
    return Il2cpp::GetClassImage(this);
}

const char *Il2CppClass::getNamespace()
{
    if (!this)
        return nullptr;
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

MethodInfo *Il2CppClass::findMethod(const char *name, size_t idx)
{
    if (!this || !name)
        return nullptr;
    std::vector<MethodInfo *> found{};
    for (auto m : this->getMethods())
    {
        if (!m)
            continue;
        const char *methodName = m->getName();
        if (methodName && strstr(name, methodName) != nullptr)
        {
            found.push_back(m);
        }
    }

    // AUDIT: old code called found.back() on an EMPTY vector when nothing
    // matched (UB -> crash) and returned found.at(idx) unchecked.
    if (found.empty())
    {
        return nullptr;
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
    const char *name = this->getName();
    if (!name)
        return false;
    static std::vector<const char *> CSPrimitive = {
        "System.Boolean", "System.Char",   "System.SByte", "System.Byte",   "System.Int16",  "System.UInt16",
        "System.Int32",   "System.UInt32", "System.Int64", "System.UInt64", "System.Single", "System.Double"};
    return std::find_if(CSPrimitive.begin(), CSPrimitive.end(),
                        [name](const char *primitiveName) { return strcmp(name, primitiveName) == 0; }) !=
           CSPrimitive.end();
}

bool Il2CppType::isValueType()
{
    auto klass = this->getClass();
    if (!klass)
        return false;
    return Il2cpp::GetClassIsValueType(klass);
}

bool Il2CppType::isEnum()
{
    auto klass = this->getClass();
    if (!klass)
        return false;
    return Il2cpp::GetClassIsEnum(klass);
}

bool Il2CppType::isList()
{
    const char *name = this->getName();
    if (!name)
        return false;
    return std::string(name).starts_with("System.Collections.Generic.List");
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

std::string Il2CppString::to_string()
{
    auto chars = Il2cpp::GetChars(this);
    if (!chars)
        return "";
    std::u16string u16(reinterpret_cast<const char16_t *>(chars));
    return std::wstring_convert<std::codecvt_utf8_utf16<char16_t>, char16_t>{}.to_bytes(u16);
}

uint32_t _Il2CppArray::length()
{
    if (!this)
        return 0;
    return Il2cpp::GetArrayLength(this);
}
Il2CppObject *Il2CppClass::New()
{
    if (!this)
        return nullptr;
    return Il2cpp::NewObject(this);
}

Il2CppClass *MethodInfo::getClass()
{
    if (!this)
        return nullptr;
    return Il2cpp::GetMethodClass(this);
}

extern uint64_t il2cpp_base;
uintptr_t MethodInfo::getAbsAddress()
{
    // AUDIT: a null methodPointer (unresolved/abstract method) used to
    // underflow to a huge address (0 - il2cpp_base). Return 0 instead.
    if (!this || !methodPointer)
        return 0;
    return (uintptr_t)methodPointer - il2cpp_base;
}
