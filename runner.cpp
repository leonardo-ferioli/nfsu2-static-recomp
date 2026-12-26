#include "runtime.hpp"
#ifndef NFSU2_GUEST_IDENTITY
#include "guest_arena.hpp"
#endif
#include "difftrace.hpp"
#ifdef NFSU2_NATIVE32
#include "native32.hpp"
#include "bench_sampler.hpp"
using ActivePlatform=nfsu2raw::NativePlatform;
#define NFSU2_HAS_ACTIVE_PLATFORM 1
#else
#if defined(_WIN32)   // the vector-based reference platform calls the real Windows: --boot exists on Windows hosts only
#include "platform.hpp"
using ActivePlatform=nfsu2raw::Platform;
#define NFSU2_HAS_ACTIVE_PLATFORM 1
#endif
#include "platform64.hpp"
#ifdef NFSU2_HAS_MODS
#include "mods_widescreen.hpp"
#include "mods_detail.hpp"
#include "mods_pacing.hpp"
#ifdef NFSU2_RUNNER_CONSOLE_HUB
#include "mods_console_hub.hpp"
#include "console_hub_details.hpp"
#endif
#endif
#include "win32_facade.hpp"
#include "platform/audio/dsound_install.hpp"
#include "platform/audio/host_sink.hpp"
#ifdef NFSU2_RUNNER_AUDIO_NUE
#include "platform/audio/nue/nue_sink.hpp"
#include "nue/core.h"
#include "nue/power.h"
#endif
#ifdef NFSU2_RUNNER_STORAGE_NUE
#include "platform/nue/nue_pack_storage.hpp"
#include "platform/nue/nue_storage.hpp"
#include "nue/nue.h"
#endif
#endif
#include <chrono>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include "platform/null/null_services.hpp"

using namespace nfsu2raw;
int main(int argc,char** argv){
    try {
#ifndef NFSU2_GUEST_IDENTITY
        // NFSU2_GUEST_ARENA=1: the guest processor's memory lives in the 64-bit arena (docs/MEMORY_MODEL_64.md) instead of in vectors; results must not change.
        std::unique_ptr<nfsu2::guest::AddressSpace> arena;
        if(std::getenv("NFSU2_GUEST_ARENA")){const char* error=nullptr;arena=nfsu2::guest::create_arena(nfsu2::guest::arena_config_from_environment(),&error);if(!arena)throw Fault(std::string("arena: ")+(error?error:"?"));
#if defined(_WIN32)
            _putenv("NFSU2_GUEST_ARENA=");
#else
            unsetenv("NFSU2_GUEST_ARENA");
#endif
        }   // the guest reads the environment block: the switch must not be part of it
#endif
#ifndef NFSU2_NATIVE32
        if(argc>=5 && std::string(argv[1])=="--boot64"){
            // The 64-bit platform: the guest in the arena, imports served by the Win32 facade over legacy_win32 (all groups). Stops at the first import nobody serves.
            if(!arena){const char* error=nullptr;arena=nfsu2::guest::create_arena(nfsu2::guest::arena_config_from_environment(),&error);if(!arena)throw Fault(std::string("arena: ")+(error?error:"?"));}
            Cpu c;Platform64 p(c,argv[2],argv[3]);
            std::string error;auto options=parse_win32_layer(argc>5?argv[5]:"all",error);if(!error.empty())throw Fault("unknown Win32 group "+error);
#ifdef NFSU2_RUNNER_STORAGE_NUE
            // NFSU2_BOOT64_FILES=nue: the game's files through NUE's virtual file system (NUE started headless here) instead of std::filesystem; NFSU2_BOOT64_PACKS=<folder> adds
            // the .nuepack packages in it (NFSU2_BOOT64_PACK_POLICY=pack|loose, default loose; NFSU2_BOOT64_PACK_CACHE_MB, default 256). The import trace must not change.
            struct NueEnd{bool started=false;~NueEnd(){if(started)nue_shutdown();}} nue_end;   // after the facade (declared before it): its storage unmounts first
            const char* want_files=std::getenv("NFSU2_BOOT64_FILES");
            const char* want_packs=std::getenv("NFSU2_BOOT64_PACKS");
            if((want_files&&std::string(want_files)=="nue")||(want_packs&&*want_packs)){
                nue_init_desc init;NUE_STRUCT_INIT(&init);init.api_version=NUE_API_VERSION;init.backend=NUE_BACKEND_NULL;
                init.flags=NUE_INIT_HEADLESS|NUE_INIT_NO_LOG_FILE|NUE_INIT_NO_CRASH_HANDLER|NUE_INIT_NO_CONFIG_LOAD;
                const std::string user_dir=(std::filesystem::temp_directory_path()/("nfsu2_boot64_nue_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))).string();
                init.user_data_path=user_dir.c_str();
                if(nue_init(&init)!=NUE_OK)throw Fault(std::string("nue_init: ")+nue_get_last_error_message());
                nue_end.started=true;
                options.storage_factory=[want_packs]()->std::unique_ptr<nfsu2::platform::Storage>{
                    namespace nb=nfsu2::platform::nue_backend;
                    std::unique_ptr<nfsu2::platform::Storage> storage=nb::make_nue_storage();
                    if(!want_packs||!*want_packs)return storage;
                    nb::PackOptions po;po.package_root=want_packs;
                    const char* policy=std::getenv("NFSU2_BOOT64_PACK_POLICY");
                    po.policy=policy&&std::string(policy)=="pack"?nb::PackPolicy::pack_first:nb::PackPolicy::loose_first;
                    if(const char* mb=std::getenv("NFSU2_BOOT64_PACK_CACHE_MB"))po.cache_bytes=std::strtoull(mb,nullptr,10)<<20;
                    std::string error;
                    auto packs=nb::make_pack_storage(std::move(storage),po,&error);
                    if(!packs)throw Fault("NFSU2_BOOT64_PACKS: "+error);
                    std::cout<<"file storage: NUE virtual file system, "<<packs->stats().packages<<" packages in "<<want_packs<<std::endl;
                    return packs;
                };
            }
#endif
#ifdef NFSU2_RUNNER_CONSOLE_HUB
            // NFSU2_BOOT64_CONSOLE_HUB=xbox|ps2 with NFSU2_BOOT64_CONSOLE_HUB_DIR=<a hub folder (console hubs/xbox)>: the console hub as the launcher installs it,
            // with no window: the hub folder in front of the game's, the console's loading screen from the hub's own bundle (tools/test_console_hub_boot.py).
            const char* hub_console=std::getenv("NFSU2_BOOT64_CONSOLE_HUB");const char* hub_dir=std::getenv("NFSU2_BOOT64_CONSOLE_HUB_DIR");
            if(hub_console && hub_dir)options.data_overlays.push_back(hub_dir);
#endif
            // NFSU2_BOOT64_KEYS="7:40,11:40,...": presses keys (USB HID usages; 40 is Enter, 41 Esc, 79..82 right, left, down, up) for 150 ms at those seconds
            // of the run, to walk the menus with no window.
            nfsu2::platform::null::NullInput scripted_input;std::jthread scripted_keys;
            const char* keys=std::getenv("NFSU2_BOOT64_KEYS");
            if(keys && *keys)scripted_keys=std::jthread([&scripted_input,script=std::string(keys)](std::stop_token stop){
                const auto start=std::chrono::steady_clock::now();std::istringstream in(script);std::string item;
                while(std::getline(in,item,',')){
                    double at=0;unsigned key=0;if(std::sscanf(item.c_str(),"%lf:%u",&at,&key)!=2 || key>=nfsu2::platform::kScancodeCount)continue;
                    while(!stop.stop_requested() && std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<at)std::this_thread::sleep_for(std::chrono::milliseconds(5));
                    if(stop.stop_requested())return;
                    for(const bool down:{true,false}){scripted_input.key(key,down,std::chrono::steady_clock::now().time_since_epoch().count());std::this_thread::sleep_for(std::chrono::milliseconds(150));}
                }
            });
            Win32Facade facade(p,options,keys && *keys?&scripted_input:nullptr);
            // DirectSound: the NUE layer over the output the host picks (NFSU2_BOOT64_AUDIO=null|wasapi|nue|auto). Default null: headless, no sound card is opened and
            // the clock keeps real time (a frozen clock keeps the game's audio start-up waiting for ever). The guest's handles mean what the Win32 layer says.
            const nfsu2::platform::audio::GuestHandles handles{[&](uint32_t h){facade.set_event(h);},[&](uint32_t h){return facade.is_window(h);}};
            namespace pa=nfsu2::platform::audio;
#ifdef NFSU2_RUNNER_AUDIO_NUE
            pa::register_nue_host_sink(true);   // no window here: the sink starts NUE for audio only (a host with a window calls nue_init first)
#endif
            pa::HostSink sink_kind=pa::HostSink::null,sink_chosen=pa::HostSink::null;
            if(const char* want=std::getenv("NFSU2_BOOT64_AUDIO")){if(!pa::parse_host_sink(want,sink_kind))throw Fault(std::string("NFSU2_BOOT64_AUDIO: unknown output '")+want+"' (null, wasapi, nue, auto)");}
            std::string sink_note;
            pa::AudioSettings audio;audio.enabled=true;audio.sink_factory=pa::make_host_sink_factory(sink_kind,sink_chosen,sink_note,[](const std::string& t){std::cout<<t<<std::endl;});
            std::cout<<"audio output: "<<pa::host_sink_name(sink_chosen)<<(sink_note.empty()?std::string():" ("+sink_note+")")<<std::endl;
            std::string audio_why;if(!nfsu2::platform::audio::install_dsound(p,audio,[](const std::string& t){std::cout<<t<<std::endl;},audio_why,&handles))std::cout<<"DirectSound not installed: "<<audio_why<<std::endl;
#ifdef NFSU2_HAS_MODS
            // NFSU2_BOOT64_MODS=1: the mods with their default settings (the launcher's [MAIN]/[MISC]/... defaults), as the product installs them before the game runs.
            if(const char* mods=std::getenv("NFSU2_BOOT64_MODS")){
                WidescreenSettings settings;
                if(std::string(mods)=="all"){settings.windowed_mode=1;settings.console_gamma=true;settings.custom_user_directory="UserFiles";}   // every mod that touches the window, the registry and the device
                // NFSU2_BOOT64_PORTRAIT=1: the portrait mode on a 432x960 screen (modules/portrait/portrait.hpp).
                if(const char* portrait=std::getenv("NFSU2_BOOT64_PORTRAIT");portrait && *portrait=='1'){settings.portrait=true;settings.width=432;settings.height=960;settings.force_resolution=true;}
                // NFSU2_BOOT64_FULL_MAP=1: also the full map ([detail] full_map=on, mods_fullmap.cpp), to check that the game still starts with it.
                DetailSettings detail;const char* full_map=std::getenv("NFSU2_BOOT64_FULL_MAP");detail.full_map=full_map && *full_map && *full_map!='0';
                std::cout<<install_widescreen(settings)<<std::endl<<install_detail(detail)<<std::endl;
            }   // opt-in: the engine comparison (fast64_boot) runs the unmodded game
#ifdef NFSU2_RUNNER_CONSOLE_HUB
            if(hub_console && hub_dir){   // after the other mods, as the launcher does
                namespace ch=nfsu2::consolehub;
                const bool ps2=std::string(hub_console)=="ps2";
                const ch::ConsolePlatform console=ps2?ch::ConsolePlatform::ps2:ch::ConsolePlatform::xbox;
                ch::set_detail_state(console,0);ch::set_glyph_state(ps2?ch::GlyphSet::playstation:ch::GlyphSet::xbox);
                nfsu2raw::ConsoleHubAnswers answers{ch::engage_dpad_now,ch::help_glyph_now};
                answers.hide_pc_help_bar=true;
                answers.loading_screen=ch::loading_controller_screen(console);
                static std::string hub_bundle;hub_bundle=(std::filesystem::path(hub_dir)/ch::kHubBundleFolder/ch::hub_bundle_file(console)).string();
                if(std::filesystem::exists(hub_bundle))answers.extra_bundle=hub_bundle.c_str();
                else std::cout<<"console hub: no bundle "<<hub_bundle<<std::endl;
                answers.fill_loading_screen=[](int language,nfsu2raw::LoadingScreenFill& out){
                    const ch::LoadingScreenContent content=ch::loading_screen_now(language,true);
                    if(!content.pad_texture)return false;
                    out.image_object=ch::kLoadingPadObject;out.image_texture=content.pad_texture;out.hide[0]=ch::kLoadingTipObject;
                    for(int n=1;n<=ch::kLoadingCallouts;++n)out.texts[n-1]={ch::callout_object(n),content.callout_keys[n-1]};
                    out.text_count=ch::kLoadingCallouts;return true;
                };
                std::cout<<install_console_hub_details(answers)<<std::endl;
            }
#endif
            // NFSU2_BOOT64_FRAME_WAIT=1: the end-of-frame wait sleeps (mods_pacing.hpp) instead of the game's loop on QueryPerformanceCounter, to compare
            // the CPU a run costs with and without it.
            if(std::getenv("NFSU2_BOOT64_FRAME_WAIT")){
#ifdef NFSU2_RUNNER_AUDIO_NUE
                nue_power_set_timer_resolution(1000);   // as nfsu2_launcher64 with power=performance: the precise sleep needs a 1 ms timer
                std::cout<<install_frame_wait(+[](int64_t ns){nue_sleep_ns(ns,NUE_SLEEP_PRECISE);})<<std::endl;
#else
                std::cout<<install_frame_wait(+[](int64_t ns){std::this_thread::sleep_for(std::chrono::nanoseconds(ns));})<<std::endl;
#endif
            }
#endif
            const auto log=std::filesystem::absolute(argv[2]).parent_path()/"logs/boot64_trace.log";
            std::cout<<"Platform64: "<<facade.installed_report()<<"\ntrace: "<<log<<std::endl;
            try{p.run(std::stoull(argv[4]),log);}catch(const std::exception& e){std::cout<<"STOP "<<e.what()<<"\ninstructions="<<c.instructions<<std::endl;nfsu2::platform::audio::shutdown_dsound([](const std::string& t){std::cout<<t<<std::endl;});return 0;}
            return 0;
        }
#endif
#ifdef NFSU2_HAS_ACTIVE_PLATFORM
        if(argc==5 && std::string(argv[1])=="--boot"){
            Cpu c;ActivePlatform p(c,argv[2],argv[3]);
            const auto log=std::filesystem::absolute(argv[2]).parent_path()/"logs/boot_trace.log";
            std::cout<<"Executing translated PE entry point; trace: "<<log<<std::endl;
#ifdef NFSU2_DIFF_TRACE
            DiffTrace trace;diff_trace=&trace;
            auto report=[&](const char* how){diff_trace=nullptr;std::cout<<"DIFFTRACE boot "<<how<<" instructions="<<trace.instructions<<" exits="<<trace.exits<<std::hex<<" pc_hash="<<trace.pc_hash<<" reg_hash="<<trace.reg_hash<<std::dec<<" EAX="<<uint32_t(r<4>(c,0))<<"\n";};
            try{p.run(std::stoull(argv[4]),log);}catch(const std::exception& e){report(e.what());return 0;}
            report("finished");return 0;
#else
            p.run(std::stoull(argv[4]),log);return 0;
#endif
        }
#endif
        if(argc==3 && std::string(argv[1])=="--hash"){
            std::string text=argv[2];
            if(text.size()>150)throw Fault("the original normalization routine has a fixed 160-byte buffer");
            Cpu c;c.map(0,0x10000);uint32_t data=c.memory.back().base+0x100;c.map(0,0x10000);
            std::memcpy(c.pointer(data,text.size()+1),text.c_str(),text.size()+1);
            const uint32_t sp=c.memory.back().base+0x8000,stop=0xdead0000;
            wr<4>(c,16,sp);wm<4>(c,sp,stop);wm<4>(c,sp+4,data);c.pc=0x00575330;
            auto steps=run(c,stop,5000000);
            std::printf("%08x (%llu statically translated instructions)\n",uint32_t(r<4>(c,0)),static_cast<unsigned long long>(steps));
            return 0;
        }
        if(argc==4 && std::string(argv[1])=="--bench-hash"){
            // Throughput of a real translated routine with calls, loops and table lookups (no platform, no window).
            std::string text=argv[2];const unsigned repeat=unsigned(std::stoul(argv[3]));
            if(text.size()>150)throw Fault("the original normalization routine has a fixed 160-byte buffer");
            Cpu c;c.map(0,0x10000);uint32_t data=c.memory.back().base+0x100;c.map(0,0x10000);
            std::memcpy(c.pointer(data,text.size()+1),text.c_str(),text.size()+1);
            const uint32_t sp=c.memory.back().base+0x8000,stop=0xdead0000;
            uint64_t total=0;uint32_t result=0;
#ifdef NFSU2_DIFF_TRACE
            DiffTrace trace;   // only counted when NFSU2_BENCH_TRACE is set: tracing slows the reference engine
            if(std::getenv("NFSU2_BENCH_TRACE"))diff_trace=&trace;
#endif
#ifdef NFSU2_NATIVE32
            BenchSampler sampler("bench-hash");   // NFSU2_BENCH_SAMPLE=1
#endif
            const auto started=std::chrono::steady_clock::now();
            for(unsigned i=0;i<repeat;++i){
                wr<4>(c,16,sp);wm<4>(c,sp,stop);wm<4>(c,sp+4,data);c.pc=0x00575330;
                total+=run(c,stop,5000000);result=uint32_t(r<4>(c,0));
            }
            const double seconds=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
#ifdef NFSU2_DIFF_TRACE
            diff_trace=nullptr;std::printf("page exits per call: %.1f",double(trace.exits)/repeat);
#endif
            std::printf("%08x %llu instructions, %.1f ms, %.1f M instr/s\n",result,static_cast<unsigned long long>(total),seconds*1000,double(total)/seconds/1e6);
            return 0;
        }
        std::cout<<"NFSU2 raw static recompilation\n"
          <<"Input SHA-256: "<<input_sha256<<"\n"
          <<"Identified functions: "<<function_count<<"\n"
          <<"Translated x86 instructions: "<<instruction_count<<"\n"
          <<"Lowered SLEIGH operations: "<<pcode_count<<"\n"
          <<"Original x86 execution fallback: none\n"
          <<"Status: static translation with Windows bridge; real-entry boot is under investigation.\n"
          <<"Menu/racing/full physics/cars/audio acceptance is still pending.\n"
          <<"Usage: speed_raw --hash <resource-path> | --boot <export-dir> <game-dir> <budget>\n";
        return argc==1 || (argc==2 && std::string(argv[1])=="--info") ? 0:2;
    }catch(const std::exception& e){std::cerr<<"raw translation fault: "<<e.what()<<"\n";return 1;}
}
