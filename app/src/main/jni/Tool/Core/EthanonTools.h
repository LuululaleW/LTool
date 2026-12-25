#pragma once

#include "Internal.h"
#include "Tool/NativeEngine.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <map>

namespace Core
{
namespace Ethanon
{

// Ethanon/AngelScript type information discovered from libApplication.so binary
struct ASType
{
    std::string name;
    std::string category;      // "class", "interface", "enum", "funcdef", "template"
    uintptr_t rva = 0;         // RVA of registration string in libApplication.so
    uintptr_t runtimeAddr = 0; // Runtime address if resolved
    size_t size = 0;           // Instance size in bytes (if known)
    bool isObject = false;     // Ref-counted object type
    bool isValue = false;      // Value type (primitive/POD)
    std::vector<std::string> methods;    // Method declarations found near type
    std::vector<std::string> properties; // Property declarations
};

struct ASMethod
{
    std::string decl;           // Full declaration string (e.g., "void Update()")
    std::string className;      // Owning class
    std::string methodName;     // Method name only
    uintptr_t rva = 0;          // RVA of declaration string
    uintptr_t funcAddr = 0;     // Function pointer address if resolved
    std::vector<std::string> params; // Parameter types
    std::string returnType;     // Return type
    bool isStatic = false;
};

struct ASProperty
{
    std::string decl;           // Full declaration (e.g., "int health")
    std::string className;      // Owning class
    std::string name;           // Property name
    std::string type;           // Property type
    uintptr_t rva = 0;          // RVA of declaration string
    size_t offset = 0;          // Byte offset in instance
    bool isStatic = false;
    bool isConst = false;
};

struct ASInstance
{
    uintptr_t address = 0;      // Instance address in memory
    std::string typeName;       // Type name
    uintptr_t typeRva = 0;      // RVA of type registration
    std::map<std::string, uintptr_t> fieldOffsets; // Property name -> offset
};

struct ASScanResult
{
    std::vector<ASType> types;
    std::vector<ASMethod> methods;
    std::vector<ASProperty> properties;
    std::vector<ASInstance> instances;
    std::string error;
};

// Main scanner class
class EthanonScanner
{
public:
    EthanonScanner();
    ~EthanonScanner();

    bool Initialize();
    ASScanResult FullScan();
    std::vector<ASType> FindTypes(const std::string &query, bool caseSensitive, int limit);
    std::vector<ASMethod> FindMethods(const std::string &query, bool caseSensitive, int limit);
    std::vector<ASProperty> FindProperties(const std::string &query, bool caseSensitive, int limit);
    ASType GetType(const std::string &typeName);
    std::vector<ASMethod> GetTypeMethods(const std::string &typeName);
    std::vector<ASProperty> GetTypeProperties(const std::string &typeName);
    std::vector<ASInstance> FindInstances(const std::string &typeName, int limit);
    Json ReadField(const ASInstance &instance, const std::string &propertyName);
    Json WriteField(ASInstance &instance, const std::string &propertyName, const Json &value);
    Json InvokeMethod(const ASInstance &instance, const std::string &methodName, const std::vector<Json> &args);
    Json GetEngineInfo();
    Json DumpScanData();
    Json GetXrefs(const std::string &target, const std::string &module, int limit);

private:
    void ScanTypeRegistrationStrings();
    void ScanMethodRegistrationStrings();
    void ScanPropertyRegistrationStrings();
    void ResolveFunctionPointers();
    void FindInstanceOffsets(ASType &type);

    std::vector<unsigned char> m_libBytes;
    uintptr_t m_libBase = 0;
    size_t m_libSize = 0;
    bool m_initialized = false;

    std::vector<ASType> m_types;
    std::vector<ASMethod> m_methods;
    std::vector<ASProperty> m_properties;
    std::map<std::string, ASType> m_typeByName;
    std::map<std::string, std::vector<ASMethod>> m_methodsByClass;
    std::map<std::string, std::vector<ASProperty>> m_propertiesByClass;
};

// Tool entry points (called from Runtime.cpp ExecuteInner)
Json EthanonEngineInfo(const Json &args);
Json EthanonScanStrings(const Json &args);
Json EthanonFindTypes(const Json &args);
Json EthanonInspectType(const Json &args);
Json EthanonFindMethods(const Json &args);
Json EthanonFindProperties(const Json &args);
Json EthanonReadField(const Json &args);
Json EthanonWriteField(const Json &args);
Json EthanonInvokeMethod(const Json &args);
Json EthanonFindInstances(const Json &args);
Json EthanonXrefs(const Json &args);
Json EthanonDump(const Json &args);

// Dispatch helpers (called from Runtime.cpp ExecuteInner)
bool IsEthanonTool(const std::string &name);
Json EthanonTool(const std::string &name, const Json &args, const Config &config, std::atomic<bool> &cancel);

} // namespace Ethanon
} // namespace Core
