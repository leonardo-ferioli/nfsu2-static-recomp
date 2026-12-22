// dbgwatch: runs a program under the Windows debug API and puts a hardware write watchpoint on guest addresses of the 64-bit port's
// arena (base 0x100000000) in every thread except the first one. Every trap writes a line with the time, the thread, the host rip and
// the watched words; an access violation dumps the rip of every thread. Diagnostic tool for the audio crash; no game data.
//   dbgwatch <logfile> <seconds> <guest address hex>[,<guest address hex>...] -- <program> [args]
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

static const uint64_t kArena = 0x100000000ull;
static int stackTraps = 0, stackEvery = 0;

static std::string quote(const std::string& s) { return "\"" + s + "\""; }

int main(int argc, char** argv) {
    if (argc < 6) { std::fprintf(stderr, "usage\n"); return 2; }
    FILE* log = std::fopen(argv[1], "w");
    double limit = std::atof(argv[2]);
    std::vector<uint64_t> watch;
    {
        std::string a = argv[3];
        size_t p = 0;
        while (p < a.size()) {
            size_t q = a.find(',', p);
            if (q == std::string::npos) q = a.size();
            watch.push_back(kArena + std::strtoull(a.substr(p, q - p).c_str(), nullptr, 16));
            p = q + 1;
        }
    }
    if (const char* e = std::getenv("DBGWATCH_STACK_FIRST")) stackTraps = std::atoi(e);
    if (const char* e = std::getenv("DBGWATCH_STACK_EVERY")) stackEvery = std::atoi(e);
    int prog = 5;
    std::string cmd;
    for (int i = prog; i < argc; ++i) { if (i > prog) cmd += " "; cmd += quote(argv[i]); }
    STARTUPINFOA si{}; si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    std::vector<char> cl(cmd.begin(), cmd.end()); cl.push_back(0);
    if (!CreateProcessA(argv[prog], cl.data(), nullptr, nullptr, FALSE, DEBUG_ONLY_THIS_PROCESS, nullptr, nullptr, &si, &pi)) {
        std::fprintf(log, "CreateProcess failed %lu\n", GetLastError()); return 3;
    }
    LARGE_INTEGER f, t0; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    auto now_ms = [&] { LARGE_INTEGER t; QueryPerformanceCounter(&t); return double(t.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart); };
    std::map<DWORD, HANDLE> threads;
    DWORD mainTid = pi.dwThreadId;
    threads[mainTid] = pi.hThread;
    std::fprintf(log, "%9.3f process %lu main thread %lu\n", now_ms(), pi.dwProcessId, mainTid);
    auto arm = [&](HANDLE h) {
        CONTEXT c{}; c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
        SuspendThread(h);
        GetThreadContext(h, &c);
        DWORD64 dr7 = 0;
        for (size_t i = 0; i < watch.size() && i < 4; ++i) {
            (&c.Dr0)[i] = watch[i];
            dr7 |= (1ull << (i * 2)) | (1ull << (16 + i * 4)) /* write */ | (3ull << (18 + i * 4)) /* 4 bytes */;
        }
        c.Dr7 = dr7; c.Dr6 = 0;
        BOOL ok = SetThreadContext(h, &c);
        ResumeThread(h);
        return ok;
    };
    auto rd = [&](uint64_t a) { uint32_t v = 0; SIZE_T n; ReadProcessMemory(pi.hProcess, (LPCVOID)a, &v, 4, &n); return v; };
    auto guest_stack = [&](const CONTEXT& c) {
        // the guest ESP is in one of the host registers: print every register that points at a stack of return addresses
        const DWORD64 regs[16] = {c.Rax, c.Rcx, c.Rdx, c.Rbx, c.Rsp, c.Rbp, c.Rsi, c.Rdi, c.R8, c.R9, c.R10, c.R11, c.R12, c.R13, c.R14, c.R15};
        static const char* names[16] = {"rax","rcx","rdx","rbx","rsp","rbp","rsi","rdi","r8","r9","r10","r11","r12","r13","r14","r15"};
        for (int i = 0; i < 16; ++i) {
            uint32_t v = (uint32_t)regs[i];
            if (i == 4 || v < 0x10000 || (v & 3)) continue;
            uint32_t buf[96]; SIZE_T n = 0;
            if (!ReadProcessMemory(pi.hProcess, (LPCVOID)(kArena + v), buf, sizeof buf, &n) || n < sizeof buf) continue;
            int hits = 0; std::string line;
            for (int k = 0; k < 96; ++k) {
                uint32_t x = buf[k];
                if (x >= 0x401005 && x < 0x783000) {
                    uint8_t op[5]; SIZE_T m = 0;
                    if (ReadProcessMemory(pi.hProcess, (LPCVOID)(kArena + x - 5), op, 5, &m) && m == 5 && (op[0] == 0xE8)) { char t[32]; std::snprintf(t, sizeof t, " +%d:%x", k * 4, x); line += t; ++hits; }
                }
            }
            if (hits >= 2) std::fprintf(log, "          %s=%x stack:%s\n", names[i], v, line.c_str());
        }
    };
    int traps = 0;
    bool done = false;
    DEBUG_EVENT ev;
    while (!done) {
        if (now_ms() > limit * 1000.0) { std::fprintf(log, "%9.3f time limit, terminating (traps %d)\n", now_ms(), traps); TerminateProcess(pi.hProcess, 0); break; }
        if (!WaitForDebugEvent(&ev, 200)) continue;
        DWORD status = DBG_CONTINUE;
        switch (ev.dwDebugEventCode) {
        case CREATE_THREAD_DEBUG_EVENT: {
            threads[ev.dwThreadId] = ev.u.CreateThread.hThread;
            bool ok = arm(ev.u.CreateThread.hThread);
            std::fprintf(log, "%9.3f thread %lu created (armed %d)\n", now_ms(), ev.dwThreadId, ok);
            break; }
        case EXIT_THREAD_DEBUG_EVENT:
            std::fprintf(log, "%9.3f thread %lu exited\n", now_ms(), ev.dwThreadId);
            threads.erase(ev.dwThreadId);
            break;
        case EXIT_PROCESS_DEBUG_EVENT:
            std::fprintf(log, "%9.3f process exited code %lu (traps %d)\n", now_ms(), ev.u.ExitProcess.dwExitCode, traps);
            done = true; break;
        case EXCEPTION_DEBUG_EVENT: {
            const EXCEPTION_RECORD& er = ev.u.Exception.ExceptionRecord;
            if (er.ExceptionCode == EXCEPTION_SINGLE_STEP) {
                CONTEXT c{}; c.ContextFlags = CONTEXT_FULL | CONTEXT_DEBUG_REGISTERS;
                HANDLE h = threads[ev.dwThreadId];
                GetThreadContext(h, &c);
                ++traps;
                std::fprintf(log, "%9.3f TRAP thread %lu rip %llx dr6 %llx", now_ms(), ev.dwThreadId, (unsigned long long)c.Rip, (unsigned long long)c.Dr6);
                for (uint64_t w : watch) std::fprintf(log, " [%llx]=%08x", (unsigned long long)(w - kArena), rd(w));
                std::fprintf(log, "\n");
                if (traps <= stackTraps || (stackEvery && traps % stackEvery == 0)) guest_stack(c);
                c.Dr6 = 0; c.ContextFlags = CONTEXT_DEBUG_REGISTERS; SetThreadContext(h, &c);
                break;
            }
            if (er.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && ev.u.Exception.dwFirstChance) {
                // the game's own handling (SEH) may take it: log it, pass it on, and see whether the process survives
                std::fprintf(log, "%9.3f ACCESS VIOLATION thread %lu at %p address %llx\n", now_ms(), ev.dwThreadId, er.ExceptionAddress, (unsigned long long)er.ExceptionInformation[1]);
                status = DBG_EXCEPTION_NOT_HANDLED;
                for (auto& kv : threads) {
                    CONTEXT c{}; c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
                    if (kv.first != ev.dwThreadId) SuspendThread(kv.second);
                    GetThreadContext(kv.second, &c);
                    std::fprintf(log, "          thread %lu rip %llx rsp %llx r8 %llx\n", kv.first, (unsigned long long)c.Rip, (unsigned long long)c.Rsp, (unsigned long long)c.R8);
                }
                {
                    CONTEXT cf{}; cf.ContextFlags = CONTEXT_FULL;
                    if (GetThreadContext(threads[ev.dwThreadId], &cf)) { std::fprintf(log, "          faulting thread guest stack candidates:\n"); guest_stack(cf); }
                }
                for (auto& kv : threads) if (kv.first != ev.dwThreadId) ResumeThread(kv.second);
                break;
            }
            status = DBG_EXCEPTION_NOT_HANDLED;
            break; }
        default: break;
        }
        std::fflush(log);
        ContinueDebugEvent(ev.dwProcessId, ev.dwThreadId, status);
    }
    std::fclose(log);
    return 0;
}
