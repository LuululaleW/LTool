// app/src/main/jni/Tool/NativeEngine.h
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace NativeEngine
{
enum class EngineKind
{
    Unknown = 0,
    UnityIL2CPP,
    Godot,
    Cocos2dx,
    Unreal,
    Mono,
    HaxeLime,
    LibGdx,
    Defold,
    GameMaker,
    Ethanon,
    NativeActivity,
    GenericNative,
};

struct LibraryInfo
{
    std::string name;
    std::string path;
    std::string apkPath;
    std::string apkEntry;
    uintptr_t base = 0;
    size_t size = 0;
    uint64_t apkDataOffset = 0;
    uint16_t elfMachine = 0;
    bool fromApk = false;
    bool isAppLib = false;
};

struct SymbolInfo
{
    std::string rawName;
    std::string demangled;
    std::string className;
    std::string methodName;
    std::string library;
    uintptr_t rva = 0;
    uintptr_t runtimeAddr = 0;
    size_t size = 0;
    bool isFunction = false;
    bool isExport = true;
};

struct AssetEntry
{
    std::string path;
    std::string kind;
    uint32_t compressedSize = 0;
    uint32_t uncompressedSize = 0;
    uint16_t method = 0;
    uint32_t localHeaderOffset = 0;
};

struct DumpProgress
{
    std::string stage;
    std::string currentItem;
    int current = 0;
    int total = 0;
    float progress = 0.0f;
};

struct BinaryStringHit
{
    uintptr_t rva = 0;
    uintptr_t runtimeAddr = 0;
    std::string text;
};

void InstallEarlyGodotCompat();
bool Initialize();
void Refresh();

EngineKind Kind();
const char *ElfMachineName(uint16_t machine);
void SetEngineOverride(EngineKind kind);
bool SetEngineOverrideByName(const std::string &engineName, std::string *outResolvedEngine = nullptr);
EngineKind EngineOverride();
void SetPrimaryLibrary(const std::string &libName);
bool SelectPrimaryLibrary(const std::string &libName, bool refreshFirst = false, std::string *outResolvedName = nullptr);
uint64_t SelectionGeneration();
bool IsIl2cpp();
const char *EngineName();
const char *EngineShortName();
const char *WorkspaceLabel();
const std::string &EngineVersion();
const std::string &PrimaryLibName();
uintptr_t PrimaryLibBase();
size_t PrimaryLibSize();
std::string DefaultModuleName();
std::string PackageName();
std::string AppDataDir();

std::vector<LibraryInfo> EnumerateLibraries(bool refresh = false);
std::vector<SymbolInfo> LoadSymbolsForLibrary(const std::string &libName, bool forceReload = false);
std::vector<AssetEntry> ListEngineAssets(const std::string &kindFilter = "", size_t maxEntries = 8192);
bool ReadApkEntryBytes(const std::string &entryPath, std::vector<unsigned char> &outBytes, size_t maxBytes = 512 * 1024);
std::vector<BinaryStringHit> ScanBinaryStrings(const std::string &query, bool caseSensitive,
                                               bool uniqueOnly, size_t maxResults = 500,
                                               int minLen = 5);

bool DumpEngine(const std::string &outDir, const std::string &libName, bool alsoJson, bool includeAssets,
                std::function<void(const DumpProgress &)> progressCb = nullptr,
                std::string *outHeaderPath = nullptr, std::string *outJsonPath = nullptr);

void DrawToolsTab();
void DrawDumperTab();
void DrawNativeDumpCard();
void DrawStringsTab();
} // namespace NativeEngine
