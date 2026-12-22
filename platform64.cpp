#include "platform64.hpp"
#include "atomic_ref_compat.hpp"
#include "audio_banks.hpp"
#include "audio_lib_claim.hpp"
#include "stream_queue.hpp"
#include "frame_trace.hpp"
#include "host_os.hpp"
#include "speed.hpp"
#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>

namespace nfsu2raw {
namespace {
struct ImageBlock{uint32_t base,size;const char* file;const char* sha;};
struct Import{uint32_t iat,token;const char* dll;const char* name;};
#include "generated/platform_image.inc"
std::atomic<Platform64*> g_current{nullptr};
// Speed layer native_calls (speed.hpp): translated code makes its calls to imports, Direct3D methods and the audio banks' code through this hook instead of
// returning to execute()'s loop first; false leaves the transfer to the loop, as before.
bool native_call_hook(Cpu& c){
    Platform64* const p=g_current.load(std::memory_order_relaxed);
    // Cpu::in_execute / execute_stop: the execute() running this processor, its stop address (a call to it is not made by the hook, so that execute()
    // sees it) and whether one runs at all.
    if(!p || !c.in_execute || c.pc==c.execute_stop || p->stopping())return false;
    return p->dispatch(c);
}
constexpr uint32_t import_token_base=0xf0000000u,import_token_end=0xf0010000u,dynamic_token_base=0xf0010000u,dynamic_token_end=0xf0100000u;
std::string sha256(const std::vector<uint8_t>& bytes){return audio_banks::sha256_hex(bytes.data(),bytes.size());}
// The P-code temporaries (Cpu::unique, 4 MiB zero-filled per processor) are used only by the reference engine's pages (generated/, u<>/wu<>); the
// fast backend's pages keep their temporaries in locals. A fast build gives the memory back: 4 MiB resident per guest thread and callback context.
void release_unique_space(Cpu& c){
#ifdef NFSU2_FAST_BACKEND
    std::vector<uint8_t>().swap(c.unique);
#else
    (void)c;
#endif
}
std::string hex(uint32_t v){std::ostringstream s;s<<"0x"<<std::hex<<v;return s.str();}
}

// A guest processor with its stack and thread block in the arena. The main one wraps the processor of the caller.
struct Platform64::Context{
    std::unique_ptr<Cpu> owned;Cpu* cpu=nullptr;uint32_t stack=0,teb=0;
    ~Context(){
        if(auto* space=nfsu2::guest::current_address_space()){if(stack)space->free(stack);if(teb)space->free(teb);}
    }
};

Platform64::Platform64(Cpu& main,const std::filesystem::path& exports,const std::filesystem::path& game)
  :main_(main),game_(std::filesystem::absolute(game)),image_source_([folder=std::filesystem::absolute(exports)](uint32_t,uint32_t,const char* file){
      std::ifstream f(folder/file,std::ios::binary);
      if(!f)throw Fault(std::string("cannot read guest image block ")+file);
      return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)),{});}){load_image();}
Platform64::Platform64(Cpu& main,Embedded image,const std::filesystem::path& game)
  :main_(main),game_(std::filesystem::absolute(game)),image_source_([image](uint32_t base,uint32_t size,const char* file){
      for(unsigned i=0;i<image.count;++i)if(image.blocks[i].base==base && image.blocks[i].size==size)return std::vector<uint8_t>(image.blocks[i].data,image.blocks[i].data+size);
      throw Fault(std::string("the program holds no data for guest image block ")+file);}){load_image();}
void Platform64::load_image(){
    release_unique_space(main_);
    auto* space=nfsu2::guest::current_address_space();
    if(!space)throw Fault("Platform64 needs the guest arena (nfsu2::guest::create_arena) before it is built");
    space_=space;
    stop_at_=host_os::environment("NFSU2_STOP_AT_IMPORT");
    callers_of_=host_os::environment("NFSU2_CALLERS");
    trace_fails_=host_os::environment_set("NFSU2_TRACE_FAILS");
    if(g_current)throw Fault("Platform64 supports one active game image per process");
    if(!std::filesystem::is_directory(game_))throw Fault("game asset directory does not exist");
    audio_banks::attach();
    process_id_=host_os::process_id();
    main_.map(image_base,image_size);
    for(const auto& block:image_blocks){
        const std::vector<uint8_t> bytes=image_source_(block.base,block.size,block.file);
        if(bytes.size()!=block.size || sha256(bytes)!=block.sha)throw Fault(std::string("guest image block identity mismatch: ")+block.file);
        std::memcpy(main_.pointer(block.base,block.size),bytes.data(),bytes.size());
    }
    peb_=space->alloc_aligned(0x1000,0x1000);if(!peb_)throw Fault("the guest arena has no room for the process block");
    wm<4>(main_,peb_+8,image_base);
    slots_.resize(std::size(imports));
    main_context_=std::make_unique<Context>();main_context_->cpu=&main_;
    main_context_->stack=space->alloc_aligned(stack_size,0x1000);main_context_->teb=space->alloc_aligned(0x1000,0x1000);
    if(!main_context_->stack || !main_context_->teb)throw Fault("the guest arena has no room for the main thread");
    initialize(main_,main_context_->stack,main_context_->teb);
    for(const auto& imp:imports)wm<4>(main_,imp.iat,imp.token);
    main_.pc=entry_point;
    install_exception_imports();
    g_current=this;
    GuestPlatform::set_active(this);
    audio_lib::attach();      // the sound library's lock taken atomically (audio_lib_claim.hpp)
    stream_queue::attach();   // a streamed chunk is stored before the count that announces it (stream_queue.hpp)
    apply_speed_settings();   // NFSU2_SPEED=0 / NFSU2_SPEED_NATIVE_CALLS=0 keep every call on the loop (the comparison run)
    g_native_hook=speed_settings().native_calls?&native_call_hook:nullptr;
}
void Platform64::print_callers(){
    std::vector<std::pair<uint64_t,uint32_t>> top;
    for(const auto& [address,count]:callers_)top.emplace_back(count,address);
    std::sort(top.rbegin(),top.rend());
    std::fprintf(stderr,"callers of %s (%llu calls):",callers_of_.c_str(),static_cast<unsigned long long>(callers_total_));
    for(size_t i=0;i<top.size() && i<12;++i)std::fprintf(stderr," 0x%x=%llu",top[i].second,static_cast<unsigned long long>(top[i].first));
    std::fprintf(stderr,"\n");
    std::fflush(stderr);
}
Platform64::~Platform64(){
    if(!callers_.empty()){std::lock_guard lock(mutex_);print_callers();}
    stopping_=true;
    g_native_hook=nullptr;
    g_current=nullptr;
    stream_queue::detach();
    audio_lib::detach();     // the guest threads have stopped; it logs through the active platform, so before that is cleared
    if(GuestPlatform::active()==this)GuestPlatform::set_active(nullptr);
    if(trace_)trace_<<"AUDIO BANKS bound="<<audio_banks::banks_bound()<<" entries into their translated code="<<audio_banks::entries()<<std::endl;
    audio_banks::detach();   // the guest threads have stopped (the layers above wait for them before the platform goes)
    main_context_.reset();
    if(auto* space=nfsu2::guest::current_address_space())if(peb_)space->free(peb_);
}
Platform64* Platform64::current(){return g_current.load();}

void Platform64::initialize(Cpu& c,uint32_t stack,uint32_t teb){
    std::memset(c.regs.data(),0,guest_register_span);c.instructions=0;
    wr<4>(c,0x110,teb);wm<4>(c,teb,0xffffffff);wm<4>(c,teb+4,stack+stack_size);wm<4>(c,teb+8,stack);
    wm<4>(c,teb+0x18,teb);wm<4>(c,teb+0x20,process_id_);wm<4>(c,teb+0x24,thread_id());wm<4>(c,teb+0x30,peb_);wm<4>(c,teb+0x34,0);
    wr<4>(c,16,stack+stack_size-0x100);wm<4>(c,r<4>(c,16),return_sentinel);
    wr<2>(c,0x10a0,0x027f);wr<2>(c,0x10a4,0xffff);     // the Win32 default control word (the host process runs 0x027F too)
}
uint32_t Platform64::thread_id(){thread_local uint32_t id=0;if(!id)id=next_thread_id_.fetch_add(4);return id;}

std::unique_ptr<Platform64::Context> Platform64::make_context(){
    auto* space=nfsu2::guest::current_address_space();
    auto context=std::make_unique<Context>();
    context->owned=std::make_unique<Cpu>();context->cpu=context->owned.get();
    release_unique_space(*context->cpu);
    context->stack=space->alloc_aligned(stack_size,0x1000);context->teb=space->alloc_aligned(0x1000,0x1000);
    if(!context->stack || !context->teb)throw Fault("the guest arena has no room for another guest thread");
    return context;
}

bool Platform64::has_import(const char* name) const{return import_token(name)!=0;}
uint32_t Platform64::import_token(const char* name) const{
    for(const auto& imp:imports)if(std::strcmp(imp.name,name)==0)return imp.token;
    return 0;
}
void Platform64::add_raw(const char* name,NativeHook hook){
    std::lock_guard lock(mutex_);
    for(size_t i=0;i<std::size(imports);++i)if(std::strcmp(imports[i].name,name)==0)slots_[i]=std::make_unique<Handler>(Handler{0,hook,true});
    by_name_[name]=std::make_unique<Handler>(Handler{0,std::move(hook),true});
}
void Platform64::note(const std::string& text){std::lock_guard lock(mutex_);if(trace_)trace_<<text<<'\n';}
void Platform64::override_import(const char* name,unsigned argument_count,NativeHook hook){
    std::lock_guard lock(mutex_);
    auto handler=std::make_unique<Handler>(Handler{argument_count,std::move(hook)});
    for(size_t i=0;i<std::size(imports);++i)if(std::strcmp(imports[i].name,name)==0){slots_[i]=std::make_unique<Handler>(*handler);}
    by_name_[name]=std::move(handler);
}
Platform64::NativeHook Platform64::import_override(const char* name) const{
    std::lock_guard lock(const_cast<std::mutex&>(mutex_));
    auto found=by_name_.find(name);
    return found==by_name_.end()?NativeHook{}:found->second->fn;
}
uint32_t Platform64::add_method_token(unsigned argument_count,NativeHook hook){
    std::lock_guard lock(mutex_);
    if(methods_.size()>=method_token_slots)throw Fault("out of method tokens");
    if(methods_.capacity()<method_token_slots)methods_.reserve(method_token_slots);
    method_store_.push_back(Handler{argument_count,std::move(hook)});
    methods_.push_back(&method_store_.back());
    return method_token_base+uint32_t(methods_.size()-1)*16;
}
uint32_t Platform64::token_for(const char* name){
    if(uint32_t token=import_token(name))return token;
    std::lock_guard lock(mutex_);
    for(size_t i=0;i<dynamic_names_.size();++i)if(dynamic_names_[i]==name)return dynamic_token_base+uint32_t(i)*16;
    if(dynamic_token_base+uint32_t(dynamic_names_.size()+1)*16>=dynamic_token_end)throw Fault("out of dynamic import tokens");
    dynamic_names_.push_back(name);
    return dynamic_token_base+uint32_t(dynamic_names_.size()-1)*16;
}
void Platform64::register_dynamic_region(uint32_t base,uint32_t size){
    if(uint64_t(base)<uint64_t(image_base)+image_size && uint64_t(base)+size>image_base)return;   // the translated image
    if(auto* code=run_time_code_.load())code->add_region(base,size);
    std::lock_guard lock(mutex_);
    if(trace_)trace_<<"RUN-TIME CODE region base="<<hex(base)<<" size="<<hex(size)<<(audio_banks::bound(base)?" (an audio bank, translated)":"")<<'\n';
}
void Platform64::throw_if_stopping(const char* what) const{if(stopping_)throw Fault(std::string("the platform is stopping (")+what+")");}

Platform64::Handler* Platform64::find_handler(uint32_t token,bool& known,std::string* label){
    known=false;
    if(token&15)return nullptr;
    if(token>=import_token_base && token<import_token_end){
        const size_t index=(token-import_token_base)>>4;
        if(index>=std::size(imports))return nullptr;
        known=true;
        if(label)*label=std::string(imports[index].dll)+"!"+imports[index].name;
        return slots_[index].get();
    }
    if(token>=dynamic_token_base && token<dynamic_token_end){
        std::lock_guard lock(mutex_);
        const size_t index=(token-dynamic_token_base)>>4;
        if(index>=dynamic_names_.size())return nullptr;
        known=true;
        if(label)*label="dynamic!"+dynamic_names_[index];
        auto found=by_name_.find(dynamic_names_[index]);
        return found==by_name_.end()?nullptr:found->second.get();
    }
    if(token>=method_token_base && token<method_token_base+method_token_slots*16){
        const size_t index=(token-method_token_base)>>4;
        known=true;
        if(label)*label="method#"+std::to_string(index);
        return index<methods_.size()?methods_[index]:nullptr;
    }
    return nullptr;
}
void Platform64::note_import(const std::string& label,Cpu& c){
    std::lock_guard lock(mutex_);
    if(!trace_ || traced_.count(label))return;
    traced_[label]=true;
    trace_<<c.instructions<<" "<<label<<" return="<<hex(uint32_t(m<4>(c,r<4>(c,16))))<<'\n';trace_.flush();
}

bool Platform64::dispatch(Cpu& c){
    const uint32_t token=c.pc;
    if(token<import_token_base){                                                          // code: the audio banks' and the tests' (tokens are all above)
        if(audio_banks::run(c))return true;                                               // the audio banks' code, translated ahead of time
        if(auto* code=run_time_code_.load(std::memory_order_relaxed);code && code->run(c))return true;   // tests only
        return false;
    }
    if(token==exception_handler_token || token==exception_unwind_token || token==exception_filter_token)return exception_return(c);
    // The common case (no stop, no callers count, no failure trace, no per-call frame timing: plain_, set by run()): a Direct3D method or an import with
    // a handler goes straight to it, the same calls and the same results as the general path below without its checks. With the trace on, a handler's
    // first call still takes the general path, which writes it to the trace.
    if(plain_ && !(token&15)){
        Handler* handler=nullptr;
        if(token>=method_token_base && token<method_token_base+method_token_slots*16){
            const size_t index=(token-method_token_base)>>4;
            if(index<methods_.size())handler=methods_[index];
        }else if(token>=import_token_base && token<import_token_end){
            const size_t index=(token-import_token_base)>>4;
            if(index<std::size(imports))handler=slots_[index].get();
        }
        if(handler && (!trace_open_ || ::nfsu2::atomic_ref<bool>(handler->noted).load(std::memory_order_relaxed))){
            ++handler->calls;
            if(handler->raw){handler->fn(c);return true;}
            const uint32_t value=handler->fn(c);
            const uint32_t sp=uint32_t(r<4>(c,16)),back=stack_word(c,sp);
            wr<4>(c,0,value);wr<4>(c,16,sp+4+handler->argc*4);c.pc=back;wr<4>(c,644,back);
            return true;
        }
    }
    bool known=false;
    Handler* handler=find_handler(token,known,nullptr);
    if(!known)return false;                                // not a token of this platform (the range check above is only a fast reject)
    // NFSU2_STOP_AT_IMPORT=<name> (stop_at_): the run ends (a Fault) at the first call of that import, a deterministic place for tests to compare engines.
    const std::string& stop_at=stop_at_;
    // The label ("dll!name") is built only when something needs it: a first call to trace, a stop to check, a fault to report. This is the path of every
    // call the game makes (tens of thousands a frame in a race).
    const bool first_call=trace_.is_open() && handler && !::nfsu2::atomic_ref<bool>(handler->noted).load(std::memory_order_relaxed);
    std::string label;
    if(first_call || !stop_at.empty() || !handler)find_handler(token,known,&label);
    if(first_call){::nfsu2::atomic_ref<bool>(handler->noted).store(true,std::memory_order_relaxed);note_import(label,c);}
    if(!stop_at.empty() && label.size()>stop_at.size() && label.compare(label.size()-stop_at.size()-1,std::string::npos,"!"+stop_at)==0)
        throw Fault("stopped at import "+label+" (NFSU2_STOP_AT_IMPORT)");
    if(!handler){
        std::ostringstream message;message<<"unimplemented guest import "<<label<<" (token "<<hex(token)<<", return="<<hex(uint32_t(m<4>(c,r<4>(c,16))))<<")";
        throw Fault(message.str());
    }
    ++handler->calls;   // a diagnostic: the trace ends with the busiest imports
    if(!callers_of_.empty() && token>=import_token_base && token<import_token_end && callers_of_==imports[(token-import_token_base)>>4].name){
        std::lock_guard lock(mutex_);
        ++callers_[stack_word(c,uint32_t(r<4>(c,16)))];
        if((++callers_total_&((1u<<22)-1))==0)print_callers();   // every ~4 million calls, so a run that never ends still says where they come from
    }
    // NFSU2_FRAME_TRACE: the time of every call on the presenting thread, by import name (the Direct3D methods name themselves inside)
    const char* timed_name=token>=import_token_base && token<import_token_end?imports[(token-import_token_base)>>4].name
                          :token>=method_token_base?"(Direct3D methods)":"(dynamic imports)";
    frame_trace::NativeScope timed(timed_name);
    if(handler->raw){handler->fn(c);return true;}
    // NFSU2_TRACE_FAILS=1 (trace_fails_): every call that sets a last error is written to the trace with its arguments (what the game was told).
    const bool trace_fails=trace_fails_;
    const uint32_t error_cell=trace_fails?last_error_slot(c):0,error_before=trace_fails?uint32_t(m<4>(c,error_cell)):0;
    const uint32_t value=handler->fn(c);
    if(trace_fails){
        const uint32_t error_after=uint32_t(m<4>(c,error_cell));
        if(error_after && error_after!=error_before){
            if(label.empty())find_handler(token,known,&label);
            std::ostringstream text;text<<"FAIL "<<label<<" error="<<error_after<<" result="<<hex(value)<<" args";
            for(unsigned i=0;i<4;++i){
                const uint32_t a=uint32_t(m<4>(c,r<4>(c,16)+4+4*i));text<<' '<<hex(a);
                if(a>=0x10000){   // an argument that points at printable text is shown (a file name, a module name)
                    std::string t;auto* space=nfsu2::guest::current_address_space();
                    for(unsigned k=0;k<80 && space && space->host(a+k,1);++k){const char ch=char(*space->host(a+k,1));if(!ch)break;if(ch<32||ch>126){t.clear();break;}t+=ch;}
                    if(t.size()>2)text<<" \""<<t<<'"';
                }
            }
            note(text.str());
        }
    }
    const uint32_t sp=uint32_t(r<4>(c,16)),back=stack_word(c,sp);
    wr<4>(c,0,value);wr<4>(c,16,sp+4+handler->argc*4);c.pc=back;wr<4>(c,644,back);
    return true;
}
// The return address on the guest stack. The stacks of this platform are in the arena (not regions of the processor), so the arena answers first;
// m<4> (the processor's regions, then the arena) is the fallback and reports a bad stack.
uint32_t Platform64::stack_word(Cpu& c,uint32_t address){
    if(const uint8_t* p=space_->host(address,4)){uint32_t v;std::memcpy(&v,p,4);return v;}
    return uint32_t(m<4>(c,address));
}

// NFSU2_DUMP_MODULES=<folder>: every module the game's run-time loader (0x7212e5) is given is written there before it is relocated (a build-time tool for the
// ahead-of-time translation of those modules, docs/AUDIO_MODULES.md): the image (an ABKC bank whole, by its size at +0x14; anything else up to 64 KiB), the
// loader's fixup table, and a line per module in modules.txt. It checks tools/extract_audio_modules.py, which reads the same banks from the game's files.
// The reference engine reaches the loader one instruction at a time; the fast one may pass it.
namespace{
void dump_module(Cpu& c,const std::filesystem::path& folder){
    static unsigned count=0;
    auto* space=nfsu2::guest::current_address_space();
    const uint32_t sp=uint32_t(r<4>(c,16)),image=uint32_t(m<4>(c,sp+4)),fixups=uint32_t(m<4>(c,sp+8));
    std::error_code ec;std::filesystem::create_directories(folder,ec);
    // An ABKC bank (the game's audio banks carry their code): its size is the word at +0x14; anything else is dumped up to 64 KiB.
    uint32_t size=0;const bool bank=space && space->host(image,0x18) && uint32_t(m<4>(c,image))==0x434b4241u;
    const uint32_t limit=bank?std::min<uint32_t>(uint32_t(m<4>(c,image+0x14)),16u<<20):0x10000;
    while(size<limit && space && space->host(image+size,std::min<uint32_t>(0x100,limit-size)))size+=std::min<uint32_t>(0x100,limit-size);
    std::vector<uint8_t> bytes(size);if(size)std::memcpy(bytes.data(),nfsu2::guest::ptr<void>(image),size);
    const uint32_t fixup_count=space && space->host(fixups,4)?uint32_t(m<4>(c,fixups)):0;
    std::vector<uint8_t> table(4+4*std::min<uint32_t>(fixup_count,0x4000));
    if(space && space->host(fixups,uint32_t(table.size())))std::memcpy(table.data(),nfsu2::guest::ptr<void>(fixups),table.size());
    const std::string stem="module_"+std::to_string(count++);
    std::ofstream(folder/(stem+".bin"),std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()));
    std::ofstream(folder/(stem+"_fixups.bin"),std::ios::binary).write(reinterpret_cast<const char*>(table.data()),std::streamsize(table.size()));
    std::ofstream(folder/"modules.txt",std::ios::app)<<stem<<(bank?" ABKC":"")<<" image="<<hex(image)<<" readable="<<hex(size)<<" fixups="<<hex(fixups)<<" fixup_count="<<fixup_count<<" sha256="<<sha256(bytes)<<'\n';
}
}
uint32_t Platform64::execute(Cpu& c,uint32_t stop,uint64_t budget){
    struct HookScope{Cpu& c;uint32_t stop;bool in;~HookScope(){c.execute_stop=stop;c.in_execute=in;}} hook_scope{c,c.execute_stop,c.in_execute};
    c.execute_stop=stop;c.in_execute=true;
    static const std::filesystem::path dump_folder=host_os::environment("NFSU2_DUMP_MODULES");
    // NFSU2_WATCH=<hex guest address>: the trace says where a byte of guest memory changes (reference engine: one instruction per step; a diagnostic of the main thread).
    static const uint32_t watch=[]{const std::string text=host_os::environment("NFSU2_WATCH");return text.empty()?0u:uint32_t(std::strtoul(text.c_str(),nullptr,16));}();
    uint8_t watched=0;if(watch && &c==&main_)watched=uint8_t(m<1>(c,watch));
    for(uint64_t i=0;i<budget;++i){
        if(watch && &c==&main_){const uint8_t now=uint8_t(m<1>(c,watch));if(now!=watched){note("WATCH "+hex(watch)+" "+std::to_string(watched)+" -> "+std::to_string(now)+" at instruction "+std::to_string(c.instructions)+", pc="+hex(c.pc)+", previous pc "+hex(last_pc_));watched=now;}last_pc_=c.pc;}
        if(c.pc==stop)return uint32_t(r<4>(c,0));
        if(c.pc==audio_banks::kLoader){                                                   // the reference engine reaches the loader here (the fast one: its hook)
            if(!dump_folder.empty())dump_module(c,dump_folder);
            audio_banks::bank_loader_starts(c);
        }
        if(stopping_)throw Fault("the platform is stopping");
        stream_queue::run_reference(c);
        if(audio_lib::run_reference(c))continue;                                          // the reference engine reaches the sound library's lock here (the fast one: its hooks)
        if(dispatch(c))continue;
        step(c);
    }
    throw Fault("instruction budget exhausted");
}

uint32_t Platform64::callback(uint32_t address,std::initializer_list<uint32_t> arguments){return call_guest(address,0,0,arguments);}
uint32_t Platform64::call_guest(uint32_t address,uint32_t ecx,uint32_t edx,std::initializer_list<uint32_t> arguments){return call_guest_words(address,ecx,edx,arguments.begin(),arguments.size());}
uint32_t Platform64::call_guest_words(uint32_t address,uint32_t ecx,uint32_t edx,const uint32_t* words,size_t count){
    // A processor per nesting level and thread that is inside a callback at the same time, kept for the next one (creating one maps a stack).
    std::unique_ptr<Context> context;
    {std::lock_guard lock(mutex_);if(!pool_.empty()){context=std::move(pool_.back());pool_.pop_back();}}
    if(!context)context=make_context();
    struct Giveback{Platform64& p;std::unique_ptr<Context>& c;~Giveback(){std::lock_guard lock(p.mutex_);p.pool_.push_back(std::move(c));}} giveback{*this,context};
    Cpu& c=*context->cpu;
    initialize(c,context->stack,context->teb);
    wr<4>(c,4,ecx);wr<4>(c,8,edx);
    const uint32_t sp=uint32_t(r<4>(c,16));
    for(size_t i=0;i<count;++i)wm<4>(c,sp+4+4*uint32_t(i),words[i]);
    c.pc=address;
    return execute(c,return_sentinel,std::numeric_limits<uint64_t>::max());
}

void Platform64::run(uint64_t budget,const std::filesystem::path& log){
    if(!log.empty()){trace_.open(log);if(!trace_)throw Fault("cannot create the platform trace");}   // empty: no trace (the launcher's trace=off)
    trace_<<"entry="<<hex(main_.pc)<<'\n';
    trace_open_=trace_.is_open();
    plain_=stop_at_.empty() && callers_of_.empty() && !trace_fails_ && !frame_trace::calls_enabled();
    try{
        execute(main_,return_sentinel,budget);
        throw Fault("guest entry point returned");
    }catch(const std::exception& e){
        {   // the busiest imports: where a game that is not going anywhere spends its calls
            std::vector<std::pair<uint64_t,std::string>> busy;
            for(size_t i=0;i<slots_.size();++i)if(slots_[i] && slots_[i]->calls)busy.emplace_back(slots_[i]->calls,std::string(imports[i].dll)+"!"+imports[i].name);
            std::sort(busy.rbegin(),busy.rend());
            trace_<<"BUSIEST";for(size_t i=0;i<busy.size() && i<12;++i)trace_<<' '<<busy[i].second<<'='<<busy[i].first;trace_<<'\n';
        }
        trace_<<"STOP "<<e.what()<<" instructions="<<main_.instructions<<" PC="<<hex(main_.pc)<<" ESP="<<hex(uint32_t(r<4>(main_,16)))<<'\n';trace_.flush();
        throw;
    }
}

}  // namespace nfsu2raw
