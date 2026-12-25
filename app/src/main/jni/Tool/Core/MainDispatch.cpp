#include "Dobby/include/dobby.h"
#include "Il2cpp/Il2cpp.h"
#include "Internal.h"
#include "Tool/FieldPatches.h"
#include "Tool/ReferenceFeatures.h"
#include <condition_variable>
#include <deque>
#include <memory>

namespace Core
{
namespace
{
struct Job
{
    std::function<Json()> work;
    std::mutex mutex;
    std::condition_variable cv;
    bool started = false, done = false, abandoned = false;
    Json result;
};
std::mutex queueMutex;
std::deque<std::shared_ptr<Job>> queue;
using Exec = void (*)(void *, const MethodInfo *);
std::atomic<Exec> original{nullptr};
std::atomic<bool> installing{false}, available{false};
void Hook(void *self, const MethodInfo *method)
{
    auto call = original.load(std::memory_order_acquire);
    while (!call && installing.load(std::memory_order_acquire))
    {
        std::this_thread::yield();
        call = original.load(std::memory_order_acquire);
    }
    if (call)
        call(self, method);
    FieldPatches::Tick();
    ReferenceUI::TickEspOnMain();
    std::shared_ptr<Job> job;
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        if (!queue.empty())
        {
            job = queue.front();
            queue.pop_front();
        }
    }
    if (!job)
        return;
    {
        std::lock_guard<std::mutex> lock(job->mutex);
        if (job->abandoned)
            return;
        job->started = true;
    }
    Json result;
    try
    {
        result = job->work();
    }
    catch (const std::exception &ex)
    {
        result = {{"error", ex.what()}};
    }
    catch (...)
    {
        result = {{"error", "Native tool raised an exception."}};
    }
    {
        std::lock_guard<std::mutex> lock(job->mutex);
        job->result = std::move(result);
        job->done = true;
    }
    job->cv.notify_all();
}
} // namespace
void InitializeRuntime()
{
    if (!Il2cpp::IsDumperReady())
        return;
    auto klass = Il2cpp::FindClass("UnityEngine.UnitySynchronizationContext");
    auto method = klass ? Il2cpp::GetClassMethod(klass, "Exec", 0) : nullptr;
    if (!method || !method->methodPointer)
    {
        Log("Unity main-thread dispatcher unavailable; state tools will return errors.");
        return;
    }
    installing.store(true, std::memory_order_release);
    void *trampoline = nullptr;
    int status = DobbyHook(method->methodPointer, reinterpret_cast<void *>(Hook), &trampoline);
    original.store(reinterpret_cast<Exec>(trampoline), std::memory_order_release);
    installing.store(false, std::memory_order_release);
    available = status == 0 && trampoline;
    Log(available ? "Unity main-thread dispatcher installed."
                  : "Unity dispatcher hook failed; state tools disabled.");
}
Json OnMain(const std::function<Json()> &work, std::atomic<bool> &cancel)
{
    if (cancel)
        return {{"error", "Stopped before dispatch."}};
    if (!available)
        return {{"error", "Unity main-thread dispatcher is unavailable."}};
    Il2cpp::RuntimeThreadLease::Pause waitingThread;
    std::unique_lock<std::recursive_mutex> runtimeLock(Il2cpp::RenderRuntimeMutex());
    auto finish = [&](Json result) -> Json {
        if (!waitingThread.Resume()) return {{"error", "IL2CPP reattachment failed after dispatch."}};
        return result;
    };
    auto job = std::make_shared<Job>();
    job->work = work;
    bool queueFull = false;
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        queueFull = queue.size() >= 16;
        if (!queueFull) queue.push_back(job);
    }
    if (queueFull) return finish({{"error", "Main-thread queue is full."}});
    auto deadline = Clock::now() + std::chrono::seconds(5);
    std::unique_lock<std::mutex> lock(job->mutex);
    while (!job->done)
    {
        if (!job->started && (cancel || Clock::now() >= deadline))
        {
            job->abandoned = true;
            lock.unlock();
            {
                std::lock_guard<std::mutex> queueLock(queueMutex);
                for (auto it = queue.begin(); it != queue.end(); ++it)
                    if (*it == job) { queue.erase(it); break; }
            }
            return finish({{"error", "Main-thread dispatch cancelled or timed out before execution."}});
        }
        // A managed method already executing cannot be killed safely.
        job->cv.wait_for(lock, std::chrono::milliseconds(50));
    }
    Json result = std::move(job->result);
    lock.unlock();
    return finish(std::move(result));
}
} // namespace Core
