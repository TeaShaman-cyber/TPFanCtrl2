#include "smart_live.h"
#include <cassert>
using namespace smart_policy;
static constexpr const char* residency_config="100 6000 30000 3500 85 78 5000 2000 60000 ; 60 0 76 0 78 2550 82 3050 84 3300 ; 0 0 1 2550 2 3050 3 3300";
static Action residency_step(Live& p, unsigned long long t, int temp=70, int l=1, bool ack=true, bool valid=true, bool epoch=true) {
    cpu_msr::Frame f{};f.valid=valid;f.package=temp;f.hottest=temp;f.time_ms=t;
    return p.evaluate(t,f,0,l,epoch,ack,true);
}
static Live residency_policy(){
    Live p;
    assert(p.configure(residency_config));return p;
}
static void test_stop_residency(){
    Config parsed{};
    const std::string enabled=residency_config;
    const auto offset=enabled.find("60000 ;");
    assert(offset!=std::string::npos);
    auto legacy=enabled; legacy.erase(offset,6);
    auto disabled=enabled; disabled.replace(offset,5,"0");
    auto negative=enabled; negative.replace(offset,5,"-1");
    auto trailing=enabled; trailing.replace(offset,5,"60000 1");
    assert(parse_shadow_config(enabled,parsed) && parsed.min_stop_residency_ms==60000);
    assert(parse_shadow_config(legacy,parsed) && parsed.min_stop_residency_ms==0);
    assert(parse_shadow_config(disabled,parsed) && parsed.min_stop_residency_ms==0);
    assert(!parse_shadow_config(negative,parsed));
    assert(!parse_shadow_config(trailing,parsed));
    for (const auto& config : {legacy,disabled}) {
        Live unchanged; assert(unchanged.configure(config));
        for (unsigned t=1000;t<31000;t+=1000) assert(residency_step(unchanged,t).kind==Kind::Hold);
        const auto stop=residency_step(unchanged,31000);
        assert(stop.kind==Kind::Level && stop.level==0);
    }
    auto p=residency_policy();
    for(unsigned t=1000;t<61000;t+=1000)assert(residency_step(p,t).kind==Kind::Hold);
    auto a=residency_step(p,61000);assert(a.kind==Kind::Level&&a.level==0&&a.reason==Reason::FallDwell);
    auto raw=residency_policy();residency_step(raw,1000);a=residency_step(raw,2000,86);
    assert(a.kind==Kind::Level&&a.level==7&&a.reason==Reason::UrgentTemperature);
    auto bad=residency_policy();residency_step(bad,1000);a=residency_step(bad,2000,70,1,true,false);
    assert(a.kind==Kind::Level&&a.level==7&&a.reason==Reason::InvalidInput);
    auto gap=residency_policy();
    for(unsigned t=1000;t<=31000;t+=1000)assert(residency_step(gap,t).kind==Kind::Hold);
    for(unsigned t=40000;t<100000;t+=1000)assert(residency_step(gap,t).kind==Kind::Hold);
    a=residency_step(gap,100000);assert(a.kind==Kind::Level&&a.level==0);
    auto reset=residency_policy();
    for(unsigned t=1000;t<=31000;t+=1000)assert(residency_step(reset,t).kind==Kind::Hold);
    reset.reset();
    for(unsigned t=32000;t<92000;t+=1000)assert(residency_step(reset,t).kind==Kind::Hold);
    a=residency_step(reset,92000);assert(a.kind==Kind::Level&&a.level==0);
    auto down=residency_policy();
    for(unsigned t=1000;t<31000;t+=1000)assert(residency_step(down,t,65,2).kind==Kind::Hold);
    a=residency_step(down,31000,65,2);assert(a.kind==Kind::Level&&a.level==1);
    auto off=residency_policy();residency_step(off,1000,70,0);a=residency_step(off,5000,70,0);assert(a.kind==Kind::Level&&a.level==1&&a.reason==Reason::Restart);
    auto mismatch=residency_policy();residency_step(mismatch,1000);a=residency_step(mismatch,2000,70,1,false);assert(a.kind==Kind::Firmware);
    auto rollback=residency_policy();residency_step(rollback,2000);a=residency_step(rollback,1000);assert(a.kind==Kind::Firmware&&a.reason==Reason::PollDiscontinuity);

}

int main(){
    test_stop_residency();
    Live live;
    const char* cfg="50 3000 10000 2000 85 70 5000 ; 40 2500 80 4000 ; 1 2500 2 3000 3 3500 4 4000";
    assert(live.configure(cfg));
    cpu_msr::Frame f{};
    f.valid=true;f.package=70;f.hottest=75;
    auto eval=[&](uint64_t t,int level,bool epoch,bool ack,bool active){
        f.time_ms=t;return live.evaluate(t,f,0,level,epoch,ack,active);
    };
    for(uint64_t t=1000;t<=3000;t+=1000)assert(eval(t,1,true,true,true).kind==Kind::Hold);
    auto a=eval(4000,1,true,true,true);assert(a.kind==Kind::Level && a.level==2);
    assert(eval(5000,1,true,false,true).kind==Kind::Hold);
    assert(eval(6000,2,true,true,true).kind==Kind::Hold);
    assert(eval(7000,2,true,true,false).kind==Kind::Hold);
    auto invalid_epoch=eval(8000,2,false,true,true); assert(invalid_epoch.kind==Kind::Level && invalid_epoch.level==7);
    // Each emergency path exposes the actual reason, not a generic thermal label.
    auto check=[&](uint64_t now, uint64_t sampled, int temp, bool valid,
                   bool epoch, bool ack, int level, Reason reason) {
        Live fresh;
        assert(fresh.configure(cfg));
        cpu_msr::Frame frame{};
        frame.valid=valid; frame.time_ms=sampled;
        frame.package=temp; frame.hottest=temp;
        DecisionInput input{};
        auto result=fresh.evaluate(now,frame,0,level,epoch,ack,true,&input);
        const bool thermal = reason==Reason::UrgentTemperature || reason==Reason::InvalidInput;
        assert(result.kind==(thermal?Kind::Level:Kind::Firmware) && result.reason==reason);
        if (thermal) assert(result.level==7);
        assert(input.now==now && input.cpu_time==sampled && input.cpu_valid==valid);
        assert(input.epoch==epoch && input.acknowledged==ack && input.level==level);
        assert(input.selected==(input.valid?temp:0));
    };
    check(1000,1000,85,true,true,true,1,Reason::UrgentTemperature);
    check(1000,1000,60,false,true,true,1,Reason::InvalidInput);
    check(1000,499,60,true,true,true,1,Reason::InvalidInput);
    check(1000,1001,60,true,true,true,1,Reason::InvalidInput);
    check(1000,1000,60,true,false,true,1,Reason::InvalidInput);
    check(1000,1000,60,true,true,false,1,Reason::UnconfirmedLevel);
    check(1000,1000,60,true,true,true,7,Reason::LevelOutsideCalibration);
    // Fanless-first live policy keeps normal thermal control on-host.
    // Level 0 is a real stopped-fan state; urgent/invalid thermal input
    // escalates to host level 7 instead of handing control to firmware.
    const char* fanless_cfg =
        "100 6000 30000 2000 85 78 5000 2000 ; "
        "60 0 76 0 78 2550 82 3050 84 3300 ; "
        "0 0 1 2550 2 3050 3 3300";
    Live fanless;
    assert(fanless.configure(fanless_cfg));
    cpu_msr::Frame ff{};
    ff.valid=true; ff.time_ms=1000; ff.package=68; ff.hottest=69;
    auto fa=fanless.evaluate(1000,ff,67,0,true,true,true);
    assert(fa.kind==Kind::Hold);
    ff.time_ms=2000; ff.package=85; ff.hottest=85;
    fa=fanless.evaluate(2000,ff,84,0,true,true,true);
    assert(fa.kind==Kind::Level && fa.level==7 && fa.reason==Reason::UrgentTemperature);

    // A one-poll 79C spike must not restart a stopped fan. The normal
    // temperature-dependent rise dwell already accelerates sustained heat.
    Live spike;
    assert(spike.configure(fanless_cfg));
    ff.valid=true; ff.time_ms=1000; ff.package=65; ff.hottest=65;
    assert(spike.evaluate(1000,ff,65,0,true,true,true).kind==Kind::Hold);
    ff.time_ms=2000; ff.package=79; ff.hottest=79;
    fa=spike.evaluate(2000,ff,70,0,true,true,true);
    assert(fa.kind==Kind::Hold);
    ff.time_ms=3000; ff.package=66; ff.hottest=66;
    assert(spike.evaluate(3000,ff,66,0,true,true,true).kind==Kind::Hold);

    // Sustained 82C demand should still restart quickly via hot-rise dwell,
    // while urgent temperature remains an immediate emergency path.
    Live sustained;
    assert(sustained.configure(fanless_cfg));
    ff.time_ms=1000; ff.package=65; ff.hottest=65;
    assert(sustained.evaluate(1000,ff,65,0,true,true,true).kind==Kind::Hold);
    for (uint64_t t : {2000ULL,3000ULL,4000ULL}) {
        ff.time_ms=t; ff.package=82; ff.hottest=82;
        assert(sustained.evaluate(t,ff,70,0,true,true,true).kind==Kind::Hold);
    }
    ff.time_ms=5000; ff.package=82; ff.hottest=82;
    fa=sustained.evaluate(5000,ff,70,0,true,true,true);
    assert(fa.kind==Kind::Level && fa.level==1 && fa.reason==Reason::RiseDwell);

    // Live 2026-11-30 shape: once upward demand has started, brief samples
    // inside the hysteresis deadband must not erase all rise credit. This is
    // distinct from a true cool reversal such as the one-poll spike test above.
    Live noisy_rise;
    assert(noisy_rise.configure(fanless_cfg));
    ff.valid=true; ff.time_ms=1000; ff.package=71; ff.hottest=71;
    assert(noisy_rise.evaluate(1000,ff,70,0,true,true,true).kind==Kind::Hold);
    const int noisy_temps[] = {79,79,77,77,80,77,82,83,78,84};
    Action noisy_action{Kind::Hold,-1};
    int noisy_request_temp=0;
    uint64_t noisy_time=2000;
    for (int temp : noisy_temps) {
        ff.time_ms=noisy_time; ff.package=temp; ff.hottest=temp;
        noisy_action=noisy_rise.evaluate(noisy_time,ff,70,0,true,true,true);
        if (noisy_action.kind==Kind::Level) {
            noisy_request_temp=temp;
            break;
        }
        noisy_time+=1000;
    }
    assert(noisy_action.kind==Kind::Level);
    assert(noisy_action.level==1 && noisy_action.reason==Reason::RiseDwell);
    assert(noisy_request_temp==82);

    // A genuinely late observation while stopped remains conservative.
    Live late_stop;
    assert(late_stop.configure(fanless_cfg));
    ff.time_ms=1000; ff.package=65; ff.hottest=65;
    assert(late_stop.evaluate(1000,ff,65,0,true,true,true).kind==Kind::Hold);
    ff.time_ms=4001; ff.package=65; ff.hottest=65;
    fa=late_stop.evaluate(4001,ff,65,0,true,true,true);
    assert(fa.kind==Kind::Level && fa.level==1 && fa.reason==Reason::Restart);

    Live invalid_host;
    assert(invalid_host.configure(fanless_cfg));
    ff.valid=false; ff.time_ms=3000; ff.package=0; ff.hottest=0;
    fa=invalid_host.evaluate(3000,ff,67,0,true,true,true);
    assert(fa.kind==Kind::Level && fa.level==7 && fa.reason==Reason::InvalidInput);

    Live timed; assert(timed.configure(cfg));
    f.package=60; f.hottest=60; f.time_ms=1000;
    assert(timed.evaluate(1000,f,0,1,true,true,true).kind==Kind::Hold);
    f.time_ms=3100; DecisionInput input{};
    assert(timed.evaluate(3100,f,0,1,true,true,true,&input).reason==Reason::PollGapReanchor);
    assert(input.gap==2100 && input.selected==60 && input.valid);
    timed.reset(); f.time_ms=4000;
    assert(timed.evaluate(4000,f,0,1,true,true,true).kind==Kind::Hold);
    assert(timed.evaluate(4000,f,0,1,true,true,true,&input).reason==Reason::PollDiscontinuity);
    assert(input.gap==0);
    for (int scenario=0; scenario<2; ++scenario) {
        Live laptop;
        assert(laptop.configure("100 6000 12000 2000 85 70 5000 2000 ; 60 2550 70 2550 80 3650 84 4150 ; 1 2550 2 3050 3 3300 4 3650 5 4150"));
        f.package=66; f.hottest=66; f.time_ms=1000;
        assert(laptop.evaluate(1000,f,69,1,true,true,true).kind==Kind::Hold);
        uint64_t now=scenario?3828:3640;
        f.package=scenario?76:66; f.hottest=scenario?77:66;
        f.time_ms=now-(scenario?63:15);
        auto action=laptop.evaluate(now,f,scenario?64:69,1,true,true,true,&input);
        assert(action.kind==Kind::Hold && action.reason==Reason::PollGapReanchor);
        assert(input.gap==(scenario?2828:2640) && input.selected==(scenario?77:69));
    }
    Live pending; assert(pending.configure(cfg));
    f.package=75; f.hottest=75;
    for(uint64_t t=1000;t<=4000;t+=1000){f.time_ms=t; a=pending.evaluate(t,f,0,1,true,true,true);}
    assert(a.kind==Kind::Level && a.reason==Reason::RiseDwell);
    f.time_ms=5000; assert(pending.evaluate(5000,f,0,1,true,false,true).kind==Kind::Hold);
    f.time_ms=6000; assert(pending.evaluate(6000,f,0,1,true,false,true).reason==Reason::PendingTimeout);
    Live mismatch; assert(mismatch.configure(cfg));
    for(uint64_t t=1000;t<=4000;t+=1000){f.time_ms=t; a=mismatch.evaluate(t,f,0,1,true,true,true);}
    f.time_ms=5000; assert(mismatch.evaluate(5000,f,0,1,true,true,true).reason==Reason::PendingMismatch);
    assert(!live.configure(cfg));
    assert(eval(9000,2,true,true,true).kind==Kind::Hold);
}
