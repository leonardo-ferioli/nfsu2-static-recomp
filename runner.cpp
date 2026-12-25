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
#include "console_hub_answers.hpp"
#include "console_hub_live.hpp"
#endif
#endif
#include "win32_facade.hpp"
#include "platform/null/null_services.hpp"
#include "platform/audio/dsound_install.hpp"
#include "platform/audio/host_sink.hpp"
#ifdef NFSU2_RUNNER_AUDIO_NUE
#include "platform/audio/nue/nue_sink.hpp"
#include "nue/core.h"
#include "nue/power.h"
#endif
#endif
#include <algorithm>
#include <chrono>
#include <thread>
#include <mutex>
#include <map>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <iostream>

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
#ifdef NFSU2_RUNNER_CONSOLE_HUB
            // NFSU2_BOOT64_CONSOLE_HUB=pc|xbox|ps2 with NFSU2_BOOT64_CONSOLE_HUB_DIR=<the hubs folder (console hubs)>: the console hub as the launcher installs
            // it, with no window: the game's own files, the consoles' screens, icons and loading screens from the module's files of both
            // consoles (tools/test_console_hub_boot.py). NFSU2_BOOT64_CONSOLE_HUB_SWITCH=<seconds>: the profile also goes round pc, xbox, ps2
            // every so many seconds while the game runs, as a pad plugged in and out would make it.
            const char* hub_console=std::getenv("NFSU2_BOOT64_CONSOLE_HUB");const char* hub_dir=std::getenv("NFSU2_BOOT64_CONSOLE_HUB_DIR");
#endif
            // NFSU2_BOOT64_INPUT=<script>: a keyboard and pads played from a script, so a run with no window can go through the menus and
            // into a race. Steps "when:what=value" separated by ';', run in order. when: seconds from the start; +seconds after the
            // step before; or <package>+seconds, that long after the game next opens that screen (UI_Main.fng+2; an opening counts for one
            // wait; with the console hub, which sees the game fetch its packages; 40 s at most, and the run goes on). what: key=<name or
            // 0x usage> (enter, esc, up, down, left, right, space, f9; pressed and let go), pad=xbox|ps (a pad is plugged in; the first is
            // pad 1), button=<pad>,<button> and hat=<pad>,<mask: 1 up, 2 right, 4 down, 8 left> (pressed and let go), axis=<pad>,<axis>,<value>
            // (left there), unplug=<pad>. A
            // press may end in ><package>: it is repeated every eight seconds until the game opens that screen (a screen takes no key
            // while it comes in), ten times at most.
            // With NFSU2_BOOT64_CONSOLE_HUB=auto the front end follows them. Times alone do not hold on a busy machine: wait for screens.
            const char* input_script=std::getenv("NFSU2_BOOT64_INPUT");
            // NFSU2_BOOT64_APPDATA=<folder>: the folder the game takes for its local application data (its saved profiles), as the launcher
            // gives it one; without it the game finds no place for its saves and its first screen never goes on.
            if(const char* app_data=std::getenv("NFSU2_BOOT64_APPDATA"))options.app_data_path=app_data;
            std::unique_ptr<nfsu2::platform::null::NullInput> scripted;
            if(input_script || (std::getenv("NFSU2_BOOT64_CONSOLE_HUB") && std::string(std::getenv("NFSU2_BOOT64_CONSOLE_HUB"))=="auto"))scripted=std::make_unique<nfsu2::platform::null::NullInput>();
            Win32Facade facade(p,options,scripted.get());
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
                // NFSU2_BOOT64_FULL_MAP=1: also the full map ([detail] full_map=on, mods_fullmap.cpp), to check that the game still starts with it.
                DetailSettings detail;const char* full_map=std::getenv("NFSU2_BOOT64_FULL_MAP");detail.full_map=full_map && *full_map && *full_map!='0';
                std::cout<<install_widescreen(settings)<<std::endl<<install_detail(detail)<<std::endl;
            }   // opt-in: the engine comparison (fast64_boot) runs the unmodded game
#ifdef NFSU2_RUNNER_CONSOLE_HUB
            if(hub_console && hub_dir){   // after the other mods, as the launcher does
                namespace ch=nfsu2::consolehub;
                const std::string wanted=hub_console;
                const ch::ConsolePlatform console=wanted=="ps2"?ch::ConsolePlatform::ps2:wanted=="xbox"?ch::ConsolePlatform::xbox:ch::ConsolePlatform::pc;
                const auto glyphs_of_console=[](ch::ConsolePlatform c){return c==ch::ConsolePlatform::ps2?ch::GlyphSet::playstation:c==ch::ConsolePlatform::xbox?ch::GlyphSet::xbox:ch::GlyphSet::pc;};
                ch::ConsoleHubSettings settings;settings.enabled=true;settings.profile=console;settings.folder=hub_dir;
                settings.profile_setting=wanted=="auto"?ch::ProfileSetting::automatic:wanted=="ps2"?ch::ProfileSetting::ps2:wanted=="xbox"?ch::ProfileSetting::xbox:ch::ProfileSetting::pc;
                static std::unique_ptr<ch::LivePads> pads;   // auto: the front end follows the scripted devices, as the launcher's follows the real ones
                if(wanted=="auto")pads=std::make_unique<ch::LivePads>(settings,*scripted,[](const std::string& line){std::cout<<line<<std::endl;});
                else{ch::set_detail_state(console,0);ch::set_glyph_state(glyphs_of_console(console));}
                std::vector<std::string> missing;
                const std::vector<ch::OwnFile> own=ch::own_files(settings,{},{},&missing);
                for(const std::string& line:missing)std::cout<<"console hub: "<<line<<std::endl;
                std::cout<<install_console_hub_details(ch::console_hub_answers(own))<<std::endl;
                if(const char* every=std::getenv("NFSU2_BOOT64_CONSOLE_HUB_SWITCH")){
                    const int seconds=(std::max)(1,std::atoi(every));
                    std::thread([seconds,console,glyphs_of_console]{
                        const ch::ConsolePlatform round[]={ch::ConsolePlatform::pc,ch::ConsolePlatform::xbox,ch::ConsolePlatform::ps2};
                        size_t at=0;while(round[at]!=console)++at;
                        for(;;){
                            std::this_thread::sleep_for(std::chrono::seconds(seconds));
                            at=(at+1)%std::size(round);
                            ch::set_detail_state(round[at],0);ch::set_glyph_state(glyphs_of_console(round[at]));
                            std::cout<<"console hub: profile is now "<<ch::name(round[at])<<std::endl;
                        }
                    }).detach();
                }
            }
#endif
            if(input_script){   // the script's steps, in order
                struct Step{std::string screen;bool relative;double seconds;std::string what,value,until,text;};
                std::vector<Step> steps;
                std::string text=input_script;
                for(size_t from=0;from<=text.size();){
                    const size_t end=(std::min)(text.find(';',from),text.size());
                    const std::string step=text.substr(from,end-from);from=end+1;
                    const size_t colon=step.find(':'),equals=step.find('=');
                    if(colon==std::string::npos || equals==std::string::npos || equals<colon)continue;
                    std::string when=step.substr(0,colon),screen;
                    const size_t plus=when.rfind('+');
                    if(plus!=std::string::npos){screen=when.substr(0,plus);when=when.substr(plus+1);}
                    std::string value=step.substr(equals+1),until;
                    if(const size_t arrow=value.find('>');arrow!=std::string::npos){until=value.substr(arrow+1);value=value.substr(0,arrow);}
                    steps.push_back({screen,plus!=std::string::npos && screen.empty(),std::atof(when.c_str()),step.substr(colon+1,equals-colon-1),value,until,step});
                }
                std::thread([steps,input=scripted.get()]{
                    using clock=std::chrono::steady_clock;
                    const auto start=clock::now();
                    const auto now_ns=[start]{return int64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now()-start).count());};
                    const auto later=[](double seconds){return std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(seconds));};
                    std::vector<nfsu2::platform::GamepadId> plugged;
                    std::map<std::string,int> counted;   // the openings of a screen that earlier waits took
                    auto last=start;
                    for(const Step& step:steps){
                        if(!step.screen.empty()){
#ifdef NFSU2_RUNNER_CONSOLE_HUB
                            const auto give_up=clock::now()+std::chrono::seconds(40);
                            int& taken=counted[step.screen];
                            while(nfsu2raw::console_hub_times_opened(step.screen.c_str())<=taken && clock::now()<give_up)std::this_thread::sleep_for(std::chrono::milliseconds(50));
                            if(nfsu2raw::console_hub_times_opened(step.screen.c_str())<=taken)std::cout<<"input script: waited in vain for "<<step.screen<<std::endl;
                            taken=nfsu2raw::console_hub_times_opened(step.screen.c_str());
#endif
                            std::this_thread::sleep_for(later(step.seconds));
                        }else if(step.relative)std::this_thread::sleep_until(last+later(step.seconds));
                        else std::this_thread::sleep_until(start+later(step.seconds));
                        for(int press=0;press<10;++press){
                            if(step.what=="key"){
                                static const std::pair<const char*,uint32_t> names[]={{"enter",0x28},{"esc",0x29},{"space",0x2C},{"right",0x4F},{"left",0x50},{"down",0x51},{"up",0x52},{"f9",0x42}};
                                uint32_t code=uint32_t(std::strtoul(step.value.c_str(),nullptr,0));
                                for(const auto& [name,usage]:names)if(step.value==name)code=usage;
                                if(code){input->key(code,true,now_ns());std::this_thread::sleep_for(std::chrono::milliseconds(150));input->key(code,false,now_ns());}
                            }else if(step.what=="pad"){
                                nfsu2::platform::GamepadInfo info;
                                const bool ps=step.value=="ps";
                                info.name=ps?"Wireless Controller":"Xbox One Controller";info.vendor_id=ps?0x054C:0x045E;info.product_id=ps?0x09CC:0x02EA;info.xbox_style=!ps;
                                info.axes=6;info.buttons=16;info.hats=1;
                                plugged.push_back(input->add_pad(info));
                            }else if(step.what=="button" || step.what=="hat" || step.what=="axis" || step.what=="unplug"){
                                const size_t which=size_t(std::atoi(step.value.c_str()));
                                const size_t comma=step.value.find(',');
                                const uint32_t number=comma==std::string::npos?0u:uint32_t(std::atoi(step.value.c_str()+comma+1));
                                if(which>=1 && which<=plugged.size()){
                                    const nfsu2::platform::GamepadId pad=plugged[which-1];
                                    if(step.what=="unplug")input->remove_pad(pad,now_ns());
                                    else if(step.what=="axis"){   // <pad>,<axis>,<value>: stays there until another step moves it
                                        const size_t second=comma==std::string::npos?comma:step.value.find(',',comma+1);
                                        if(second!=std::string::npos)input->pad_axis(pad,number,int16_t(std::atoi(step.value.c_str()+second+1)),now_ns());
                                    }
                                    else if(step.what=="button"){input->pad_button(pad,number,true,now_ns());std::this_thread::sleep_for(std::chrono::milliseconds(150));input->pad_button(pad,number,false,now_ns());}
                                    else{input->pad_hat(pad,0,uint8_t(number),now_ns());std::this_thread::sleep_for(std::chrono::milliseconds(150));input->pad_hat(pad,0,0,now_ns());}
                                }
                            }
                            if(step.until.empty())break;
#ifdef NFSU2_RUNNER_CONSOLE_HUB
                            const auto again=clock::now()+std::chrono::seconds(8);
                            const int taken=counted[step.until];
                            while(nfsu2raw::console_hub_times_opened(step.until.c_str())<=taken && clock::now()<again)std::this_thread::sleep_for(std::chrono::milliseconds(50));
                            if(nfsu2raw::console_hub_times_opened(step.until.c_str())>taken)break;
#else
                            break;
#endif
                        }
                        last=clock::now();
                        std::cout<<"input script: "<<step.text<<std::endl;
                    }
                }).detach();
            }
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
