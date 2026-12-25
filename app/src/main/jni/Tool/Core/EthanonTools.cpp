#include "EthanonTools.h"
#include "Native.h"
#include "Tool/NativeEngine.h"
#include "Includes/StartupLog.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <set>
#include <thread>

namespace Core
{
namespace Ethanon
{

// ------------------------------------------------------------
// Helpers
// ------------------------------------------------------------

static std::string Lower(std::string s)
{
    for (char &c : s) c = std::tolower(static_cast<unsigned char>(c));
    return s;
}

static std::string Hex(uintptr_t addr)
{
    std::ostringstream out;
    out << "0x" << std::hex << addr;
    return out.str();
}

static bool MatchQuery(const std::string &text, const std::string &query, bool caseSensitive)
{
    if (query.empty()) return true;
    if (caseSensitive) return text.find(query) != std::string::npos;
    return Lower(text).find(Lower(query)) != std::string::npos;
}

static std::vector<std::string> SplitParams(const std::string &decl)
{
    std::vector<std::string> out;
    size_t paren = decl.find('(');
    if (paren == std::string::npos) return out;
    size_t end = decl.find(')', paren);
    if (end == std::string::npos) return out;
    std::string inner = decl.substr(paren + 1, end - paren - 1);
    size_t start = 0;
    int depth = 0;
    for (size_t i = 0; i <= inner.size(); ++i)
    {
        if (i == inner.size() || (inner[i] == ',' && depth == 0))
        {
            std::string p = inner.substr(start, i - start);
            // trim
            while (!p.empty() && std::isspace(static_cast<unsigned char>(p.front()))) p.erase(p.begin());
            while (!p.empty() && std::isspace(static_cast<unsigned char>(p.back()))) p.pop_back();
            if (!p.empty()) out.push_back(p);
            start = i + 1;
        }
        else if (inner[i] == '<') depth++;
        else if (inner[i] == '>') depth--;
    }
    return out;
}

// ------------------------------------------------------------
// EthanonScanner
// ------------------------------------------------------------

EthanonScanner::EthanonScanner() = default;
EthanonScanner::~EthanonScanner() = default;

bool EthanonScanner::Initialize()
{
    if (m_initialized) return true;

    // Get Ethanon library info
    if (NativeEngine::Kind() != NativeEngine::EngineKind::Ethanon)
    {
        // Try to force Ethanon detection
        auto libs = NativeEngine::EnumerateLibraries(true);
        for (const auto &lib : libs)
        {
            if (lib.name == "libApplication.so")
            {
                m_libBase = lib.base;
                m_libSize = lib.size;
                m_libBytes.resize(m_libSize);
                if (!NativeEngine::ReadApkEntryBytes(lib.name, m_libBytes, m_libSize))
                {
                    // Try direct memory read
                    std::vector<unsigned char> bytes(m_libSize);
                    if (Core::Native::Read(m_libBase, bytes.data(), m_libSize))
                    {
                        m_libBytes = std::move(bytes);
                    }
                }
                break;
            }
        }
    }
    else
    {
        m_libBase = NativeEngine::PrimaryLibBase();
        m_libSize = NativeEngine::PrimaryLibSize();
        m_libBytes.resize(m_libSize);
        if (!Core::Native::Read(m_libBase, m_libBytes.data(), m_libSize))
        {
            m_libBytes.clear();
        }
    }

    if (m_libBytes.empty() || m_libSize == 0)
    {
        STARTUP_LOG("Ethanon: Could not load libApplication.so bytes");
        return false;
    }

    m_initialized = true;
    ScanTypeRegistrationStrings();
    ScanMethodRegistrationStrings();
    ScanPropertyRegistrationStrings();
    ResolveFunctionPointers();

    STARTUP_LOG("Ethanon: Scan complete - %zu types, %zu methods, %zu properties",
                m_types.size(), m_methods.size(), m_properties.size());
    return true;
}

// AngelScript registration patterns in binary:
// - RegisterObjectType("ClassName", size, flags)
// - RegisterObjectMethod("ClassName", "void Method()", func, callConv)
// - RegisterObjectProperty("ClassName", "int property", offset)

void EthanonScanner::ScanTypeRegistrationStrings()
{
    // Search for "RegisterObjectType" pattern in binary
    const std::string pattern1 = "RegisterObjectType";
    const std::string pattern2 = "RegisterObjectBehaviour"; // for templates/enums

    auto hits1 = NativeEngine::ScanBinaryStrings(pattern1, false, false, 2000, 10);
    auto hits2 = NativeEngine::ScanBinaryStrings(pattern2, false, false, 2000, 10);

    std::set<uintptr_t> processed;

    auto processHits = [&](const std::vector<NativeEngine::BinaryStringHit> &hits) {
        for (const auto &hit : hits)
        {
            if (processed.count(hit.rva)) continue;
            processed.insert(hit.rva);

            // Look for string arguments near this call
            // Pattern: RegisterObjectType("ClassName", size, flags)
            // We need to scan around the call site for string literals

            // For now, collect the string that is the function name itself
            // and nearby ASCII strings
            uintptr_t scanStart = (hit.rva > 512) ? hit.rva - 512 : 0;
            uintptr_t scanEnd = std::min(m_libSize, hit.rva + 2048);
            if (scanEnd <= scanStart) continue;

            // Extract nearby ASCII strings (potential class names)
            for (uintptr_t off = scanStart; off + 4 < scanEnd; ++off)
            {
                if (off + 64 > m_libBytes.size()) break;
                const char *p = reinterpret_cast<const char*>(&m_libBytes[off]);
                if (!std::isprint(static_cast<unsigned char>(p[0]))) continue;

                std::string candidate;
                for (size_t i = 0; i < 128 && off + i < scanEnd; ++i)
                {
                    char c = p[i];
                    if (c == 0) break;
                    if (!std::isprint(static_cast<unsigned char>(c)) && c != '_') break;
                    candidate += c;
                }

                // Filter for valid AngelScript type names
                if (candidate.size() >= 3 && candidate.size() <= 64)
                {
                    // Must start with letter or underscore
                    if (std::isalpha(static_cast<unsigned char>(candidate[0])) || candidate[0] == '_')
                    {
                        // Check if it's a plausible class name (no spaces, valid chars)
                        bool valid = true;
                        for (char c : candidate)
                        {
                            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != ':' && c != '.')
                            {
                                valid = false; break;
                            }
                        }
                        if (valid)
                        {
                            ASType type;
                            type.name = candidate;
                            type.rva = off;
                            type.category = "class";
                            // Try to guess size from nearby data
                            // Look for integer constants near the registration
                            if (m_typeByName.insert({type.name, type}).second)
                            {
                                m_types.push_back(type);
                            }
                        }
                    }
                }
            }
        }
    };

    processHits(hits1);
    processHits(hits2);

    // Also scan for generic class-like strings in the binary
    // AngelScript class names are typically PascalCase or camelCase
    auto allStrings = NativeEngine::ScanBinaryStrings("", false, false, 5000, 4);
    for (const auto &hit : allStrings)
    {
        const std::string &s = hit.text;
        if (s.size() < 3 || s.size() > 64) continue;
        if (!std::isalpha(static_cast<unsigned char>(s[0])) && s[0] != '_') continue;

        bool valid = true;
        for (char c : s)
        {
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != ':' && c != '.')
            {
                valid = false; break;
            }
        }
        if (!valid) continue;

        // Heuristic: PascalCase or UPPER_SNAKE_CASE likely type names
        bool looksLikeType = false;
        if (std::isupper(static_cast<unsigned char>(s[0]))) looksLikeType = true; // PascalCase
        for (size_t i = 1; i < s.size(); ++i)
        {
            if (std::isupper(static_cast<unsigned char>(s[i])) && std::islower(static_cast<unsigned char>(s[i-1])))
            { looksLikeType = true; break; }
        }

        if (looksLikeType && m_typeByName.find(s) == m_typeByName.end())
        {
            ASType type;
            type.name = s;
            type.rva = hit.rva;
            type.category = "class";
            if (m_typeByName.insert({s, type}).second)
            {
                m_types.push_back(type);
            }
        }
    }
}

void EthanonScanner::ScanMethodRegistrationStrings()
{
    // Search for RegisterObjectMethod
    const std::string pattern = "RegisterObjectMethod";
    auto hits = NativeEngine::ScanBinaryStrings(pattern, false, false, 2000, 10);

    for (const auto &hit : hits)
    {
        uintptr_t scanStart = (hit.rva > 512) ? hit.rva - 512 : 0;
        uintptr_t scanEnd = std::min(m_libSize, hit.rva + 4096);
        if (scanEnd <= scanStart) continue;

        for (uintptr_t off = scanStart; off + 4 < scanEnd; ++off)
        {
            if (off + 128 > m_libBytes.size()) break;
            const char *p = reinterpret_cast<const char*>(&m_libBytes[off]);
            if (!std::isprint(static_cast<unsigned char>(p[0]))) continue;

            std::string candidate;
            for (size_t i = 0; i < 256 && off + i < scanEnd; ++i)
            {
                char c = p[i];
                if (c == 0) break;
                if (!std::isprint(static_cast<unsigned char>(c))) break;
                candidate += c;
            }

            // Look for method declaration patterns: "returnType name(params)"
            // or "ClassName::MethodName(params)"
            if (candidate.size() >= 5 && candidate.size() <= 256)
            {
                // Check if it looks like a method declaration
                bool hasParen = candidate.find('(') != std::string::npos && candidate.find(')') != std::string::npos;
                bool hasReturn = false;
                // Check for known return types at start
                static const char *retTypes[] = {"void", "int", "float", "double", "bool", "string", "uint", "int8", "int16", "int32", "int64", "uint8", "uint16", "uint32", "uint64"};
                for (const char *rt : retTypes)
                {
                    if (candidate.rfind(rt, 0) == 0 && (candidate.size() == strlen(rt) || candidate[strlen(rt)] == ' ' || candidate[strlen(rt)] == '*'))
                    {
                        hasReturn = true; break;
                    }
                }

                if (hasParen && hasReturn)
                {
                    ASMethod method;
                    method.decl = candidate;
                    method.rva = off;

                    // Extract class name if present (before ::)
                    size_t dcol = candidate.find("::");
                    if (dcol != std::string::npos)
                    {
                        method.className = candidate.substr(0, dcol);
                        size_t paren = candidate.find('(', dcol);
                        if (paren != std::string::npos)
                        {
                            method.methodName = candidate.substr(dcol + 2, paren - dcol - 2);
                        }
                    }
                    else
                    {
                        // Try to extract method name from "type name("
                        size_t space = candidate.find(' ');
                        size_t paren = candidate.find('(');
                        if (space != std::string::npos && paren != std::string::npos && paren > space)
                        {
                            method.methodName = candidate.substr(space + 1, paren - space - 1);
                        }
                    }

                    // Extract return type
                    size_t firstSpace = candidate.find(' ');
                    if (firstSpace != std::string::npos)
                    {
                        method.returnType = candidate.substr(0, firstSpace);
                    }

                    method.params = SplitParams(candidate);
                    method.isStatic = (candidate.find("static") != std::string::npos);

                    m_methods.push_back(method);
                    m_methodsByClass[method.className].push_back(method);
                }
            }
        }
    }
}

void EthanonScanner::ScanPropertyRegistrationStrings()
{
    // Search for RegisterObjectProperty
    const std::string pattern = "RegisterObjectProperty";
    auto hits = NativeEngine::ScanBinaryStrings(pattern, false, false, 2000, 10);

    for (const auto &hit : hits)
    {
        uintptr_t scanStart = (hit.rva > 512) ? hit.rva - 512 : 0;
        uintptr_t scanEnd = std::min(m_libSize, hit.rva + 4096);
        if (scanEnd <= scanStart) continue;

        for (uintptr_t off = scanStart; off + 4 < scanEnd; ++off)
        {
            if (off + 128 > m_libBytes.size()) break;
            const char *p = reinterpret_cast<const char*>(&m_libBytes[off]);
            if (!std::isprint(static_cast<unsigned char>(p[0]))) continue;

            std::string candidate;
            for (size_t i = 0; i < 256 && off + i < scanEnd; ++i)
            {
                char c = p[i];
                if (c == 0) break;
                if (!std::isprint(static_cast<unsigned char>(c))) break;
                candidate += c;
            }

            // Property declaration: "type name" or "const type name"
            if (candidate.size() >= 3 && candidate.size() <= 128)
            {
                // Look for type-name pattern
                static const char *types[] = {"int", "float", "double", "bool", "string", "uint", "int8", "int16", "int32", "int64", "uint8", "uint16", "uint32", "uint64"};
                std::string propType, propName;
                bool isConst = false;

                size_t start = 0;
                if (candidate.rfind("const ", 0) == 0)
                {
                    isConst = true;
                    start = 6;
                }

                for (const char *t : types)
                {
                    if (candidate.rfind(t, start) == start)
                    {
                        propType = t;
                        size_t afterType = start + strlen(t);
                        while (afterType < candidate.size() && std::isspace(static_cast<unsigned char>(candidate[afterType]))) afterType++;
                        if (afterType < candidate.size())
                        {
                            propName = candidate.substr(afterType);
                            // Clean up
                            size_t end = propName.find_first_of(" \t");
                            if (end != std::string::npos) propName = propName.substr(0, end);
                            break;
                        }
                    }
                }

                if (!propType.empty() && !propName.empty())
                {
                    ASProperty prop;
                    prop.decl = candidate;
                    prop.rva = off;
                    prop.type = propType;
                    prop.name = propName;
                    prop.isConst = isConst;

                    // Try to extract class name from context
                    // Look backward for a class name string
                    for (uintptr_t back = (off > 256) ? off - 256 : 0; back < off; ++back)
                    {
                        if (back + 64 > m_libBytes.size()) break;
                        const char *bp = reinterpret_cast<const char*>(&m_libBytes[back]);
                        if (!std::isprint(static_cast<unsigned char>(bp[0]))) continue;
                        std::string maybeClass;
                        for (size_t i = 0; i < 64 && back + i < off; ++i)
                        {
                            char c = bp[i];
                            if (c == 0) break;
                            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != ':' && c != '.') break;
                            maybeClass += c;
                        }
                        if (maybeClass.size() >= 3 && std::isupper(static_cast<unsigned char>(maybeClass[0])))
                        {
                            prop.className = maybeClass;
                            break;
                        }
                    }

                    m_properties.push_back(prop);
                    m_propertiesByClass[prop.className].push_back(prop);
                }
            }
        }
    }
}

void EthanonScanner::ResolveFunctionPointers()
{
    // Try to find function addresses from ELF symbols
    if (NativeEngine::Kind() == NativeEngine::EngineKind::Ethanon)
    {
        auto symbols = NativeEngine::LoadSymbolsForLibrary("libApplication.so");
        for (const auto &sym : symbols)
        {
            if (!sym.isFunction) continue;
            // Match symbols to our discovered methods
            for (auto &method : m_methods)
            {
                if (method.methodName == sym.methodName || sym.demangled.find(method.methodName) != std::string::npos)
                {
                    method.funcAddr = sym.runtimeAddr;
                }
            }
        }
    }
}

void EthanonScanner::FindInstanceOffsets(ASType &type)
{
    // Try to find property offsets for this type
    for (auto &prop : m_propertiesByClass[type.name])
    {
        type.methods.push_back(prop.name); // reuse methods vector for property names
    }
}

// ------------------------------------------------------------
// Public API
// ------------------------------------------------------------

ASScanResult EthanonScanner::FullScan()
{
    ASScanResult result;
    if (!Initialize()) return result;

    result.types = m_types;
    result.methods = m_methods;
    result.properties = m_properties;
    return result;
}

std::vector<ASType> EthanonScanner::FindTypes(const std::string &query, bool caseSensitive, int limit)
{
    if (!Initialize()) return {};
    std::vector<ASType> results;
    for (const auto &type : m_types)
    {
        if (MatchQuery(type.name, query, caseSensitive))
        {
            results.push_back(type);
            if (results.size() >= static_cast<size_t>(limit)) break;
        }
    }
    return results;
}

std::vector<ASMethod> EthanonScanner::FindMethods(const std::string &query, bool caseSensitive, int limit)
{
    if (!Initialize()) return {};
    std::vector<ASMethod> results;
    for (const auto &method : m_methods)
    {
        if (MatchQuery(method.decl, query, caseSensitive) ||
            MatchQuery(method.className, query, caseSensitive) ||
            MatchQuery(method.methodName, query, caseSensitive))
        {
            results.push_back(method);
            if (results.size() >= static_cast<size_t>(limit)) break;
        }
    }
    return results;
}

std::vector<ASProperty> EthanonScanner::FindProperties(const std::string &query, bool caseSensitive, int limit)
{
    if (!Initialize()) return {};
    std::vector<ASProperty> results;
    for (const auto &prop : m_properties)
    {
        if (MatchQuery(prop.decl, query, caseSensitive) ||
            MatchQuery(prop.className, query, caseSensitive) ||
            MatchQuery(prop.name, query, caseSensitive))
        {
            results.push_back(prop);
            if (results.size() >= static_cast<size_t>(limit)) break;
        }
    }
    return results;
}

ASType EthanonScanner::GetType(const std::string &typeName)
{
    if (!Initialize()) return {};
    auto it = m_typeByName.find(typeName);
    if (it != m_typeByName.end()) return it->second;
    return {};
}

std::vector<ASMethod> EthanonScanner::GetTypeMethods(const std::string &typeName)
{
    if (!Initialize()) return {};
    auto it = m_methodsByClass.find(typeName);
    if (it != m_methodsByClass.end()) return it->second;
    return {};
}

std::vector<ASProperty> EthanonScanner::GetTypeProperties(const std::string &typeName)
{
    if (!Initialize()) return {};
    auto it = m_propertiesByClass.find(typeName);
    if (it != m_propertiesByClass.end()) return it->second;
    return {};
}

std::vector<ASInstance> EthanonScanner::FindInstances(const std::string &typeName, int limit)
{
    if (!Initialize()) return {};

    std::vector<ASInstance> results;

    // Use NativeEngine's memory scanner to find instances
    // Ethanon instances are typically allocated via engine allocator
    // We scan for pointers to vtables or type info

    auto typeInfo = GetType(typeName);
    if (typeInfo.name.empty()) return results;

    // For now, return empty - would need more sophisticated heap scanning
    // which requires understanding Ethanon's memory allocator
    return results;
}

Json EthanonScanner::ReadField(const ASInstance &instance, const std::string &propertyName)
{
    // Find property offset
    for (const auto &prop : m_propertiesByClass[instance.typeName])
    {
        if (prop.name == propertyName)
        {
            uintptr_t fieldAddr = instance.address + prop.offset;
            // Read based on type
            if (prop.type == "int" || prop.type == "int32")
            {
                int32_t val = 0;
                if (Core::Native::Read(fieldAddr, &val, sizeof(val)))
                    return {{"value", val}, {"type", prop.type}, {"address", Hex(fieldAddr)}};
            }
            else if (prop.type == "float")
            {
                float val = 0;
                if (Core::Native::Read(fieldAddr, &val, sizeof(val)))
                    return {{"value", val}, {"type", prop.type}, {"address", Hex(fieldAddr)}};
            }
            else if (prop.type == "double")
            {
                double val = 0;
                if (Core::Native::Read(fieldAddr, &val, sizeof(val)))
                    return {{"value", val}, {"type", prop.type}, {"address", Hex(fieldAddr)}};
            }
            else if (prop.type == "bool")
            {
                bool val = false;
                if (Core::Native::Read(fieldAddr, &val, sizeof(val)))
                    return {{"value", val}, {"type", prop.type}, {"address", Hex(fieldAddr)}};
            }
            else if (prop.type == "uint" || prop.type == "uint32")
            {
                uint32_t val = 0;
                if (Core::Native::Read(fieldAddr, &val, sizeof(val)))
                    return {{"value", static_cast<int64_t>(val)}, {"type", prop.type}, {"address", Hex(fieldAddr)}};
            }
            return {{"error", "Unsupported type or read failed"}, {"type", prop.type}};
        }
    }
    return {{"error", "Property not found: " + propertyName}};
}

Json EthanonScanner::WriteField(ASInstance &instance, const std::string &propertyName, const Json &value)
{
    for (auto &prop : m_propertiesByClass[instance.typeName])
    {
        if (prop.name == propertyName)
        {
            uintptr_t fieldAddr = instance.address + prop.offset;
            int prot = Core::Native::Protection(fieldAddr, 8);
            if (prot < 0) return {{"error", "Invalid field address or protection"}};

            if (prop.type == "int" || prop.type == "int32")
            {
                int32_t val = value.get<int32_t>();
                if (Core::Native::Write(fieldAddr, {reinterpret_cast<unsigned char*>(&val), reinterpret_cast<unsigned char*>(&val) + sizeof(val)}, prot))
                    return {{"written", true}, {"value", val}, {"address", Hex(fieldAddr)}};
            }
            else if (prop.type == "float")
            {
                float val = value.get<float>();
                if (Core::Native::Write(fieldAddr, {reinterpret_cast<unsigned char*>(&val), reinterpret_cast<unsigned char*>(&val) + sizeof(val)}, prot))
                    return {{"written", true}, {"value", val}, {"address", Hex(fieldAddr)}};
            }
            else if (prop.type == "double")
            {
                double val = value.get<double>();
                if (Core::Native::Write(fieldAddr, {reinterpret_cast<unsigned char*>(&val), reinterpret_cast<unsigned char*>(&val) + sizeof(val)}, prot))
                    return {{"written", true}, {"value", val}, {"address", Hex(fieldAddr)}};
            }
            else if (prop.type == "bool")
            {
                bool val = value.get<bool>();
                if (Core::Native::Write(fieldAddr, {reinterpret_cast<unsigned char*>(&val), reinterpret_cast<unsigned char*>(&val) + sizeof(val)}, prot))
                    return {{"written", true}, {"value", val}, {"address", Hex(fieldAddr)}};
            }
            else if (prop.type == "uint" || prop.type == "uint32")
            {
                uint32_t val = value.get<uint32_t>();
                if (Core::Native::Write(fieldAddr, {reinterpret_cast<unsigned char*>(&val), reinterpret_cast<unsigned char*>(&val) + sizeof(val)}, prot))
                    return {{"written", true}, {"value", static_cast<int64_t>(val)}, {"address", Hex(fieldAddr)}};
            }
            return {{"error", "Unsupported type or write failed"}, {"type", prop.type}};
        }
    }
    return {{"error", "Property not found: " + propertyName}};
}

Json EthanonScanner::InvokeMethod(const ASInstance &instance, const std::string &methodName, const std::vector<Json> &args)
{
    // Find method
    ASMethod *found = nullptr;
    for (auto &m : m_methodsByClass[instance.typeName])
    {
        if (m.methodName == methodName)
        {
            found = &m;
            break;
        }
    }
    if (!found)
    {
        // Search globally
        for (auto &m : m_methods)
        {
            if (m.methodName == methodName && (m.className.empty() || m.className == instance.typeName))
            {
                found = &m;
                break;
            }
        }
    }
    if (!found)
    {
        return {{"error", "Method not found: " + methodName}};
    }

    // WARNING: Direct function invocation from arbitrary native code is EXTREMELY dangerous
    // This requires proper calling convention, stack setup, and 'this' pointer handling
    // For safety, we only return the function address and metadata
    return {
        {"error", "Direct method invocation not implemented for safety; use native function pointer with caution"},
        {"method", found->decl},
        {"func_addr", Hex(found->funcAddr)},
        {"rva", Hex(found->rva)},
        {"class", found->className},
        {"params", found->params},
        {"return_type", found->returnType}
    };
}

Json EthanonScanner::GetEngineInfo()
{
    Json info;
    info["engine"] = "Ethanon Engine";
    info["scripting"] = "AngelScript";
    info["primary_lib"] = "libApplication.so";
    info["lib_base"] = Hex(m_libBase);
    info["lib_size"] = m_libSize;
    info["types_discovered"] = m_types.size();
    info["methods_discovered"] = m_methods.size();
    info["properties_discovered"] = m_properties.size();
    info["status"] = m_initialized ? "scanned" : "not_initialized";
    return info;
}

Json EthanonScanner::DumpScanData()
{
    Json out;
    Json types = Json::array();
    for (const auto &t : m_types)
    {
        types.push_back({{"name", t.name}, {"category", t.category}, {"rva", Hex(t.rva)}});
    }
    Json methods = Json::array();
    for (const auto &m : m_methods)
    {
        methods.push_back({{"decl", m.decl}, {"class", m.className}, {"method", m.methodName},
                           {"rva", Hex(m.rva)}, {"func_addr", Hex(m.funcAddr)}});
    }
    Json props = Json::array();
    for (const auto &p : m_properties)
    {
        props.push_back({{"decl", p.decl}, {"class", p.className}, {"name", p.name},
                         {"type", p.type}, {"rva", Hex(p.rva)}, {"offset", p.offset}, {"const", p.isConst}});
    }
    out["types"] = types;
    out["methods"] = methods;
    out["properties"] = props;
    return out;
}

Json EthanonScanner::GetXrefs(const std::string &target, const std::string &module, int limit)
{
    Json result;
    try
    {
        // Parse target address
        uintptr_t addr = 0;
        if (target.rfind("0x", 0) == 0 || target.rfind("0X", 0) == 0)
        {
            addr = std::stoull(target.substr(2), nullptr, 16);
        }
        else if (target.find('+') != std::string::npos)
        {
            // Module+0xOffset
            size_t plus = target.find('+');
            std::string mod = target.substr(0, plus);
            std::string off = target.substr(plus + 1);
            uintptr_t base = NativeEngine::PrimaryLibBase(); // use primary if module matches
            addr = base + std::stoull(off.substr(2), nullptr, 16);
        }
        else
        {
            return {{"error", "Invalid target format. Use 0xAddr or Module+0xOffset"}};
        }

        // Use native_disasm/native_xrefs infrastructure
        // For now, return placeholder
        result["target"] = Hex(addr);
        result["xrefs"] = Json::array();
        result["note"] = "Use native_xrefs tool for full cross-reference analysis";
    }
    catch (const std::exception &e)
    {
        result["error"] = e.what();
    }
    return result;
}

// ------------------------------------------------------------
// Tool entry points
// ------------------------------------------------------------

static EthanonScanner &GetScanner()
{
    static EthanonScanner scanner;
    return scanner;
}

Json EthanonEngineInfo(const Json &args)
{
    return GetScanner().GetEngineInfo();
}

Json EthanonScanStrings(const Json &args)
{
    std::string query = args.value("query", "");
    bool caseSensitive = args.value("case_sensitive", false);
    int limit = std::clamp(args.value("limit", 100), 1, 500);

    auto types = GetScanner().FindTypes(query, caseSensitive, limit);
    auto methods = GetScanner().FindMethods(query, caseSensitive, limit);
    auto props = GetScanner().FindProperties(query, caseSensitive, limit);

    Json result;
    Json tarr = Json::array();
    for (const auto &t : types) tarr.push_back({{"name", t.name}, {"category", t.category}, {"rva", Hex(t.rva)}});
    Json marr = Json::array();
    for (const auto &m : methods) marr.push_back({{"decl", m.decl}, {"class", m.className}, {"method", m.methodName}, {"rva", Hex(m.rva)}});
    Json parr = Json::array();
    for (const auto &p : props) parr.push_back({{"decl", p.decl}, {"class", p.className}, {"name", p.name}, {"type", p.type}, {"rva", Hex(p.rva)}});
    result["types"] = tarr;
    result["methods"] = marr;
    result["properties"] = parr;
    return result;
}

Json EthanonFindTypes(const Json &args)
{
    std::string query = args.value("query", "");
    bool caseSensitive = args.value("case_sensitive", false);
    int offset = std::max(0, args.value("offset", 0));
    int limit = std::clamp(args.value("limit", 50), 1, 100);

    auto all = GetScanner().FindTypes(query, caseSensitive, 1000);
    Json list = Json::array();
    int total = all.size();
    for (size_t i = offset; i < all.size() && list.size() < static_cast<size_t>(limit); ++i)
    {
        list.push_back({{"name", all[i].name}, {"category", all[i].category}, {"rva", Hex(all[i].rva)}});
    }
    return {{"types", list}, {"total", total}, {"next_offset", offset + static_cast<int>(list.size())}};
}

Json EthanonInspectType(const Json &args)
{
    std::string typeName = args.at("type").get<std::string>();

    auto type = GetScanner().GetType(typeName);
    auto methods = GetScanner().GetTypeMethods(typeName);
    auto props = GetScanner().GetTypeProperties(typeName);

    Json result;
    result["type"] = type.name;
    result["category"] = type.category;
    result["rva"] = Hex(type.rva);
    result["size"] = type.size;

    Json marr = Json::array();
    for (const auto &m : methods)
    {
        marr.push_back({{"decl", m.decl}, {"name", m.methodName}, {"return_type", m.returnType},
                        {"params", m.params}, {"static", m.isStatic}, {"func_addr", Hex(m.funcAddr)}});
    }
    result["methods"] = marr;

    Json parr = Json::array();
    for (const auto &p : props)
    {
        parr.push_back({{"name", p.name}, {"type", p.type}, {"offset", p.offset},
                        {"static", p.isStatic}, {"const", p.isConst}, {"rva", Hex(p.rva)}});
    }
    result["properties"] = parr;

    return result;
}

Json EthanonFindMethods(const Json &args)
{
    std::string query = args.value("query", "");
    bool caseSensitive = args.value("case_sensitive", false);
    int offset = std::max(0, args.value("offset", 0));
    int limit = std::clamp(args.value("limit", 50), 1, 100);

    auto all = GetScanner().FindMethods(query, caseSensitive, 1000);
    Json list = Json::array();
    int total = all.size();
    for (size_t i = offset; i < all.size() && list.size() < static_cast<size_t>(limit); ++i)
    {
        list.push_back({{"decl", all[i].decl}, {"class", all[i].className}, {"method", all[i].methodName},
                        {"return_type", all[i].returnType}, {"params", all[i].params},
                        {"static", all[i].isStatic}, {"func_addr", Hex(all[i].funcAddr)}});
    }
    return {{"methods", list}, {"total", total}, {"next_offset", offset + static_cast<int>(list.size())}};
}

Json EthanonFindProperties(const Json &args)
{
    std::string query = args.value("query", "");
    bool caseSensitive = args.value("case_sensitive", false);
    int offset = std::max(0, args.value("offset", 0));
    int limit = std::clamp(args.value("limit", 50), 1, 100);

    auto all = GetScanner().FindProperties(query, caseSensitive, 1000);
    Json list = Json::array();
    int total = all.size();
    for (size_t i = offset; i < all.size() && list.size() < static_cast<size_t>(limit); ++i)
    {
        list.push_back({{"decl", all[i].decl}, {"class", all[i].className}, {"name", all[i].name},
                        {"type", all[i].type}, {"offset", all[i].offset}, {"static", all[i].isStatic},
                        {"const", all[i].isConst}, {"rva", Hex(all[i].rva)}});
    }
    return {{"properties", list}, {"total", total}, {"next_offset", offset + static_cast<int>(list.size())}};
}

Json EthanonReadField(const Json &args)
{
    uintptr_t instanceAddr = 0;
    std::string typeName;
    std::string propertyName = args.at("property").get<std::string>();

    if (args.contains("address"))
    {
        std::string addrStr = args.at("address").get<std::string>();
        if (addrStr.rfind("0x", 0) == 0) addrStr = addrStr.substr(2);
        instanceAddr = std::stoull(addrStr, nullptr, 16);
    }
    else
    {
        return {{"error", "Must provide instance address"}};
    }

    typeName = args.value("type", "");

    ASInstance instance;
    instance.address = instanceAddr;
    instance.typeName = typeName;

    return GetScanner().ReadField(instance, propertyName);
}

Json EthanonWriteField(const Json &args)
{
    uintptr_t instanceAddr = 0;
    std::string typeName;
    std::string propertyName = args.at("property").get<std::string>();
    Json value = args.at("value");

    if (args.contains("address"))
    {
        std::string addrStr = args.at("address").get<std::string>();
        if (addrStr.rfind("0x", 0) == 0) addrStr = addrStr.substr(2);
        instanceAddr = std::stoull(addrStr, nullptr, 16);
    }
    else
    {
        return {{"error", "Must provide instance address"}};
    }

    typeName = args.value("type", "");

    ASInstance instance;
    instance.address = instanceAddr;
    instance.typeName = typeName;

    return GetScanner().WriteField(instance, propertyName, value);
}

Json EthanonInvokeMethod(const Json &args)
{
    std::string methodName = args.at("method").get<std::string>();
    std::string typeName = args.value("type", "");
    std::vector<Json> methodArgs;
    if (args.contains("arguments") && args["arguments"].is_array())
    {
        for (const auto &a : args["arguments"]) methodArgs.push_back(a);
    }

    uintptr_t instanceAddr = 0;
    if (args.contains("address"))
    {
        std::string addrStr = args.at("address").get<std::string>();
        if (addrStr.rfind("0x", 0) == 0) addrStr = addrStr.substr(2);
        instanceAddr = std::stoull(addrStr, nullptr, 16);
    }

    ASInstance instance;
    instance.address = instanceAddr;
    instance.typeName = typeName;

    return GetScanner().InvokeMethod(instance, methodName, methodArgs);
}

Json EthanonFindInstances(const Json &args)
{
    std::string typeName = args.value("type", "");
    int limit = std::clamp(args.value("limit", 50), 1, 100);

    if (typeName.empty())
        return {{"error", "Must provide type name"}};

    auto instances = GetScanner().FindInstances(typeName, limit);
    Json list = Json::array();
    for (const auto &inst : instances)
    {
        list.push_back({{"address", Hex(inst.address)}, {"type", inst.typeName}, {"type_rva", Hex(inst.typeRva)}});
    }
    return {{"instances", list}, {"count", list.size()}};
}

Json EthanonXrefs(const Json &args)
{
    std::string target = args.at("target").get<std::string>();
    std::string module = args.value("module", "libApplication.so");
    int limit = std::clamp(args.value("limit", 50), 1, 100);

    return GetScanner().GetXrefs(target, module, limit);
}

Json EthanonDump(const Json &args)
{
    return GetScanner().DumpScanData();
}

} // namespace Ethanon
} // namespace Core