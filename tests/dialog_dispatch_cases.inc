int main(){
    {reset_fixture();FANCONTROL f;f.OnNewData(1);
     assert(f.hThread==0&&closes==1&&f.temp_observes==1&&f.joint_ok==1);
     assert(fields[8102]=="2396 RPM D"&&f.fan1speed==2395);
     assert(f.ReadErrorCount==0&&f.commands.empty()&&shared.stateSeq==1);}
    {reset_fixture();FANCONTROL f;f.EcTachFrame={};f.OnNewData(0);
     assert(f.ReadErrorCount==1&&f.joint_fail==1&&stale_calls==1&&fields[8102]=="-- RPM");
     assert(f.commands.empty()&&shared.stateSeq==0);}
    {reset_fixture();FANCONTROL f;f.OnNewData(1);
     f.hThread=1;f.EcTachFrame={};tick=2300;f.OnNewData(0);
     assert(fields[8102]=="2396 ~1s"&&f.ReadErrorCount==1);}
    {reset_fixture();FANCONTROL f;f.hThread=0;g_clientMode=true;f.OnNewData(1);
     assert(f.commands.empty()&&shared.stateSeq==0&&f.temp_observes==0&&f.joint_ok==0);}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SmartLive.on=true;f.OnNewData(0);
     assert(f.CurrentMode==1&&f.commands==std::vector<int>{128});}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SmartLive.on=true;f.isPowerSuspendState=true;f.OnNewData(0);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;f.ReadErrorCount=3;f.OnNewData(0);
     assert(f.commands==std::vector<int>{128}&&end_sessions==1);}
    {reset_fixture();FANCONTROL f;f.ReadErrorCount=3;f.command_ok=false;f.OnNewData(0);
     assert(f.commands==std::vector<int>{128}&&end_sessions==0);}
    {reset_fixture();FANCONTROL f;f.restorePending=true;f.restoreGoodReads=1;f.OnNewData(1);
     assert(!f.restorePending&&f.savedMode==-1&&f.restoreGoodReads==2);}
    {reset_fixture();FANCONTROL f;f.restorePending=true;f.restoreGoodReads=1;f.lid=true;f.OnNewData(1);
     assert(f.restorePending&&f.restoreGoodReads==2);}
    {reset_fixture();FANCONTROL f;f.restorePending=true;f.restoreGoodReads=1;f.State.Sensors[0]=0;f.OnNewData(1);
     assert(f.restorePending&&f.restoreGoodReads==0);}
    {reset_fixture();FANCONTROL f;f.m_needClose=true;f.OnNewData(1);
     assert(!f.m_needClose&&end_sessions==1&&close_posts==1);}
    {reset_fixture();FANCONTROL f;f.CurrentMode=1;f.PreviousMode=3;f.OnNewData(1);
     assert(f.commands==std::vector<int>{128});}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.OnNewData(1);
     assert(f.smart_calls==1&&f.smart_shadow_calls==1&&f.smart_live_calls==0);}
    {reset_fixture();FANCONTROL f;f.CurrentMode=2;f.SmartLive.on=true;f.OnNewData(1);
     assert(f.smart_calls==0&&f.smart_live_calls==1);}
    {reset_fixture();FANCONTROL f;manual="0x40";f.spun=false;f.OnNewData(1);
     assert(f.commands==std::vector<int>{7});}
    {reset_fixture();FANCONTROL f;manual="x'40";f.OnNewData(1);
     assert(f.commands==std::vector<int>{64});}
    {reset_fixture();FANCONTROL f;manual="256";f.OnNewData(1);
     assert(f.commands.empty());}
    {reset_fixture();FANCONTROL f;shared.cmdSeq=1;shared.cmdMode=3;strcpy(shared.cmdLevelText,"2");f.OnNewData(1);
     assert(shared.ackSeq==1&&f.commands==std::vector<int>{2});}
    {reset_fixture();FANCONTROL f;shared.cmdSeq=1;shared.cmdSmart=1;f.OnNewData(1);
     assert(shared.ackSeq==1&&shared.smartLevel==1);}
    {reset_fixture();FANCONTROL f;f.SingleFan=0;f.UseTWR=1;f.State.Fan2Ctrl=2;f.OnNewData(1);
     assert(fields[8102]=="2395/2395 RPM"&&f.commands==std::vector<int>{1});}
    {reset_fixture();FANCONTROL f;f.SlimDialog=1;f.StayOnTop=1;f.Fahrenheit=1;f.ShowAll=1;f.OnNewData(1);
     assert(fields[8103]=="149° F"&&fields[8101].find("n/a")!=std::string::npos);}
    {reset_fixture();FANCONTROL f;f.ErraticSensorGuard=1;f.State.Sensors[0]=40;f.HandleData(false);
     for(int k=0;k<3;k++){f.State.Sensors[0]=char(k%2?40:70);f.HandleData(false);}
     assert(f.SensorErratic[0]==1&&f.MaxTemp==0);}
    {reset_fixture();FANCONTROL f;f.ManModeExitInternal=60;f.OnNewData(1);
     assert(f.CurrentMode==2);}
    {reset_fixture();FANCONTROL f;f.QualifiedThermalActive=true;f.ThermalFault=true;f.OnNewData(1);
     assert(f.CurrentMode==2);}
}
