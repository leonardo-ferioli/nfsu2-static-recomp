#include "platform/std/std_platform.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__linux__)
#include <fstream>
#include <sched.h>
#include <string>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace nfsu2::platform::stdlib {
namespace {

struct ThreadRecord {
    std::thread thread;
    std::atomic<int32_t> exit_code{0};
    std::atomic<int32_t> tid{0};        // Linux/Android: the kernel's id of the thread, set by the thread when it starts
    std::atomic<int32_t> priority{0};   // the priority asked for (ThreadPriority), applied by the thread itself if it had not started yet
};

#if defined(__linux__)
// Linux / Android: a thread priority is the thread's nice value, and above normal it also asks for the fastest cores. On a phone the game's audio thread
// (SetThreadPriority above normal, as on Windows) otherwise ran on the little cores and the main thread waited for it every frame in the game's sound
// update (about 7% of the main thread). Without the right to lower its nice value (a desktop Linux user) the call simply fails.
uint64_t fastest_cores_mask() {
    static const uint64_t mask = [] {
        long best = 0;
        long freq[64] = {};
        const long n = std::min<long>(64, sysconf(_SC_NPROCESSORS_CONF));
        for (long i = 0; i < n; ++i) {
            std::ifstream f("/sys/devices/system/cpu/cpu" + std::to_string(i) + "/cpufreq/cpuinfo_max_freq");
            if (f >> freq[i]) best = std::max(best, freq[i]);
        }
        uint64_t m = 0, all = 0;
        for (long i = 0; i < n; ++i) { all |= 1ull << i; if (best && freq[i] == best) m |= 1ull << i; }
        return m == all ? 0 : m;   // every core alike (or unknown): no preference
    }();
    return mask;
}
void apply_linux_priority(int32_t tid, int32_t priority) {
    static const int nice_of[] = {10, 5, 0, -4, -10};   // lowest .. highest
    setpriority(PRIO_PROCESS, id_t(tid), nice_of[std::clamp(priority, -2, 2) + 2]);
    if (const uint64_t m = fastest_cores_mask()) {   // above normal: the fastest cores; otherwise any core again
        cpu_set_t set;
        CPU_ZERO(&set);
        const long n = std::min<long>(64, sysconf(_SC_NPROCESSORS_CONF));
        for (int i = 0; i < n; ++i) if (priority <= 0 || (m >> i & 1)) CPU_SET(i, &set);
        sched_setaffinity(pid_t(tid), sizeof set, &set);
    }
}
#endif

struct MutexRecord {
    std::recursive_mutex plain_recursive;
    std::mutex plain;
    bool recursive = false;
};

struct SemaphoreRecord {
    std::mutex m;
    std::condition_variable cv;
    uint32_t value = 0;
};

// A timer of the single timer service thread (one thread for all of them, as the system's multimedia timer has): a thread per timer, never joined when
// the game let a one-shot timer expire without destroying it, kept its stack mapped; a phone's process created about 200 such threads a second and
// reached the kernel's limit of mappings within minutes.
struct TimerRecord {
    std::function<void()> callback;
    std::chrono::steady_clock::time_point due;
    std::chrono::nanoseconds period{0};   // 0: one shot (removed once it has fired)
    bool cancelled = false;
    bool running = false;                 // its callback is running on the service thread
};

std::atomic<uint64_t> g_next_thread_id{1};
uint64_t thread_id_of_this() {
    thread_local const uint64_t id = g_next_thread_id.fetch_add(1);
    return id;
}

class StdThreads final : public Threads {
public:
    ~StdThreads() override {   // a thread nobody joined must not terminate the process when the table goes away
        for (auto& entry : threads_) if (entry.second->thread.joinable()) entry.second->thread.detach();
        {
            std::lock_guard lock(tm_);
            stop_ = true;
            for (auto& entry : timers_) entry.second->cancelled = true;
        }
        tcv_.notify_all();
        if (service_.joinable()) service_.join();
    }
    Result<ThreadHandle> create_thread(const ThreadDesc& desc, std::function<int32_t()> body) override {
        auto record = std::make_shared<ThreadRecord>();
        const uint32_t id = new_id();
        {
            std::lock_guard lock(m_);
            threads_[id] = record;
        }
        record->priority = int32_t(desc.priority);
        record->thread = std::thread([record, body = std::move(body)] {
#if defined(__linux__)
            record->tid = int32_t(syscall(SYS_gettid));
            if (const int32_t p = record->priority.load()) apply_linux_priority(record->tid, p);
#endif
            record->exit_code = body();
        });
        apply_priority(*record, desc.priority);
        if (desc.affinity_mask) apply_affinity(*record, desc.affinity_mask);
        return {Status::ok, ThreadHandle{id}};
    }
    Status join(ThreadHandle handle, int32_t* exit_code) override {
        auto record = take_thread(handle.value);
        if (!record) return Status::invalid_argument;
        if (record->thread.joinable()) record->thread.join();
        if (exit_code) *exit_code = record->exit_code;
        return Status::ok;
    }
    Status detach(ThreadHandle handle) override {
        auto record = take_thread(handle.value);
        if (!record) return Status::invalid_argument;
        if (record->thread.joinable()) record->thread.detach();   // the thread keeps its record alive through the shared_ptr it captured
        return Status::ok;
    }
    uint64_t current_thread_id() override { return thread_id_of_this(); }
    void yield() override { std::this_thread::yield(); }
    Status set_priority(ThreadHandle handle, ThreadPriority priority) override {
        std::shared_ptr<ThreadRecord> record = find_thread(handle.value);
        if (!record) return Status::invalid_argument;
        return apply_priority(*record, priority);
    }
    Status set_affinity(ThreadHandle handle, uint64_t mask) override {
        std::shared_ptr<ThreadRecord> record = find_thread(handle.value);
        if (!record) return Status::invalid_argument;
        return apply_affinity(*record, mask);
    }

    Result<MutexHandle> mutex_create(bool recursive) override {
        auto record = std::make_shared<MutexRecord>();
        record->recursive = recursive;
        const uint32_t id = new_id();
        std::lock_guard lock(m_);
        mutexes_[id] = record;
        return {Status::ok, MutexHandle{id}};
    }
    void mutex_destroy(MutexHandle h) override { std::lock_guard lock(m_); mutexes_.erase(h.value); }
    void mutex_lock(MutexHandle h) override { if (auto r = mutex_of(h.value)) { if (r->recursive) r->plain_recursive.lock(); else r->plain.lock(); } }
    bool mutex_trylock(MutexHandle h) override { auto r = mutex_of(h.value); return r && (r->recursive ? r->plain_recursive.try_lock() : r->plain.try_lock()); }
    void mutex_unlock(MutexHandle h) override { if (auto r = mutex_of(h.value)) { if (r->recursive) r->plain_recursive.unlock(); else r->plain.unlock(); } }

    Result<CondHandle> cond_create() override {
        auto record = std::make_shared<std::condition_variable_any>();
        const uint32_t id = new_id();
        std::lock_guard lock(m_);
        conds_[id] = record;
        return {Status::ok, CondHandle{id}};
    }
    void cond_destroy(CondHandle h) override { std::lock_guard lock(m_); conds_.erase(h.value); }
    Status cond_wait(CondHandle c, MutexHandle mh, int64_t timeout_ns) override {
        std::shared_ptr<std::condition_variable_any> cv;
        std::shared_ptr<MutexRecord> mx;
        {
            std::lock_guard lock(m_);
            auto ci = conds_.find(c.value);
            auto mi = mutexes_.find(mh.value);
            if (ci == conds_.end() || mi == mutexes_.end()) return Status::invalid_argument;
            cv = ci->second;
            mx = mi->second;
        }
        auto wait = [&](auto& lockable) {
            if (timeout_ns < 0) { cv->wait(lockable); return Status::ok; }
            return cv->wait_for(lockable, std::chrono::nanoseconds(timeout_ns)) == std::cv_status::timeout ? Status::timed_out : Status::ok;
        };
        return mx->recursive ? wait(mx->plain_recursive) : wait(mx->plain);
    }
    void cond_signal(CondHandle h) override { if (auto c = cond_of(h.value)) c->notify_one(); }
    void cond_broadcast(CondHandle h) override { if (auto c = cond_of(h.value)) c->notify_all(); }

    Result<SemaphoreHandle> semaphore_create(uint32_t initial) override {
        auto record = std::make_shared<SemaphoreRecord>();
        record->value = initial;
        const uint32_t id = new_id();
        std::lock_guard lock(m_);
        semaphores_[id] = record;
        return {Status::ok, SemaphoreHandle{id}};
    }
    void semaphore_destroy(SemaphoreHandle h) override { std::lock_guard lock(m_); semaphores_.erase(h.value); }
    Status semaphore_wait(SemaphoreHandle h, int64_t timeout_ns) override {
        std::shared_ptr<SemaphoreRecord> s;
        {
            std::lock_guard lock(m_);
            auto it = semaphores_.find(h.value);
            if (it == semaphores_.end()) return Status::invalid_argument;
            s = it->second;
        }
        std::unique_lock lock(s->m);
        auto ready = [&] { return s->value > 0; };
        if (timeout_ns < 0) s->cv.wait(lock, ready);
        else if (!s->cv.wait_for(lock, std::chrono::nanoseconds(timeout_ns), ready)) return Status::timed_out;
        --s->value;
        return Status::ok;
    }
    void semaphore_post(SemaphoreHandle h) override {
        std::shared_ptr<SemaphoreRecord> s;
        {
            std::lock_guard lock(m_);
            auto it = semaphores_.find(h.value);
            if (it == semaphores_.end()) return;
            s = it->second;
        }
        { std::lock_guard lock(s->m); ++s->value; }
        s->cv.notify_one();
    }

    Result<TlsHandle> tls_create() override { return {Status::ok, TlsHandle{new_id()}}; }
    void tls_destroy(TlsHandle h) override { values().erase(h.value); }
    void* tls_get(TlsHandle h) override { auto& v = values(); auto it = v.find(h.value); return it == v.end() ? nullptr : it->second; }
    Status tls_set(TlsHandle h, void* value) override { values()[h.value] = value; return Status::ok; }

    Result<TimerHandle> timer_create(int64_t delay_ns, int64_t period_ns, std::function<void()> callback) override {
        auto record = std::make_shared<TimerRecord>();
        record->callback = std::move(callback);
        record->due = std::chrono::steady_clock::now() + std::chrono::nanoseconds(std::max<int64_t>(delay_ns, 0));
        record->period = std::chrono::nanoseconds(std::max<int64_t>(period_ns, 0));
        const uint32_t id = new_id();
        {
            std::lock_guard lock(tm_);
            timers_[id] = std::move(record);
            if (!service_.joinable()) service_ = std::thread([this] { serve_timers(); });
        }
        tcv_.notify_all();
        return {Status::ok, TimerHandle{id}};
    }
    void timer_cancel(TimerHandle h) override {
        {
            std::lock_guard lock(tm_);
            auto it = timers_.find(h.value);
            if (it == timers_.end()) return;
            it->second->cancelled = true;
        }
        tcv_.notify_all();
    }
    void timer_destroy(TimerHandle h) override {
        std::unique_lock lock(tm_);
        auto it = timers_.find(h.value);
        if (it == timers_.end()) return;   // a one-shot timer that has fired is gone already
        std::shared_ptr<TimerRecord> t = it->second;
        timers_.erase(it);
        t->cancelled = true;
        tcv_.notify_all();
        // Returns once its callback is not running (TIME_KILL_SYNCHRONOUS), unless called from that callback (the service thread itself).
        if (std::this_thread::get_id() != service_id_) tcv_.wait(lock, [&] { return !t->running; });
    }

private:
    // The timer service thread: fires the earliest due timer, one callback at a time; a periodic timer keeps its cadence (it catches up at most one period).
    void serve_timers() {
#if defined(__linux__)
        setpriority(PRIO_PROCESS, id_t(syscall(SYS_gettid)), -10);   // as the system's multimedia timer thread (time critical): callbacks on time
#endif
        std::unique_lock lock(tm_);
        service_id_ = std::this_thread::get_id();
        while (!stop_) {
            auto next = timers_.end();
            for (auto it = timers_.begin(); it != timers_.end(); ++it)
                if (!it->second->cancelled && (next == timers_.end() || it->second->due < next->second->due)) next = it;
            if (next == timers_.end()) { tcv_.wait(lock); continue; }
            const auto now = std::chrono::steady_clock::now();
            if (next->second->due > now) { tcv_.wait_until(lock, next->second->due); continue; }
            const uint32_t id = next->first;
            std::shared_ptr<TimerRecord> t = next->second;
            t->running = true;
            lock.unlock();
            t->callback();
            lock.lock();
            t->running = false;
            if (t->period.count() > 0 && !t->cancelled) {
                t->due += t->period;
                if (t->due < now) t->due = now + t->period;
            } else if (auto it = timers_.find(id); it != timers_.end() && it->second == t) {
                timers_.erase(it);   // a one-shot timer: nothing of it is left once it has fired
            }
            tcv_.notify_all();
        }
    }
    uint32_t new_id() { return next_.fetch_add(1); }
    std::shared_ptr<ThreadRecord> find_thread(uint32_t id) { std::lock_guard lock(m_); auto it = threads_.find(id); return it == threads_.end() ? nullptr : it->second; }
    std::shared_ptr<ThreadRecord> take_thread(uint32_t id) { std::lock_guard lock(m_); auto it = threads_.find(id); if (it == threads_.end()) return nullptr; auto r = it->second; threads_.erase(it); return r; }
    std::shared_ptr<MutexRecord> mutex_of(uint32_t id) { std::lock_guard lock(m_); auto it = mutexes_.find(id); return it == mutexes_.end() ? nullptr : it->second; }
    std::shared_ptr<std::condition_variable_any> cond_of(uint32_t id) { std::lock_guard lock(m_); auto it = conds_.find(id); return it == conds_.end() ? nullptr : it->second; }
    static std::unordered_map<uint32_t, void*>& values() { thread_local std::unordered_map<uint32_t, void*> v; return v; }

    static Status apply_priority(ThreadRecord& record, ThreadPriority priority) {
#if defined(_WIN32)
        static const int levels[] = {THREAD_PRIORITY_LOWEST, THREAD_PRIORITY_BELOW_NORMAL, THREAD_PRIORITY_NORMAL, THREAD_PRIORITY_ABOVE_NORMAL, THREAD_PRIORITY_HIGHEST};
        return SetThreadPriority(HANDLE(record.thread.native_handle()), levels[int(priority) + 2]) ? Status::ok : Status::unsupported;
#elif defined(__linux__)
        record.priority = int32_t(priority);
        if (const int32_t tid = record.tid.load()) apply_linux_priority(tid, int32_t(priority));   // else the thread applies it when it starts
        return Status::ok;
#else
        (void)record; (void)priority;
        return Status::unsupported;
#endif
    }
    static Status apply_affinity(ThreadRecord& record, uint64_t mask) {
#if defined(_WIN32)
        return SetThreadAffinityMask(HANDLE(record.thread.native_handle()), DWORD_PTR(mask)) ? Status::ok : Status::unsupported;
#else
        (void)record; (void)mask;
        return Status::unsupported;
#endif
    }

    std::mutex m_;
    std::atomic<uint32_t> next_{1};
    std::map<uint32_t, std::shared_ptr<ThreadRecord>> threads_;
    std::map<uint32_t, std::shared_ptr<MutexRecord>> mutexes_;
    std::map<uint32_t, std::shared_ptr<std::condition_variable_any>> conds_;
    std::map<uint32_t, std::shared_ptr<SemaphoreRecord>> semaphores_;
    std::mutex tm_;                                    // the timers and the service thread
    std::condition_variable tcv_;
    std::map<uint32_t, std::shared_ptr<TimerRecord>> timers_;
    std::thread service_;
    std::thread::id service_id_;
    bool stop_ = false;
};
}  // namespace

std::unique_ptr<Threads> make_threads() { return std::make_unique<StdThreads>(); }
}  // namespace nfsu2::platform::stdlib
