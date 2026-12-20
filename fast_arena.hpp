#pragma once
// Included last by the pages generated for an arena host (generate_fast.py --host x86_64 / aarch64), never by hand-written code.
// Every translated function there starts with NFSU2_ARENA_LOCAL: the arena base is read once into a local, and the guest memory
// accesses of the function use that local. Through the global (guest_memory.hpp to_host) the base is loaded again after every guest
// store, because a store through a byte pointer may alias any object, the global included. The base does not change while
// translated code runs (it is set when the arena is created and cleared when it is destroyed).
#include "fast.hpp"
#ifndef _WIN32
// The globals that translated code reads in every block: hidden, so that a block reaches them with adrp+ldr and not through the GOT (a
// dependent load more in the entry of every function; arm64 PIC code takes a default-visibility variable's address from the GOT even with
// -Bsymbolic). They are defined in the same shared object (speed.cpp, guest_arena.cpp: libmain.so links the translated code statically).
namespace nfsu2::guest { extern uint8_t* g_arena_base __attribute__((visibility("hidden"))); }
namespace nfsu2raw {
extern bool (*g_native_hook)(Cpu&) __attribute__((visibility("hidden")));
extern uint8_t g_speed_predict __attribute__((visibility("hidden")));
}
#endif
// -DNFSU2_SPEED_PREDICT_ALWAYS: the pages take the predictions without reading the speed layer's switch (an adrp, a load and a branch at every
// RETURN and jump-table transfer that has predictions); SpeedSettings::predict = false then has no effect on them. For builds that never turn it off.
#ifdef NFSU2_SPEED_PREDICT_ALWAYS
#define g_speed_predict 1
#endif
#ifndef NFSU2_GUEST_IDENTITY
#define NFSU2_ARENA_LOCAL [[maybe_unused]] ::nfsu2raw::u8* const AB_ = ::nfsu2::guest::g_arena_base; __builtin_assume_separate_storage(AB_, &c);
// The same local from the block's own argument (gen_regs.ARENA_ARG): the base travels from block to block in a register.
#define NFSU2_ARENA_ARG(ab) [[maybe_unused]] ::nfsu2raw::u8* const AB_ = (ab); __builtin_assume_separate_storage(AB_, &c);
#define gp(a) static_cast<void*>(AB_ + static_cast<::nfsu2raw::u32>(a))
#define m1(a) r1(gp(a))
#define m2(a) r2(gp(a))
#define m4(a) r4(gp(a))
#define m8(a) r8(gp(a))
#define s1(a, v) w1(gp(a), v)
#define s2(a, v) w2(gp(a), v)
#define s4(a, v) w4(gp(a), v)
#define s8_(a, v) w8(gp(a), v)
#else
#define NFSU2_ARENA_LOCAL
#define NFSU2_ARENA_ARG(ab)
#endif
