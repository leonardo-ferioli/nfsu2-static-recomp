#pragma once
// State and operations of translated PlayStation 2 code (tools/generate_ps2.py). Enough to run one function at a time and compare what it computes
// with the PC game's: main memory, the scratchpad, the R5900's registers and VU0's in macro mode. No graphics, sound, I/O processor or kernel: code
// that reaches them stops with a Fault that says where.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>

namespace ps2rec {
using u8=uint8_t;using u16=uint16_t;using u32=uint32_t;using u64=uint64_t;
using s8=int8_t;using s16=int16_t;using s32=int32_t;using s64=int64_t;
struct Fault:std::runtime_error{using std::runtime_error::runtime_error;};

union alignas(16) Q{u64 d[2];s64 sd[2];u32 w[4];s32 sw[4];u16 h[8];s16 sh[8];u8 b[16];s8 sb[16];};

struct Cpu{
    Q r[32]{};
    u64 lo=0,hi=0,lo1=0,hi1=0;
    u32 f[32]{};u32 acc=0;u32 fcr31=0;bool fc=false;
    u32 vf[32][4]{};u32 vacc[4]{};u32 vi[32]{};       // vi[16..]: the control registers (18 clip, 20 R, 21 I, 22 Q)
    u32 sa=0,pc=0;
    std::unique_ptr<u8[]> ram{new u8[0x2000000]()},scratch{new u8[0x4000]()};
    u64 calls=0,call_limit=0;                           // call_limit 0: none
    u32 depth=0;
    // Called before every call of a translated function; true = the call was handled (a stand-in for the console's services, or a trace).
    bool(*hook)(Cpu&,u32 target)=nullptr;
    void* user=nullptr;
    Cpu(){vf[0][3]=0x3f800000;}
};
using Fn=void(*)(Cpu&);
Fn find_function(u32 address);                        // generated: nullptr when no function has an entry there
[[noreturn]] inline void fault(const char* what,u32 at){char t[160];std::snprintf(t,sizeof(t),"%s at 0x%08x",what,at);throw Fault(t);}

// ---- memory ---------------------------------------------------------------------------------------------------------------------
inline u8* at(Cpu& c,u32 a){
    if((a>>28)==7)return c.scratch.get()+(a&0x3fff);
    const u32 p=a&0x1fffffff;
    if(p>=0x2000000)fault("access to a hardware register or outside memory, address",a);
    return c.ram.get()+p;
}
template<class T> inline T ld(Cpu& c,u32 a){T v;std::memcpy(&v,at(c,a),sizeof(T));return v;}
template<class T> inline void st(Cpu& c,u32 a,T v){std::memcpy(at(c,a),&v,sizeof(T));}
inline Q ldq(Cpu& c,u32 a){Q v;std::memcpy(&v,at(c,a&~15u),16);return v;}
inline void stq(Cpu& c,u32 a,const Q& v){std::memcpy(at(c,a&~15u),&v,16);}
inline u64 lwl(Cpu& c,u32 a,u64 old){const unsigned s=(a&3)*8;const u32 m=ld<u32>(c,a&~3u);return u64(s64(s32((u32(old)&(0x00ffffffu>>s))|(m<<(24-s)))));}
inline u64 lwr(Cpu& c,u32 a,u64 old){const unsigned s=(a&3)*8;const u32 m=ld<u32>(c,a&~3u);
    if(!s)return u64(s64(s32(m)));return (old&0xffffffff00000000ull)|((u32(old)&~(0xffffffffu>>s))|(m>>s));}
inline u64 ldl(Cpu& c,u32 a,u64 old){const unsigned s=(a&7)*8;const u64 m=ld<u64>(c,a&~7u);return (old&(0x00ffffffffffffffull>>s))|(m<<(56-s));}
inline u64 ldr(Cpu& c,u32 a,u64 old){const unsigned s=(a&7)*8;const u64 m=ld<u64>(c,a&~7u);return s?(old&~(~0ull>>s))|(m>>s):m;}
inline void swl(Cpu& c,u32 a,u32 v){const unsigned s=(a&3)*8;const u32 m=ld<u32>(c,a&~3u);st<u32>(c,a&~3u,s==24?v:(m&(0xffffff00u<<s))|(v>>(24-s)));}
inline void swr(Cpu& c,u32 a,u32 v){const unsigned s=(a&3)*8;const u32 m=ld<u32>(c,a&~3u);st<u32>(c,a&~3u,s?(m&(0xffffffffu>>(32-s)))|(v<<s):v);}
inline void sdl(Cpu& c,u32 a,u64 v){const unsigned s=(a&7)*8;const u64 m=ld<u64>(c,a&~7u);st<u64>(c,a&~7u,s==56?v:(m&(0xffffffffffffff00ull<<s))|(v>>(56-s)));}
inline void sdr(Cpu& c,u32 a,u64 v){const unsigned s=(a&7)*8;const u64 m=ld<u64>(c,a&~7u);st<u64>(c,a&~7u,s?(m&(~0ull>>(64-s)))|(v<<s):v);}

// ---- integer multiplication and division -----------------------------------------------------------------------------------------
inline u64 sx(u32 v){return u64(s64(s32(v)));}
inline void set_hilo(u64& hi,u64& lo,u64 p){lo=sx(u32(p));hi=sx(u32(p>>32));}
inline u64 get_hilo(u64 hi,u64 lo){return u64(u32(hi))<<32|u32(lo);}
inline void div_s(u64& hi,u64& lo,u32 a,u32 b){
    if(!b){lo=sx(s32(a)<0?1u:0xffffffffu);hi=sx(a);}
    else if(a==0x80000000u&&b==0xffffffffu){lo=sx(a);hi=0;}
    else{lo=sx(u32(s32(a)/s32(b)));hi=sx(u32(s32(a)%s32(b)));}
}
inline void div_u(u64& hi,u64& lo,u32 a,u32 b){if(!b){lo=~0ull;hi=sx(a);}else{lo=sx(a/b);hi=sx(a%b);}}

// ---- floating point: the EE's single precision is not IEEE. Exponent 255 is an ordinary (large) number, denormals are zero, results are
// truncated and overflow gives the largest number. Worked out in double, which holds every operand, sum's leading bits and product.
inline double num(u32 v){
    const u32 e=v>>23&255;if(!e)return v>>31?-0.0:0.0;
    if(e<255){float x;std::memcpy(&x,&v,4);return x;}
    const double m=std::ldexp(1.0+double(v&0x7fffff)/8388608.0,128);return v>>31?-m:m;
}
inline u32 pack(double x){
    u64 b;std::memcpy(&b,&x,8);const u32 s=u32(b>>63)<<31;const int e=int(b>>52&2047)-1023+127;
    if(!(b<<1)||e<=0)return s;
    if(e>255)return s|0x7fffffffu;
    return s|u32(e)<<23|u32(b>>29&0x7fffff);
}
inline u32 fadd(u32 a,u32 b){return pack(num(a)+num(b));}
inline u32 fsub(u32 a,u32 b){return pack(num(a)-num(b));}
inline u32 fmul(u32 a,u32 b){return pack(num(a)*num(b));}
inline u32 fdiv(u32 a,u32 b){return num(b)==0.0?((a^b)&0x80000000u)|0x7fffffffu:pack(num(a)/num(b));}
inline u32 fsqrt(u32 a){return pack(std::sqrt(std::fabs(num(a))));}
inline u32 frsqrt(u32 a,u32 b){return num(b)==0.0?((a^b)&0x80000000u)|0x7fffffffu:pack(num(a)/std::sqrt(std::fabs(num(b))));}
inline u32 fmax(u32 a,u32 b){return num(a)>=num(b)?a:b;}
inline u32 fmin(u32 a,u32 b){return num(a)<=num(b)?a:b;}
inline u32 to_int(u32 a,double scale=1.0){const double x=num(a)*scale;return x>=2147483648.0?0x7fffffffu:x<=-2147483648.0?0x80000000u:u32(s32(x));}
inline u32 from_int(u32 a,double scale=1.0){return pack(double(s32(a))*scale);}

// ---- VU0 in macro mode: x y z w are elements 0..3; mask bit i = element i is written. Register 0 is the constant (0,0,0,1).
template<class F> inline void vset(Cpu& c,unsigned reg,unsigned mask,F f){
    u32 t[4];for(unsigned i=0;i<4;++i)t[i]=(mask>>i&1)?f(i):0;
    if(!reg)return;for(unsigned i=0;i<4;++i)if(mask>>i&1)c.vf[reg][i]=t[i];
}
template<class F> inline void aset(Cpu& c,unsigned mask,F f){u32 t[4];for(unsigned i=0;i<4;++i)t[i]=(mask>>i&1)?f(i):0;for(unsigned i=0;i<4;++i)if(mask>>i&1)c.vacc[i]=t[i];}
inline void vclip(Cpu& c,unsigned fs,unsigned ft){
    const double w=std::fabs(num(c.vf[ft][3]));u32 r=0;
    for(unsigned i=0;i<3;++i){const double x=num(c.vf[fs][i]);r|=(x>w?1u:0u)<<(2*i)|(x<-w?1u:0u)<<(2*i+1);}
    c.vi[18]=(c.vi[18]<<6|r)&0xffffff;
}

// ---- 128-bit integer operations (rs = a, rt = b) ----------------------------------------------------------------------------------
namespace mmi {
template<class F> inline Q w4(F f){Q q;for(unsigned i=0;i<4;++i)q.w[i]=f(i);return q;}
template<class F> inline Q h8(F f){Q q;for(unsigned i=0;i<8;++i)q.h[i]=u16(f(i));return q;}
template<class F> inline Q b16(F f){Q q;for(unsigned i=0;i<16;++i)q.b[i]=u8(f(i));return q;}
inline Q dd(u64 lo,u64 hi){Q q;q.d[0]=lo;q.d[1]=hi;return q;}
inline Q paddw(Q a,Q b){return w4([&](int i){return a.w[i]+b.w[i];});}
inline Q psubw(Q a,Q b){return w4([&](int i){return a.w[i]-b.w[i];});}
inline Q paddh(Q a,Q b){return h8([&](int i){return a.h[i]+b.h[i];});}
inline Q psubh(Q a,Q b){return h8([&](int i){return a.h[i]-b.h[i];});}
inline Q paddb(Q a,Q b){return b16([&](int i){return a.b[i]+b.b[i];});}
inline Q psubb(Q a,Q b){return b16([&](int i){return a.b[i]-b.b[i];});}
inline Q padduw(Q a,Q b){return w4([&](int i){const u64 s=u64(a.w[i])+b.w[i];return s>>32?0xffffffffu:u32(s);});}
inline Q pcgtw(Q a,Q b){return w4([&](int i){return a.sw[i]>b.sw[i]?~0u:0u;});}
inline Q pcgth(Q a,Q b){return h8([&](int i){return a.sh[i]>b.sh[i]?0xffff:0;});}
inline Q pcgtb(Q a,Q b){return b16([&](int i){return a.sb[i]>b.sb[i]?255:0;});}
inline Q pceqw(Q a,Q b){return w4([&](int i){return a.w[i]==b.w[i]?~0u:0u;});}
inline Q pceqh(Q a,Q b){return h8([&](int i){return a.h[i]==b.h[i]?0xffff:0;});}
inline Q pceqb(Q a,Q b){return b16([&](int i){return a.b[i]==b.b[i]?255:0;});}
inline Q pmaxw(Q a,Q b){return w4([&](int i){return u32(a.sw[i]>b.sw[i]?a.sw[i]:b.sw[i]);});}
inline Q pminw(Q a,Q b){return w4([&](int i){return u32(a.sw[i]<b.sw[i]?a.sw[i]:b.sw[i]);});}
inline Q pmaxh(Q a,Q b){return h8([&](int i){return a.sh[i]>b.sh[i]?a.sh[i]:b.sh[i];});}
inline Q pminh(Q a,Q b){return h8([&](int i){return a.sh[i]<b.sh[i]?a.sh[i]:b.sh[i];});}
inline Q pand(Q a,Q b){return dd(a.d[0]&b.d[0],a.d[1]&b.d[1]);}
inline Q por(Q a,Q b){return dd(a.d[0]|b.d[0],a.d[1]|b.d[1]);}
inline Q pxor(Q a,Q b){return dd(a.d[0]^b.d[0],a.d[1]^b.d[1]);}
inline Q pnor(Q a,Q b){return dd(~(a.d[0]|b.d[0]),~(a.d[1]|b.d[1]));}
inline Q pcpyld(Q a,Q b){return dd(b.d[0],a.d[0]);}
inline Q pcpyud(Q a,Q b){return dd(a.d[1],b.d[1]);}
inline Q pcpyh(Q,Q b){return h8([&](int i){return b.h[i&4];});}
inline Q pextlw(Q a,Q b){return w4([&](int i){return i&1?a.w[i/2]:b.w[i/2];});}
inline Q pextuw(Q a,Q b){return w4([&](int i){return i&1?a.w[2+i/2]:b.w[2+i/2];});}
inline Q pextlh(Q a,Q b){return h8([&](int i){return i&1?a.h[i/2]:b.h[i/2];});}
inline Q pextuh(Q a,Q b){return h8([&](int i){return i&1?a.h[4+i/2]:b.h[4+i/2];});}
inline Q pextlb(Q a,Q b){return b16([&](int i){return i&1?a.b[i/2]:b.b[i/2];});}
inline Q pextub(Q a,Q b){return b16([&](int i){return i&1?a.b[8+i/2]:b.b[8+i/2];});}
inline Q ppacw(Q a,Q b){return w4([&](int i){return i<2?b.w[2*i]:a.w[2*(i-2)];});}
inline Q ppach(Q a,Q b){return h8([&](int i){return i<4?b.h[2*i]:a.h[2*(i-4)];});}
inline Q ppacb(Q a,Q b){return b16([&](int i){return i<8?b.b[2*i]:a.b[2*(i-8)];});}
inline Q pinteh(Q a,Q b){return h8([&](int i){return i&1?a.h[i-1]:b.h[i];});}
inline Q pinth(Q a,Q b){return h8([&](int i){return i&1?a.h[4+i/2]:b.h[i/2];});}
inline Q pexew(Q,Q b){return w4([&](int i){return b.w[i==0?2:i==2?0:i];});}
inline Q pexcw(Q,Q b){return w4([&](int i){return b.w[i==1?2:i==2?1:i];});}
inline Q prot3w(Q,Q b){return w4([&](int i){return b.w[i==3?3:(i+1)%3];});}
inline Q plzcw(Q old,Q a){for(int i=0;i<2;++i){const u32 v=a.sw[i]<0?~a.w[i]:a.w[i];old.w[i]=v?u32(__builtin_clz(v))-1:31;}return old;}
inline Q psllh(Q b,unsigned s){return h8([&](int i){return b.h[i]<<(s&15);});}
inline Q psrlh(Q b,unsigned s){return h8([&](int i){return b.h[i]>>(s&15);});}
inline Q psrah(Q b,unsigned s){return h8([&](int i){return b.sh[i]>>(s&15);});}
inline Q psllw(Q b,unsigned s){return w4([&](int i){return b.w[i]<<s;});}
inline Q psrlw(Q b,unsigned s){return w4([&](int i){return b.w[i]>>s;});}
inline Q psraw(Q b,unsigned s){return w4([&](int i){return u32(b.sw[i]>>s);});}
inline Q qfsrv(Q a,Q b,unsigned bits){u8 t[32];std::memcpy(t,&b,16);std::memcpy(t+16,&a,16);Q q;std::memcpy(&q,t+(bits/8&15),16);return q;}
}

// ---- calls ------------------------------------------------------------------------------------------------------------------------
struct Depth{Cpu& c;explicit Depth(Cpu& x):c(x){if(++c.depth>2000){--c.depth;throw Fault("calls nested too deeply");}}~Depth(){--c.depth;}};
inline void call(Cpu& c,u32 target,Fn fn){
    if(c.hook&&c.hook(c,target))return;
    if(++c.calls==c.call_limit)fault("call limit reached, next function",target);
    if(!fn)fn=find_function(target);
    if(!fn)fault("no translated function",target);
    Depth d(c);c.pc=target;fn(c);
}
// A jump out of the function: the target runs in this function's place (its return is this function's).
inline void jump(Cpu& c,u32 target){call(c,target,nullptr);}
}
