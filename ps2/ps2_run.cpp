// Runs one function of the translated PlayStation 2 executable on its own: loads the ELF's data, sets the arguments, prints the result and the calls.
//
//   ps2_run <ELF> <address> [a0=value ... t3=value] [w:<address>=<word> ...] [r:<address>=<value the call returns> ...] [d:<address>:<words>] [trace]
//
// w: writes a word of memory first; r: answers calls to that function with a value instead of running it; d: prints words of memory at the end.
// Numbers are decimal or 0x. Linked with the output of tools/generate_ps2.py, which belongs to the user's disc and stays outside the repository.
#include "functions.hpp"
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <vector>
using namespace ps2rec;
struct Session{std::map<u32,u64> answers;bool trace=false;unsigned printed=0;};
static bool on_call(Cpu& c,u32 target){
    Session& s=*static_cast<Session*>(c.user);
    const auto a=s.answers.find(target);
    if(s.trace&&s.printed<400){++s.printed;std::printf("%*scall 0x%06x (0x%llx, 0x%llx, 0x%llx, 0x%llx)%s\n",int(c.depth*2),"",target,(unsigned long long)c.r[4].d[0],
        (unsigned long long)c.r[5].d[0],(unsigned long long)c.r[6].d[0],(unsigned long long)c.r[7].d[0],a!=s.answers.end()?" answered":"");}
    if(a==s.answers.end())return false;
    c.r[2].d[0]=a->second;return true;
}
int main(int argc,char** argv){
    if(argc<3){std::puts("ps2_run <ELF> <address> [a0=value ...] [w:<address>=<word>] [r:<address>=<value>] [d:<address>:<words>] [trace]");return 2;}
    std::ifstream in(argv[1],std::ios::binary);std::vector<char> elf((std::istreambuf_iterator<char>(in)),{});
    if(elf.size()<52||std::memcmp(elf.data(),"\x7f""ELF",4)){std::puts("not an ELF");return 2;}
    Cpu c;Session s;c.hook=on_call;c.user=&s;c.call_limit=5'000'000;
    const auto word=[&](size_t o){u32 v=0;if(o+4<=elf.size())std::memcpy(&v,elf.data()+o,4);return v;};
    const u32 ph=word(28),count=word(44)&0xffff;
    for(u32 i=0;i<count;++i){const u32 p=ph+32*i,offset=word(p+4),address=word(p+8),size=word(p+16);
        if(word(p)==1&&size_t(offset)+size<=elf.size()&&size&&address<0x2000000&&size<0x2000000-address)std::memcpy(c.ram.get()+address,elf.data()+offset,size);}
    const u32 sh=word(32),sections=word(48)&0xffff;                        // .reginfo holds the value of $gp
    for(u32 i=0;i<sections;++i)if(word(sh+40*i+4)==0x70000006)c.r[28].d[0]=word(word(sh+40*i+16)+20);
    c.r[29].d[0]=0x1f00000;
    static const char* names[32]={"zero","at","v0","v1","a0","a1","a2","a3","t0","t1","t2","t3","t4","t5","t6","t7","s0","s1","s2","s3","s4","s5","s6","s7","t8","t9","k0","k1","gp","sp","fp","ra"};
    std::vector<std::pair<u32,u32>> dumps;
    for(int i=3;i<argc;++i){
        const std::string t=argv[i];const size_t eq=t.find('=');const u64 v=eq==std::string::npos?0:std::strtoull(t.c_str()+eq+1,nullptr,0);
        if(t=="trace")s.trace=true;
        else if(t.rfind("w:",0)==0)st<u32>(c,u32(std::strtoull(t.c_str()+2,nullptr,0)),u32(v));
        else if(t.rfind("r:",0)==0)s.answers[u32(std::strtoull(t.c_str()+2,nullptr,0))]=v;
        else if(t.rfind("d:",0)==0){char* end;const u32 a=u32(std::strtoull(t.c_str()+2,&end,0));dumps.push_back({a,*end==':'?u32(std::strtoul(end+1,nullptr,0)):1});}
        else{int r=-1;for(int k=0;k<32;++k)if(t.substr(0,eq)==names[k])r=k;if(r<1){std::printf("unknown argument %s\n",t.c_str());return 2;}c.r[r].d[0]=v;}
    }
    int code=0;
    try{call(c,u32(std::strtoull(argv[2],nullptr,0)),nullptr);std::printf("v0=0x%llx v1=0x%llx f0=%g, %llu calls\n",(unsigned long long)c.r[2].d[0],(unsigned long long)c.r[3].d[0],num(c.f[0]),(unsigned long long)c.calls);}
    catch(const Fault& e){std::printf("stopped: %s\n",e.what());code=1;}
    for(const auto& [a,n]:dumps){std::printf("%08x:",a);for(u32 i=0;i<n;++i)std::printf(" %08x",ld<u32>(c,a+4*i));std::puts("");}
    return code;
}
