void deliver(FANCONTROL& f, WPARAM ok){worker_exit=ok;f.OnNewData(ok);}
int main(){
    {reset_fixture();FANCONTROL f;f.hThread=0;f.delegated=true;
     f.GetDataMessage();f.PollTimerTick();
     assert(f.workers_created==0&&poll_posts==0&&f.commands.empty());
     assert(!f.TryClose()&&f.rpm_stops==1&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.CurrentMode=3;manual="2800 RPM";f.rpm_start_ok=true;f.E490RpmEnabled=true;
     assert(f.RunManualDialogControl(false)&&f.rpm_starts==1&&f.delegated&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.CurrentMode=3;manual="2800 RPM";
     assert(!f.RunManualDialogControl(false)&&f.rpm_starts==0&&f.commands.empty());}

    // No message delivered: timer reaps only a completed worker.
    {reset_fixture();FANCONTROL f;f.Log2csv=1;wait_result=WAIT_TIMEOUT;f.PollTimerTick();
     assert(f.hThread==1&&poll_posts==0&&closes==0&&f.csv_calls==1);
     wait_result=WAIT_OBJECT_0;f.PollTimerTick();
     assert(f.hThread==0&&f.joint_ok==1&&poll_posts==0&&f.csv_calls==2);
     f.OnNewData(1);assert(f.joint_ok==1&&closes==1);
     f.PollTimerTick();assert(poll_posts==1&&f.csv_calls==3);}
    {reset_fixture();FANCONTROL f;g_clientMode=true;f.hThread=0;f.PollTimerTick();
     assert(f.ipc_pulls==1&&poll_posts==0&&closes==0);}

    // A stale wakeup must not wait for or accept a still-running worker.
    {reset_fixture();FANCONTROL f;wait_result=WAIT_TIMEOUT;f.OnNewData(1);
     assert(last_wait_ms==0&&f.hThread==1&&closes==0&&f.commands.empty()&&shared.stateSeq==0);}
    // A message's payload may belong to a previous worker; use exit status.
    {reset_fixture();FANCONTROL f;worker_exit=0;f.OnNewData(1);
     assert(f.ReadErrorCount==1&&f.joint_fail==1&&shared.stateSeq==0);}
    {reset_fixture();FANCONTROL f;worker_exit=1;f.OnNewData(0);
     assert(f.ReadErrorCount==0&&f.joint_ok==1&&shared.stateSeq==1);}
    {reset_fixture();FANCONTROL f;exit_query_ok=false;f.OnNewData(1);
     assert(f.hThread==0&&closes==1&&f.ReadErrorCount==1&&shared.stateSeq==0);}
    {reset_fixture();FANCONTROL f;worker_exit=259;f.OnNewData(1);
     assert(f.ReadErrorCount==1&&shared.stateSeq==0);}

    // A close request must not block the dialog on a running worker.
    {reset_fixture();FANCONTROL f;wait_result=WAIT_TIMEOUT;
     assert(!f.TryClose()&&last_wait_ms==0&&f.m_needClose);
     assert(f.hThread==1&&closes==0&&f.EcAccess.calls==0&&f.commands.empty());
     f.PollTimerTick();assert(f.hThread==1&&poll_posts==0&&f.commands.empty());
     wait_result=WAIT_OBJECT_0;f.PollTimerTick();
     assert(f.hThread==0&&closes==1&&f.commands==std::vector<int>{128});
     f.PollTimerTick();assert(poll_posts==0&&f.commands.size()==1);}
    // Fast timer retries a pending close independently of the poll cycle.
    {reset_fixture();FANCONTROL f;wait_result=WAIT_TIMEOUT;assert(!f.TryClose());
     wait_result=WAIT_OBJECT_0;assert(f.OnTimer(2)==0);
     assert(f.m_closeCommitted&&f.commands==std::vector<int>{128});}
    // Genuine OS session end keeps the legacy synchronous worker join.
    {reset_fixture();FANCONTROL f;f.EndSessionMessage(1);
     assert(last_wait_ms==INFINITE&&f.m_closeCommitted&&f.commands==std::vector<int>{128});}
    // A cancelled OS session end must not initiate closing.
    {reset_fixture();FANCONTROL f;f.EndSessionMessage(0);
     assert(!f.m_needClose&&f.hThread==1&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.Runs_as_service=true;f.EndSessionMessage(1);
     assert(!f.m_needClose&&f.commands.empty());}
    // A failed BIOS handback remains pending even without a worker.
    {reset_fixture();FANCONTROL f;f.hThread=0;f.command_ok=false;
     assert(!f.TryClose()&&f.m_needClose&&f.commands.size()==1);
     f.command_ok=true;f.PollTimerTick();
     assert(f.commands==std::vector<int>({128,128})&&poll_posts==0);}
    // A worker completion during shutdown is not a normal control poll.
    {reset_fixture();FANCONTROL f;wait_result=WAIT_TIMEOUT;
     assert(!f.TryClose());wait_result=WAIT_OBJECT_0;deliver(f,1);
     assert(f.hThread==0&&closes==1&&f.commands==std::vector<int>{128});
     assert(shared.stateSeq==0&&f.temp_observes==0&&f.joint_ok==0);}
    // Failed dismissal post: retry without repeating the confirmed handback.
    {reset_fixture();FANCONTROL f;dismiss_post_ok=false;
     assert(!f.TryClose()&&f.m_needClose&&!f.m_closeCommitted&&f.FinalSeen);
     assert(f.hThread==0&&closes==1&&dismiss_posts==1&&timer_kills==0);
     f.GetDataMessage();assert(f.workers_created==0&&poll_posts==0&&timer_kills==0);
     dismiss_post_ok=true;f.PollTimerTick();
     assert(f.m_closeCommitted&&dismiss_posts==3&&timer_kills==4&&f.commands==std::vector<int>{128});
     f.PollTimerTick();f.GetDataMessage();assert(dismiss_posts==3&&timer_kills==4&&poll_posts==0&&f.workers_created==0);}

    // Queued requests and the first service-stop request use the actual
    // production WM__GETDATA dispatch case, including normal controls.
    {reset_fixture();FANCONTROL f;f.hThread=0;f.GetDataMessage();
     assert(f.workers_created==1&&f.hThread==2&&f.JointPollSeq==1);}
    {reset_fixture();FANCONTROL f;f.hThread=0;f.FanCommandPending=true;f.GetDataMessage();
     assert(f.workers_created==1&&!f.R17FloorAdmitted);}
    {reset_fixture();FANCONTROL f;f.hThread=0;f.GetDataMessage();
     assert(f.workers_created==1&&f.R17FloorAdmitted);}
    {reset_fixture();FANCONTROL f;g_clientMode=true;f.hThread=0;f.GetDataMessage();
     assert(f.client_requests==1&&f.workers_created==0);}
    {reset_fixture();FANCONTROL f;service_stop=true;wait_result=WAIT_TIMEOUT;f.GetDataMessage();
     assert(f.m_needClose&&f.workers_created==0&&f.hThread==1&&last_wait_ms==0);}
    {reset_fixture();FANCONTROL f;g_clientMode=true;f.hThread=0;assert(f.TryClose());
     f.GetDataMessage();assert(f.client_requests==0&&f.commands.empty()&&dismiss_posts==1);}
    {reset_fixture();FANCONTROL f;f.ActiveMode=0;assert(f.TryClose());
     assert(f.commands.empty()&&f.hThread==0&&closes==1&&dismiss_posts==1);}

    // Unjoined worker still owns the sampled state. Do not act on it.
    {reset_fixture();FANCONTROL f;manual="2";wait_result=0xffffffff;deliver(f,1);
     assert(f.hThread==1&&closes==0&&f.commands.empty()&&f.thermal_qualifies==0&&shared.stateSeq==0);}
    {reset_fixture();FANCONTROL f;wait_result=0xffffffff;
     assert(!f.TryClose()&&f.m_needClose&&last_wait_ms==0&&f.hThread==1&&closes==0&&f.EcAccess.calls==0&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;assert(f.TryClose());assert(f.hThread==0&&closes==1);
     deliver(f,1);assert(f.commands==std::vector<int>{128}&&shared.stateSeq==0);}
    {reset_fixture();FANCONTROL f;f.hThread=0;assert(f.TryClose());assert(closes==0);}
    {reset_fixture();FANCONTROL f;f.EcAccess.available=false;assert(!f.TryClose());
     assert(f.hThread==1&&closes==0&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.command_ok=false;assert(!f.TryClose());
     assert(f.hThread==1&&closes==0&&f.EcAccess.unlocks==1);}

    {reset_fixture();FANCONTROL f;deliver(f,1);
     assert(f.hThread==0&&closes==1&&f.temp_observes==1&&f.joint_ok==1);
     assert(fields[8102]=="2396 RPM D"&&f.fan1speed==2395);
     assert(f.ReadErrorCount==0&&f.commands.empty()&&shared.stateSeq==1);}
    {reset_fixture();FANCONTROL f;f.EcTachFrame={};deliver(f,0);
     assert(f.ReadErrorCount==1&&f.joint_fail==1&&stale_calls==1&&fields[8102]=="-- RPM");
     assert(f.commands.empty()&&shared.stateSeq==0);}
    {reset_fixture();FANCONTROL f;deliver(f,1);
     f.hThread=1;f.EcTachFrame={};tick=2300;deliver(f,0);
     assert(fields[8102]=="2396 ~1s"&&f.ReadErrorCount==1);}
    {reset_fixture();FANCONTROL f;f.hThread=0;g_clientMode=true;deliver(f,1);
     assert(f.commands.empty()&&shared.stateSeq==0&&f.temp_observes==0&&f.joint_ok==0);}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SmartLive.on=true;deliver(f,0);
     assert(f.CurrentMode==1&&f.commands==std::vector<int>{128});}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SmartLive.on=true;f.isPowerSuspendState=true;deliver(f,0);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.ReadErrorCount=3;deliver(f,0);
     assert(f.commands==std::vector<int>({128,128})&&f.m_closeCommitted&&end_sessions==0);}
    {reset_fixture();FANCONTROL f;f.ReadErrorCount=3;f.command_ok=false;deliver(f,0);
     assert(f.commands==std::vector<int>{128}&&end_sessions==0);}
    {reset_fixture();FANCONTROL f;f.restorePending=true;f.restoreGoodReads=1;deliver(f,1);
     assert(!f.restorePending&&f.savedMode==-1&&f.restoreGoodReads==2);}
    {reset_fixture();FANCONTROL f;f.restorePending=true;f.restoreGoodReads=1;f.lid=true;deliver(f,1);
     assert(f.restorePending&&f.restoreGoodReads==2);}
    {reset_fixture();FANCONTROL f;f.restorePending=true;f.restoreGoodReads=1;f.State.Sensors[0]=0;deliver(f,1);
     assert(f.restorePending&&f.restoreGoodReads==0);}
    {reset_fixture();FANCONTROL f;f.m_needClose=true;deliver(f,1);
     assert(f.m_needClose&&f.m_closeCommitted&&dismiss_posts==1&&f.commands==std::vector<int>{128});}
    {reset_fixture();FANCONTROL f;f.CurrentMode=1;f.PreviousMode=3;deliver(f,1);
     assert(f.commands==std::vector<int>{128});}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;deliver(f,1);
     assert(f.smart_calls==1&&f.smart_shadow_calls==1&&f.smart_live_calls==0);}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SmartLive.on=true;deliver(f,1);
     assert(f.smart_calls==0&&f.smart_live_calls==1);}
    {reset_fixture();FANCONTROL f;manual="0x40";f.spun=false;deliver(f,1);
     assert(f.commands==std::vector<int>{7});}
    {reset_fixture();FANCONTROL f;manual="x'40";deliver(f,1);
     assert(f.commands==std::vector<int>{64});}
    {reset_fixture();FANCONTROL f;manual="256";deliver(f,1);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;shared.cmdSeq=1;shared.cmdMode=3;strcpy(shared.cmdLevelText,"2");deliver(f,1);
     assert(shared.ackSeq==1&&f.commands==std::vector<int>{2});}
    {reset_fixture();FANCONTROL f;shared.cmdSeq=1;shared.cmdSmart=1;deliver(f,1);
     assert(shared.ackSeq==1&&shared.smartLevel==1);}
    {reset_fixture();FANCONTROL f;f.SingleFan=0;f.UseTWR=1;f.State.Fan2Ctrl=2;deliver(f,1);
     assert(fields[8102]=="2395/2395 RPM"&&f.commands==std::vector<int>{1});}
    {reset_fixture();FANCONTROL f;f.SlimDialog=1;f.StayOnTop=1;f.Fahrenheit=1;f.ShowAll=1;deliver(f,1);
     assert(fields[8103]=="149° F"&&fields[8101].find("n/a")!=std::string::npos);}
    {reset_fixture();FANCONTROL f;f.ErraticSensorGuard=1;f.State.Sensors[0]=40;f.HandleData(false);
     for(int k=0;k<3;k++){f.State.Sensors[0]=char(k%2?40:70);f.HandleData(false);}
     assert(f.SensorErratic[0]==1&&f.MaxTemp==0);}
    {reset_fixture();FANCONTROL f;f.ManModeExitInternal=60;deliver(f,1);
     assert(f.CurrentMode==2);}
    {reset_fixture();FANCONTROL f;f.QualifiedThermalActive=true;f.ThermalFault=true;deliver(f,1);
     assert(f.CurrentMode==2);}

    {reset_fixture();FANCONTROL f;strcpy(f.IgnoreSensors,"BAT,GPU");f.State.SensorName[1]="BAT";f.State.Sensors[1]=100;
     f.State.SensorName[2]="GPU";f.State.Sensors[2]=128;f.State.SensorName[3]="SEN";f.State.Sensors[3]=50;
     f.ShowAll=1;f.HandleData(false);assert(f.MaxTemp==65&&f.iMaxTemp==0);}
    {reset_fixture();FANCONTROL f;f.ShowBiasedTemps=1;f.SensorOffset[0]={10,60,70};
     f.HandleData(false);assert(f.MaxTemp==65);
     f.State.Sensors[0]=80;f.HandleData(false);assert(f.MaxTemp==70);}
    {reset_fixture();FANCONTROL f;f.ShowBiasedTemps=1;f.SensorOffset[0].offs=-100;
     f.HandleData(false);assert(f.MaxTemp==0);}
    {reset_fixture();FANCONTROL f;f.State.Fan1SpeedHi=0xff;f.State.Fan2SpeedHi=0xff;
     deliver(f,1);assert(f.fan1speed==2500&&f.fan2speed==2500&&fields[8102]=="2396 RPM D");}
    for(int slim=0;slim<2;++slim)for(int top=0;top<2;++top){
     reset_fixture();FANCONTROL f;f.SlimDialog=slim;f.StayOnTop=top;f.CurrentMode=1;
     f.PreviousMode=2;f.State.FanCtrl=char(128);deliver(f,1);assert(f.commands.empty());
     assert(fields[8100].find(slim?"Fan":"BIOS Controlled")!=std::string::npos);}
    {reset_fixture();FANCONTROL f;f.SlimDialog=1;f.StayOnTop=0;f.State.FanCtrl=64;f.CurrentMode=2;
     f.HandleData(false);assert(f.smart_calls==1&&fields[8100].find("Non Bios")!=std::string::npos);}
    {reset_fixture();FANCONTROL f;have_shared=false;f.FanCommandPending=true;deliver(f,1);
     assert(f.commands==std::vector<int>{1}&&shared.stateSeq==0);}
    {reset_fixture();FANCONTROL f;shared.cmdSeq=1;shared.cmdMode=3;deliver(f,1);
     assert(shared.ackSeq==1&&manual=="1"&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;shared.cmdSeq=1;shared.cmdMode=1;deliver(f,1);
     assert(shared.ackSeq==1&&f.CurrentMode==1&&f.commands==std::vector<int>{128});}
    {reset_fixture();FANCONTROL f;shared.cmdSeq=1;shared.cmdMode=9;deliver(f,1);
     assert(shared.ackSeq==1&&f.CurrentMode==3&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.PreviousMode=1;manual="0X40";deliver(f,1);
     assert(f.commands==std::vector<int>{64});}
    {reset_fixture();FANCONTROL f;f.PreviousMode=2;manual="-1";deliver(f,1);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.State.FanCtrl=64;manual="64";f.spun=false;deliver(f,1);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.SingleFan=0;f.SmartLive.on=true;f.CurrentMode=2;deliver(f,1);
     assert(f.smart_calls==1&&f.smart_live_calls==0);}
    {reset_fixture();FANCONTROL f;f.hThread=0;published=tach_display::pack(2396,tach_display::Quality::Dual,1000);
     deliver(f,0);assert(fields.empty()&&f.joint_fail==0&&f.ReadErrorCount==0);}
    {reset_fixture();FANCONTROL f;wait_result=0xffffffff;deliver(f,1);
     assert(f.temp_observes==0&&f.joint_ok==0&&published==0&&fields[8102]=="-- RPM");}
    {reset_fixture();FANCONTROL f;g_clientMode=true;f.hThread=0;deliver(f,0);
     assert(stale_calls==0&&f.commands.empty()&&f.joint_fail==0);}
    for(int mode: {1,2,3}){
     reset_fixture();FANCONTROL f;f.CurrentMode=mode;f.SmartLive.on=true;f.FanCommandPending=true;
     deliver(f,0);assert(f.commands.size()==size_t(mode!=3));}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.ActiveMode=0;f.SmartLive.on=true;deliver(f,0);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SingleFan=0;f.SmartLive.on=true;deliver(f,0);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SmartLive.on=true;f.restorePending=true;deliver(f,0);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SmartLive.on=true;f.ReadErrorCount=3;deliver(f,0);
     assert(f.commands==std::vector<int>({128,128})&&f.m_closeCommitted&&end_sessions==0);}
    {reset_fixture();FANCONTROL f;f.SmartLive.on=true;f.restorePending=true;f.restoreGoodReads=1;
     f.CpuMsrFrame={true,false,72,73,0,1900};deliver(f,1);assert(!f.restorePending);}
    {reset_fixture();FANCONTROL f;f.SmartLive.on=true;f.restorePending=true;f.restoreGoodReads=1;
     f.CpuPollEpoch=0;deliver(f,1);assert(f.restorePending&&f.restoreGoodReads==0);}
    {reset_fixture();FANCONTROL f;f.restorePending=true;f.restoreGoodReads=1;f.restoreNotBefore=2500;
     deliver(f,1);assert(f.restorePending&&f.restoreGoodReads==2);}
    {reset_fixture();FANCONTROL f;f.QualifiedThermalActive=true;f.CpuMsrFrame={true,false,72,73,0,1900};
     deliver(f,1);assert(f.CurrentMode==3);}
    {reset_fixture();FANCONTROL f;f.QualifiedThermalActive=true;f.CpuMsrFrame={true,false,72,73,0,1900};
     f.ThermalFault=true;deliver(f,1);assert(f.CurrentMode==2);}
    {reset_fixture();FANCONTROL f;g_clientMode=true;f.hThread=0;engine_tach_mode=0;
     deliver(f,1);assert(fields[8102]=="2395 RPM"&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;g_clientMode=true;f.hThread=0;engine_tach_mode=1;
     f.EcTelemetryWaitMs=-1;deliver(f,1);assert(fields[8102]=="-- RPM"&&f.commands.empty());}
    {reset_fixture();FANCONTROL f;g_clientMode=true;f.hThread=0;engine_tach_mode=-1;
     f.EcTelemetryWaitMs=-1;deliver(f,1);assert(fields[8102]=="2395 RPM");}
    {reset_fixture();FANCONTROL f;g_clientMode=true;f.hThread=0;engine_tach_mode=-1;
     deliver(f,1);assert(fields[8102]=="-- RPM");}

    // Fixed characterization matrix: capture observable results, not call layout.
    for(int mode:{1,2,3})for(int prev:{1,2,3})
    for(int slim:{0,1})for(int fahrenheit:{0,1})for(int client:{0,1})
    for(int pending:{0,1})for(int ok:{0,1}) {
        reset_fixture();FANCONTROL f;
        g_clientMode=client;f.CurrentMode=mode;f.PreviousMode=prev;
        f.SlimDialog=slim;f.Fahrenheit=fahrenheit;f.FanCommandPending=pending;
        f.SmartLive.on=true;f.restorePending=(prev==2);f.restoreGoodReads=1;
        f.State.Sensors[1]=char(72);f.State.Sensors[2]=char(128);
        f.ShowAll=1;f.State.FanCtrl=char(mode==1?128:2);manual="0x40";
        f.spun=(prev!=1);deliver(f,ok);
        if(client)assert(f.commands.empty());
        printf("STATE %d%d%d%d%d%d%d %d %d %d %d %d %d %d %d %d %d %d %d %d %d %llu",
            mode,prev,slim,fahrenheit,client,pending,ok,
            f.CurrentMode,f.PreviousMode,f.MaxTemp,f.iMaxTemp,f.icontemp,
            f.fan1speed,f.fan2speed,f.ReadErrorCount,f.restoreGoodReads,int(f.restorePending),
            f.savedMode,f.SmartLive.resets,f.SmartShadow.resets,int(shared.stateSeq),
            static_cast<unsigned long long>(published));
        for(int v:f.commands)printf(" cmd=%d",v);
        for(auto& item:fields)printf(" field%d=%s",item.first,item.second.c_str());
        for(auto& trace:f.traces)printf(" trace=%s",trace.c_str());
        printf(" title=%s csv=%s joint=%d/%d sleep=%llu\n",f.Title2,f.CurrentStatuscsv,
            f.joint_ok,f.joint_fail,static_cast<unsigned long long>(tick));
    }
}
