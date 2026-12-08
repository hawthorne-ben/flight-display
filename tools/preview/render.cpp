#include "Arduino.h"
#include "ui.h"
#include "display.h"
#include "board.h"
#include "settings.h"
#include "logos.h"
Settings settingsGet(){ Settings s{}; strcpy(s.ssid,"HomeNetwork"); s.radiusNm=6; return s; }
#include <stdio.h>
FakeSerial Serial;
static const char* outName;
bool displayBegin(){return true;}
void displaySetBrightness(uint8_t){}
void displayPush(uint16_t* px){
  FILE* f=fopen(outName,"wb"); fprintf(f,"P6 %d %d 255\n",SCREEN_W,SCREEN_H);
  for(int i=0;i<SCREEN_W*SCREEN_H;i++){uint16_t p=px[i]; uint8_t c[3]={(uint8_t)((p>>11)<<3),(uint8_t)(((p>>5)&63)<<2),(uint8_t)((p&31)<<3)}; fwrite(c,1,3,f);} fclose(f);}
static float gTrack=0;
static Flight mk(const char* cs,const char* reg,const char* t,int alt,int vr,float gs,float d,float b){Flight f{};f.trackDeg=gTrack;strcpy(f.callsign,cs);strcpy(f.reg,reg);strcpy(f.typeCode,t);strcpy(f.hex,"a1d0a3");f.altFt=alt;f.vertRateFpm=vr;f.speedKt=gs;f.distNm=d;f.bearingDeg=b;return f;}
static void route(Flight& f,const char* al,const char* o,const char* oc,const char* d,const char* dc){f.route=Lookup::Known;strcpy(f.airline,al);strcpy(f.origin,o);strcpy(f.originCity,oc);strcpy(f.dest,d);strcpy(f.destCity,dc);}
int main(){
  uiBegin(); logosBegin(); UiStatus st{}; st.wifi=true; st.timeValid=true; st.now.tm_hour=16; st.now.tm_min=42; st.nowMs=1000;
  Snapshot s{}; s.ok=true; s.updatedMs=1000;
  s.flights[0]=mk("RPA5811","N216JQ","E75L",14600,-1664,327,4.2f,48); route(s.flights[0],"Republic Airways","JFK","New York","ORD","Chicago");
  s.flights[0].type=Lookup::Known; strcpy(s.flights[0].typeName,"Embraer EMB-175 LR");
  s.flights[1]=mk("DAL1","N123DL","A333",8200,1500,250,7.9f,200); route(s.flights[1],"Delta Air Lines","JFK","New York","LHR","London");
  s.flights[2]=mk("","N8823K","C172",2500,0,98,12.3f,300); s.flights[2].route=Lookup::Unknown;
  s.count=3; s.totalInRange=9;
  gTrack=0; outName="busy.ppm"; s.flights[0].trackDeg=162; uiRender(&s,st);
  struct V{const char* cs;const char* reg;const char* t;const char* tn;const char* al;const char* o;const char* oc;const char* d;const char* dc;float trk;const char* file;};
  V vs[]={
    {"ASA1187","N283AK","B39M","Boeing 737 MAX 9","Alaska Airlines","SFO","San Francisco","SEA","Seattle",340,"alaska_737.ppm"},
    {"UAL1734","N37502","A321","Airbus A321-211","United Airlines","SFO","San Francisco","EWR","Newark",85,"united_a321.ppm"},
    {"DAL167","N501DN","A359","Airbus A350-941","Delta Air Lines","ICN","Seoul","SEA","Seattle",130,"delta_a350.ppm"},
    {"BAW49","G-ZBKA","B789","Boeing 787-9","British Airways","LHR","London","SEA","Seattle",200,"ba_787.ppm"},
    {"KAL214","HL7644","B748","Boeing 747-8F","Korean Air","ANC","Anchorage","LAX","Los Angeles",160,"korean_747.ppm"},
    {"SKW3404","N618QX","CRJ9","Bombardier CRJ-900","SkyWest Airlines","SLC","Salt Lake City","SFO","San Francisco",250,"skywest_crj.ppm"},
    {"QXE2211","N441QX","DH8D","De Havilland DHC-8-402","Horizon Air","PDX","Portland","SEA","Seattle",350,"horizon_q400.ppm"},
  };
  for(auto& v:vs){Snapshot x=s; Flight& f=x.flights[0]; f=mk(v.cs,v.reg,v.t,6200,-900,210,2.3f,60); f.trackDeg=v.trk; route(f,v.al,v.o,v.oc,v.d,v.dc); f.type=Lookup::Known; strcpy(f.typeName,v.tn); outName=v.file; uiRender(&x,st);}
  Snapshot u=s; u.count=1; u.flights[0]=mk("N8823K","N8823K","C172",2500,0,98,1.1f,135); u.flights[0].trackDeg=300; u.flights[0].route=Lookup::Unknown; u.flights[0].type=Lookup::Known; strcpy(u.flights[0].typeName,"Cessna 172 Skyhawk");
  outName="unknown.ppm"; uiRender(&u,st);
  Snapshot hh=u; hh.flights[0]=mk("N911KC","N911KC","EC35",900,0,110,0.8f,20); hh.flights[0].trackDeg=45; hh.flights[0].route=Lookup::Unknown; outName="heli.ppm"; uiRender(&hh,st);
  Snapshot l=s; route(l.flights[0],"Deutsche Lufthansa Aktiengesellschaft","FRA","Frankfurt am Main","SFO","San Francisco");strcpy(l.flights[0].callsign,"DLH454");strcpy(l.flights[0].typeCode,"A359");strcpy(l.flights[0].typeName,"Airbus A350-941 with a long variant name");l.flights[0].altFt=37000;l.flights[0].vertRateFpm=0;l.flights[0].trackDeg=270;
  outName="long.ppm"; uiRender(&l,st);
  Snapshot e{}; e.ok=true; e.updatedMs=1000; outName="empty.ppm"; uiRender(&e,st);
  st.wifi=false; outName="boot.ppm"; uiRender(nullptr,st);
  NetInfo n{}; n.mode=NetMode::Setup; strcpy(n.apSsid,"Flight Display-1A2B"); strcpy(n.apPass,"k7mqx2hwpe");
  outName="setup.ppm"; uiRenderSetup(n,st);
  strcpy(n.message,"Can't reach \"HomeNetwork\"."); n.apClients=1; outName="setup_phone.ppm"; uiRenderSetup(n,st);
}
