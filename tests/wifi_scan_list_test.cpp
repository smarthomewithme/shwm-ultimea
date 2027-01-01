#include "../components/shwm_ultimea_local/wifi_scan_list.h"
#include <cassert>
#include <iostream>
using esphome::shwm_ultimea_local::WiFiScanList;
int main(){WiFiScanList list;assert(list.response()=="OK NETWORKS");
 list.add("Fixture A",-70,false);list.add("Fixture B",-40,true);list.add("Fixture A",-30,true);
 assert(list.response()=="OK NETWORKS 466978747572652041,-30,1 466978747572652042,-40,1");
 list.add("",-10,false);list.add("bad\nname",-10,false);list.add(std::string(33,'X'),-10,false);list.add("impossible",1,false);assert(list.response()=="OK NETWORKS 466978747572652041,-30,1 466978747572652042,-40,1");
 for(int i=0;i<30;i++)list.add("fixture"+std::to_string(i),-100+i,false);
 auto response=list.response();assert(response.size()<1300);assert(std::count(response.begin(),response.end(),' ')==17);assert(response.find("6669787475726530,-100,0")==std::string::npos);assert(response.find("666978747572653239,-71,0")!=std::string::npos);
 list.clear();assert(list.response()=="OK NETWORKS");list.add(std::string(32,'z'),-10,true);assert(list.response().size()<90);std::cout<<"PASS bounded SSID-only list, exact duplicate, signal order, control filtering\n";
}
