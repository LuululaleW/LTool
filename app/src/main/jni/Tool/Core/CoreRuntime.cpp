// app/src/main/jni/Tool/Core/CoreRuntime.cpp
#include "Il2cpp/Il2cpp.h"
#include "Internal.h"
#include "Native.h"
#include "Tool/NativeEngine.h"
#include "Tool/Core/UnrealTools.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

extern Il2CppGCHandle (*il2cpp_gchandle_new)(Il2CppObject *, bool);
extern void (*il2cpp_gchandle_free)(Il2CppGCHandle);
extern Il2CppObject *(*il2cpp_gchandle_get_target)(Il2CppGCHandle);
extern bool (*il2cpp_class_is_assignable_from)(Il2CppClass *, Il2CppClass *);
extern int32_t (*il2cpp_string_length)(Il2CppString *);

namespace Core
{
std::string PrivateDirectory()
{
    std::string pkg = Il2cpp::getPackageName();
    if (pkg.empty() || pkg == "unknown_package_name")
        pkg = NativeEngine::PackageName();
    if (pkg.empty() || pkg == "unknown_package_name")
        return {};
    std::string base = "/data/data/" + pkg + "/files";
    struct stat st{};
    if (stat(base.c_str(), &st) != 0)
    {
        std::string alt = "/data/user/0/" + pkg + "/files";
        if (stat(alt.c_str(), &st) == 0)
            base = alt;
    }
    std::string dir = base + "/libtool";
    mkdir(dir.c_str(), 0755);
    return dir;
}

State &Shared()
{
    static State state;
    static std::once_flag once;
    std::call_once(once, []() {
        state.storage = PrivateDirectory();
        state.ready.store(true, std::memory_order_release);
    });
    return state;
}

Json Parse(const std::string &text)
{
    if (text.empty())
        return Json::object();
    return Json::parse(text);
}

void Log(const std::string &)
{
}

void SetGraphRename(uintptr_t, const std::string &)
{
}

std::string GetGraphRename(uintptr_t)
{
    return {};
}

namespace Native
{
std::string Name(Il2CppClass *c)
{
    auto space = Il2cpp::GetClassNamespace(c);
    return (space && *space ? std::string(space) + "." : "") + Il2cpp::GetClassName(c);
}

Il2CppClass *Class(const Json &args)
{
    auto wanted = args.at("class").get<std::string>();
    auto image = args.value("image", "");
    Il2CppClass *found = nullptr;
    for (auto img : Il2cpp::GetImages())
    {
        if (!image.empty() && image != Il2cpp::GetImageName(img))
            continue;
        for (auto c : Il2cpp::GetClasses(img))
            if (Name(c) == wanted)
            {
                if (found && found != c)
                    throw std::runtime_error("Class is ambiguous; specify image.");
                found = c;
            }
    }
    if (!found)
        throw std::runtime_error("Class not found. Use find_classes.");
    return found;
}

std::string Hex(uintptr_t address)
{
    std::ostringstream out;
    out << "0x" << std::hex << address;
    return out.str();
}

static std::map<uint64_t, Il2CppGCHandle> objects;
static uint64_t nextObject =
    ((static_cast<uint64_t>(Clock::now().time_since_epoch().count()) ^ static_cast<uint64_t>(getpid())) &
     0xffffffffULL)
        << 20 |
    1;

Json Root(Il2CppObject *object)
{
    if (!object)
        return nullptr;
    if (!il2cpp_gchandle_new || !il2cpp_gchandle_get_target || !il2cpp_gchandle_free)
        throw std::runtime_error("GC handle APIs unavailable.");
    for (const auto &entry : objects)
        if (il2cpp_gchandle_get_target(entry.second) == object)
            return {{"object_id", entry.first}, {"class", Name(Il2cpp::GetObjectClass(object))}};
    auto handle = il2cpp_gchandle_new(object, false);
    if (!handle)
        throw std::runtime_error("Could not root object.");
    auto id = nextObject++;
    objects[id] = handle;
    return {{"object_id", id}, {"class", Name(Il2cpp::GetObjectClass(object))}};
}

Il2CppObject *Object(const Json &args, Il2CppClass *klass)
{
    auto supplied = args.at("object_id");
    if (!supplied.is_number_unsigned() && !(supplied.is_number_integer() && supplied.get<int64_t>() > 0))
        throw std::runtime_error("Object ID must be a positive integer.");
    auto id = supplied.get<uint64_t>();
    auto it = objects.find(id);
    if (it == objects.end())
        throw std::runtime_error("Unknown object ID. Find objects again.");
    auto object = il2cpp_gchandle_get_target(it->second);
    if (!object)
        throw std::runtime_error("Object no longer available.");
    if (!il2cpp_class_is_assignable_from ||
        !il2cpp_class_is_assignable_from(klass, Il2cpp::GetObjectClass(object)))
        throw std::runtime_error("Object has an incompatible class.");
    return object;
}

std::string ObjectLabel(Il2CppObject *obj, Il2CppClass *fallback)
{
    if (!obj)
        return {};
    auto *actual = Il2cpp::GetObjectClass(obj);
    std::string label = actual ? Name(actual) : (fallback ? Name(fallback) : std::string("Object"));
    if (auto *uObj = Il2cpp::FindClass("UnityEngine.Object"))
    {
        if (actual && (actual == uObj || Il2cpp::IsClassParentOf(actual, uObj)))
        {
            if (auto *getName = Il2cpp::GetClassMethod(uObj, "get_name", 0))
            {
                Il2CppException *exc = nullptr;
                auto *res = Il2cpp::RuntimeInvoke(getName, obj, nullptr, &exc);
                auto *name = static_cast<Il2CppString *>(res);
                if (!exc && name && il2cpp_string_length && il2cpp_string_length(name) <= 1024)
                {
                    std::string n = name->to_string();
                    if (!n.empty())
                        label = n + " (" + label + ")";
                }
            }
        }
    }
    return label;
}

namespace
{
uintptr_t UntagPointer(uintptr_t address)
{
#if defined(__aarch64__)
    return address & 0x00FFFFFFFFFFFFFFULL;
#else
    return address;
#endif
}

struct ThreadReadPipe
{
    int fds[2]{-1, -1};
    ~ThreadReadPipe() { Reset(); }
    void Reset()
    {
        if (fds[0] >= 0) { close(fds[0]); fds[0] = -1; }
        if (fds[1] >= 0) { close(fds[1]); fds[1] = -1; }
    }
    bool EnsureOpen()
    {
        if (fds[0] >= 0 && fds[1] >= 0) return true;
        Reset();
        if (pipe2(fds, O_CLOEXEC | O_NONBLOCK) == 0) return true;
        fds[0] = fds[1] = -1;
        return false;
    }
    bool TryRead(uintptr_t rawAddress, uintptr_t untaggedAddress, void *data, size_t size)
    {
        if (!EnsureOpen()) return false;
        auto *out = static_cast<uint8_t *>(data);
        size_t done = 0;
        constexpr size_t kChunk = 4096;
        while (done < size)
        {
            const size_t chunk = std::min(size - done, kChunk);
            const uintptr_t curRaw = rawAddress + done;
            const uintptr_t curUntagged = untaggedAddress + done;
            ssize_t w = -1;
            do {
                w = write(fds[1], reinterpret_cast<const void *>(curRaw), chunk);
            } while (w < 0 && errno == EINTR);
            if (w < 0 && errno == EFAULT && curUntagged != curRaw)
            {
                do {
                    w = write(fds[1], reinterpret_cast<const void *>(curUntagged), chunk);
                } while (w < 0 && errno == EINTR);
            }
            if (w <= 0)
            {
                if (w < 0 && (errno == EBADF || errno == EPIPE || errno == EINVAL))
                    Reset();
                return false;
            }
            size_t drained = 0;
            while (drained < static_cast<size_t>(w))
            {
                ssize_t r = -1;
                do {
                    r = read(fds[0], out + done + drained, static_cast<size_t>(w) - drained);
                } while (r < 0 && errno == EINTR);
                if (r <= 0)
                {
                    Reset();
                    return false;
                }
                drained += static_cast<size_t>(r);
            }
            if (static_cast<size_t>(w) != chunk)
                return false;
            done += chunk;
        }
        return true;
    }
};
} // namespace

bool Read(uintptr_t address, void *data, size_t size)
{
    if (size == 0)
        return true;
    if (!data)
        return false;
    const uintptr_t rawAddress = address;
    const uintptr_t untagged = UntagPointer(address);
    if (untagged < 0x10000 || untagged > UINTPTR_MAX - size)
        return false;
    thread_local ThreadReadPipe readPipe;
    if (readPipe.EnsureOpen())
        return readPipe.TryRead(rawAddress, untagged, data, size);
    int fd = open("/proc/self/mem", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    auto count = pread(fd, data, size, static_cast<off_t>(untagged));
    close(fd);
    return count == static_cast<ssize_t>(size);
}

int Protection(uintptr_t address, size_t size)
{
    address = UntagPointer(address);
    if (address > UINTPTR_MAX - size)
        return -1;
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line))
    {
        unsigned long start, end;
        char rights[5] = {};
        if (sscanf(line.c_str(), "%lx-%lx %4s", &start, &end, rights) == 3 && rights[0] == 'r' &&
            address >= start && address + size <= end)
            return PROT_READ | (rights[1] == 'w' ? PROT_WRITE : 0) | (rights[2] == 'x' ? PROT_EXEC : 0);
    }
    return -1;
}

bool Write(uintptr_t address, const std::vector<unsigned char> &bytes, int finalProtection)
{
    long page = sysconf(_SC_PAGESIZE);
    if (page <= 0 || Protection(address, bytes.size()) < 0)
        return false;
    auto start = address / static_cast<uintptr_t>(page) * page;
    auto end = (address + bytes.size() + page - 1) / static_cast<uintptr_t>(page) * page;
    if (end < start ||
        mprotect(reinterpret_cast<void *>(start), end - start, finalProtection | PROT_WRITE) != 0)
        return false;
    std::memcpy(reinterpret_cast<void *>(address), bytes.data(), bytes.size());
    __builtin___clear_cache(reinterpret_cast<char *>(address),
                            reinterpret_cast<char *>(address + bytes.size()));
    return mprotect(reinterpret_cast<void *>(start), end - start, finalProtection) == 0;
}
} // namespace Native

Json Execute(const std::string &name, const Json &args, const Config &config, std::atomic<bool> &cancel)
{
    if (name == "read_field")
    {
        return OnMain([&]() -> Json {
            auto *klass = Native::Class(args);
            auto fieldName = args.at("field").get<std::string>();
            auto *field = klass->getField(fieldName.c_str());
            if (!field)
                throw std::runtime_error("Field not found: " + fieldName);
            Il2CppObject *obj = nullptr;
            if (!(Il2cpp::GetFieldFlags(field) & 0x10))
                obj = Native::Object(args, klass);
            return {{"field", fieldName}, {"value", Native::FieldValue(field, obj)}};
        }, cancel);
    }
    if (name == "write_field")
    {
        return OnMain([&]() -> Json {
            auto *klass = Native::Class(args);
            auto fieldName = args.at("field").get<std::string>();
            auto *field = klass->getField(fieldName.c_str());
            if (!field)
                throw std::runtime_error("Field not found: " + fieldName);
            Il2CppObject *obj = nullptr;
            if (!(Il2cpp::GetFieldFlags(field) & 0x10))
                obj = Native::Object(args, klass);
            Native::FieldWriter(field, args.at("value"))(obj);
            return {{"ok", true}, {"field", fieldName}, {"value", Native::FieldValue(field, obj)}};
        }, cancel);
    }
    if (name == "trace_method" || name == "hook_method" || name == "trace_status" ||
        name == "untrace_method" || name == "patch_method" || name == "patch_status" ||
        name == "restore_patch" || name == "restore_all")
    {
        return OnMain([&]() { return TraceTool(name, args, config.manualActions); }, cancel);
    }
    if (IsNativeBinTool(name))
        return NativeBinTool(name, args, cancel);
    if (Unreal::IsUnrealTool(name))
        return Unreal::ExecuteUnrealTool(name, args, config, cancel);
    if (name == "run_lua" || name == "lua_probe")
        return Lua(args.at("code").get<std::string>(), name == "lua_probe", config, cancel);
    return {{"error", "Feature disabled in LibTool Classic: " + name}};
}
} // namespace Core
