#pragma once

namespace Il2cpp::Detail {
// Only detach registrations created by this lease, never an engine-owned thread.
template <typename Api> class ThreadLease {
    using Thread = decltype(Api::Current());
    Thread owned{};
    bool ready = false;
public:
    ThreadLease() {
        if (Api::Current()) { ready = true; return; }
        if (Api::AttachReady()) {
            owned = Api::Current(); ready = owned != nullptr;
            if (ready) Api::Owner() = this;
        }
    }
    ~ThreadLease() {
        if (Api::Owner() == this) Api::Owner() = nullptr;
        if (owned) Api::Detach(owned);
    }
    explicit operator bool() const { return ready; }
    ThreadLease(const ThreadLease &) = delete;
    ThreadLease &operator=(const ThreadLease &) = delete;
    // A waiting foreign thread must not remain a GC suspension target.
    class Pause {
        ThreadLease *lease = static_cast<ThreadLease *>(Api::Owner());
        bool suspended = false;
    public:
        Pause() {
            if (lease && lease->owned) {
                Api::Detach(lease->owned); lease->owned = nullptr; suspended = true;
            }
        }
        bool Resume() {
            if (!suspended) return !lease || lease->ready;
            suspended = false;
            lease->ready = Api::AttachReady();
            lease->owned = lease->ready ? Api::Current() : nullptr;
            lease->ready = lease->owned != nullptr;
            Api::Owner() = lease;
            return lease->ready;
        }
        ~Pause() { Resume(); }
        Pause(const Pause &) = delete;
        Pause &operator=(const Pause &) = delete;
    };
};
}
