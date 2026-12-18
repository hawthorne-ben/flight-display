// The settings page served by portal.cpp: a menu, and a page for each thing on it, all in
// this one document (#wifi, #location, ...). Plain HTML/CSS/JS; its fonts are in portal_fonts.h.
// It looks like the strength-logger app: ink on paper, thin rules, light or dark as the phone is.
// It talks to /api/state, /api/scan, /api/wifi, /api/settings and /api/prefs.
// Address search and the map run in the phone's browser (OpenStreetMap Nominatim for the
// address, Open-Meteo for its time zone), so they need the phone to have internet:
// on the setup hotspot it doesn't, and the page says so and offers coordinates.
// Preview it with tools/preview/portal.py.
#pragma once
#include <pgmspace.h>

static const char PORTAL_PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="color-scheme" content="light dark">
<title>Flight Display</title>
<style>
@font-face{font-family:Stix;src:url(/f/serif.woff2) format("woff2");font-display:swap}
@font-face{font-family:Geist;src:url(/f/sans.woff2) format("woff2");font-display:swap}
@font-face{font-family:Geist;font-weight:500;src:url(/f/medium.woff2) format("woff2");font-display:swap}
:root{--ground:#f8f8f7;--ink:#121212;--pencil:#6b6b69;--rule:#dcdcda;--bad:#c4261d;--tiles:grayscale(1) brightness(1.1);
  --serif:Stix,Georgia,serif;--sans:Geist,-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
@media(prefers-color-scheme:dark){:root{--ground:#0b0b0b;--ink:#f2f2f0;--pencil:#8f8f8c;--rule:#2a2a29;--bad:#ee6a5f;--tiles:grayscale(1) invert(1) brightness(.8) contrast(.95)}}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html{-webkit-text-size-adjust:100%}
body{margin:0;background:var(--ground);color:var(--ink);font:15px/22px var(--sans);font-feature-settings:"tnum"}
main{max-width:496px;margin:0 auto;padding:0 32px calc(48px + env(safe-area-inset-bottom))}
[hidden]{display:none!important}
h1{font:26px/32px var(--serif);font-feature-settings:"lnum";letter-spacing:-.015em;margin:0 0 28px;outline:0}
h2,.name{font:18px/24px var(--serif);font-feature-settings:"lnum";letter-spacing:-.01em;margin:0}
#home h1{padding-top:64px;margin-bottom:32px}
.note{font-size:13px;line-height:19px;color:var(--pencil);margin:8px 0 0}
summary{cursor:pointer;list-style:none;text-decoration:underline;text-underline-offset:3px}summary::-webkit-details-marker{display:none}
.offline{border-bottom:1px solid var(--rule);color:var(--bad);font-size:14px;margin:0;padding:12px 0}
a{color:inherit;text-underline-offset:3px}
button{font:500 14px/20px var(--sans);color:var(--ink);background:none;border:0;padding:0;margin:0;text-align:left;cursor:pointer}
:focus-visible{outline:2px solid var(--ink);outline-offset:3px}h1:focus-visible{outline:0}
.back{display:flex;align-items:center;width:48px;height:56px;margin:8px 0 4px -4px}
svg{fill:none;stroke:currentColor;stroke-width:1.6;stroke-linecap:round;stroke-linejoin:round;flex:none}
/* rows between rules: the menu, the networks, search results */
.item{display:flex;align-items:center;gap:12px;width:100%;border-top:1px solid var(--rule);padding:18px 0;text-decoration:none;font-weight:400}
.item>div,.item>span:first-child{flex:1;min-width:0;overflow-wrap:anywhere}
.item .note{margin:2px 0 0}
.item svg{color:var(--pencil)}
.list{border-bottom:1px solid var(--rule)}
.plain{font-size:15px;line-height:22px}
.end{color:var(--pencil);font-size:13px;text-align:right}
/* a group of settings */
.group{border-top:1px solid var(--rule);padding:22px 0 32px}
.group>h2{margin-bottom:4px}
.lab{display:flex;justify-content:space-between;font-size:13px;line-height:19px;color:var(--pencil);margin:20px 0 0}
.lab b{font-weight:500;color:var(--ink)}
/* 16px, or iPhones zoom in on the field */
input,select{width:100%;font:16px/23px var(--sans);color:var(--ink);background:none;border:0;border-bottom:1px solid var(--pencil);border-radius:0;padding:10px 0;margin:0;-webkit-appearance:none;appearance:none}
input:focus,select:focus{outline:0;border-color:var(--ink);box-shadow:0 1px var(--ink)}
input::placeholder{color:var(--pencil);opacity:.75}
option{background:var(--ground);color:var(--ink)}
.field{position:relative}.field input{padding-right:64px}
.field button,.field svg{position:absolute;right:0;top:0;height:44px}
.field button{min-width:56px;text-align:right}
.field svg{pointer-events:none;color:var(--pencil)}
.two{display:flex;gap:24px}.two>div{flex:1;min-width:0}
.box{min-height:44px;padding:11px 16px;border:1px solid var(--pencil);border-radius:3px;text-align:center}
.solid{background:var(--ink);color:var(--ground);border-color:var(--ink)}
.box:disabled{opacity:.35;cursor:default}
.acts{display:flex;flex-wrap:wrap;gap:12px;margin-top:24px}
.msg{font-size:13px;line-height:19px;margin:12px 0 0}.msg:empty{display:none}.msg.bad{color:var(--bad)}
/* one of a few */
.seg{display:flex;border:1px solid var(--pencil);border-radius:3px;margin-top:8px}
.seg label{flex:1;position:relative;text-align:center;font-weight:500;font-size:13px;line-height:20px;padding:11px 2px;cursor:pointer}
.seg label+label{border-left:1px solid var(--rule)}
.seg input{position:absolute;opacity:0;inset:0;width:100%;height:100%;cursor:pointer}
.seg label:has(:checked){background:var(--ink);color:var(--ground)}
.seg label:has(:focus-visible){outline:2px solid var(--ink);outline-offset:3px}
input[type=range]{height:44px;border:0;padding:0;cursor:pointer;touch-action:pan-y}
input[type=range]:focus{box-shadow:none}
input[type=range]::-webkit-slider-runnable-track{height:1px;background:var(--pencil)}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:18px;height:18px;margin-top:-9px;border-radius:3px;background:var(--ink);border:0}
input[type=range]::-moz-range-track{height:1px;background:var(--pencil)}
input[type=range]::-moz-range-thumb{width:18px;height:18px;border-radius:3px;background:var(--ink);border:0}
.check{display:flex;align-items:center;gap:16px;cursor:pointer}.check h2{flex:1}
.check input{width:24px;height:24px;border:1.5px solid var(--ink);flex:none;padding:0;cursor:pointer}
.check input:checked{background:var(--ink)}
.check input:checked{-webkit-mask:none;background-image:var(--tick);background-repeat:no-repeat;background-position:center}
:root{--tick:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='16' height='16' fill='none' stroke='%23f8f8f7' stroke-width='2'%3E%3Cpath d='M2 8.5l4 4 8-9'/%3E%3C/svg%3E")}
@media(prefers-color-scheme:dark){:root{--tick:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='16' height='16' fill='none' stroke='%230b0b0b' stroke-width='2'%3E%3Cpath d='M2 8.5l4 4 8-9'/%3E%3C/svg%3E")}}
.facts{margin:0}.facts div{display:flex;justify-content:space-between;gap:16px;border-top:1px solid var(--rule);padding:14px 0}
.facts dt{color:var(--pencil);flex:none}.facts dd{margin:0;text-align:right;overflow-wrap:anywhere}
/* the still map, and the full-screen one it opens */
#mapOpen{display:block;position:relative;width:100%;margin-top:20px}
#map{height:220px;border:1px solid var(--rule);border-radius:3px;pointer-events:none;z-index:0}
#mapOpen .box{position:absolute;right:10px;top:10px;background:var(--ground);z-index:1}
#picker{position:fixed;inset:0;display:flex;flex-direction:column;background:var(--ground);z-index:5}
#pickMap{flex:1;min-height:0;z-index:0}
#picker .back{position:absolute;left:12px;top:calc(12px + env(safe-area-inset-top));margin:0;width:48px;height:48px;justify-content:center;background:var(--ground);border:1px solid var(--rule);border-radius:3px;z-index:1}
#pin{position:absolute;left:50%;top:50%;width:18px;height:18px;margin:-9px;border-radius:50%;background:var(--ink);border:3px solid var(--ground);box-shadow:0 0 0 1px var(--ink);z-index:500;pointer-events:none}
#pickBar{display:flex;align-items:center;gap:16px;border-top:1px solid var(--rule);padding:16px 24px calc(16px + env(safe-area-inset-bottom))}
#pickBar .plain{flex:1;min-width:0}
.leaflet-container{background:var(--ground)!important;font:11px var(--sans)!important}
.leaflet-tile-pane{filter:var(--tiles)}
.leaflet-control-attribution{background:var(--ground)!important;color:var(--pencil)!important}.leaflet-control-attribution a{color:inherit!important}
.leaflet-bar,.leaflet-bar a{border-color:var(--rule)!important;background:var(--ground)!important;color:var(--ink)!important;border-radius:3px!important;box-shadow:none!important}
footer{border-top:1px solid var(--rule);padding-top:20px;font-size:12px;line-height:18px;color:var(--pencil)}
</style></head><body><main>
<p class="offline" id="offline" role="status" hidden>Can't reach the display. Check that your phone is on the same Wi-Fi.</p>

<section id="home" class="page">
<h1 tabindex="-1">Flight Display</h1>
<nav>
<a class="item" href="#wifi"><div><div class="name">Wi-Fi</div><p class="note" id="mWifi"></p></div><svg width="7" height="12" aria-hidden="true"><path d="M1 1l5 5-5 5"/></svg></a>
<a class="item" href="#location"><div><div class="name">Location</div><p class="note" id="mLoc"></p></div><svg width="7" height="12" aria-hidden="true"><path d="M1 1l5 5-5 5"/></svg></a>
<a class="item" href="#display"><div><div class="name">Display</div><p class="note" id="mDisp"></p></div><svg width="7" height="12" aria-hidden="true"><path d="M1 1l5 5-5 5"/></svg></a>
<a class="item" href="#history"><div><div class="name">History</div><p class="note">The past month of flights</p></div><svg width="7" height="12" aria-hidden="true"><path d="M1 1l5 5-5 5"/></svg></a>
<a class="item" href="#software"><div><div class="name">Software</div><p class="note" id="mSoft"></p></div><svg width="7" height="12" aria-hidden="true"><path d="M1 1l5 5-5 5"/></svg></a>
</nav>
<footer>Weather: <a href="https://open-meteo.com" target="_blank" rel="noopener">Open-Meteo</a>.</footer>
</section>

<section id="wifi" class="page" hidden><button class="back" type="button" aria-label="Back"><svg width="20" height="16"><path d="M19 8H1M8 1L1 8l7 7"/></svg></button>
<h1 tabindex="-1">Wi-Fi</h1>
<p class="msg" id="wifiMsg" role="status" style="margin:-12px 0 20px"></p>
<div class="list" id="nets"></div>
<div class="acts"><button class="box" id="rescan" type="button">Refresh</button></div>
<form id="joinForm" hidden>
<div id="otherWrap"><label class="lab" for="other">Network name</label><input id="other" autocomplete="off" autocapitalize="none" autocorrect="off" spellcheck="false"></div>
<div id="passWrap"><label class="lab" for="pass">Password</label>
<div class="field"><input id="pass" type="password" autocomplete="current-password" autocapitalize="none" autocorrect="off" spellcheck="false"><button id="show" type="button" aria-controls="pass" aria-label="Show password">Show</button></div></div>
<p class="msg bad" id="joinMsg" role="alert"></p>
<p class="note" id="laterNote">Not here yet? Save it, and the display joins when it's in range.</p>
<div class="acts" style="margin:20px 0 24px"><button class="box solid" id="join">Join</button><button class="box" id="later" type="button">Save for later</button><button class="box" id="forget" type="button">Forget</button></div>
</form>
</section>

<section id="location" class="page" hidden><button class="back" type="button" aria-label="Back"><svg width="20" height="16"><path d="M19 8H1M8 1L1 8l7 7"/></svg></button>
<h1 tabindex="-1">Location</h1>
<form id="findForm"><label class="lab" for="addr" style="margin-top:0">Find an address or place</label>
<div class="field"><input id="addr" type="search" enterkeyhint="search" autocomplete="street-address"><button id="find">Find</button></div></form>
<div class="list" id="results" hidden></div>
<p class="msg" id="findMsg" role="status"></p>
<button id="mapOpen" type="button" aria-label="Move the pin on a map" hidden><div id="map"></div><span class="box">Move pin</span></button>
<p class="name" id="picked" style="margin-top:20px"></p>
<p class="note" id="pickedAt" style="margin-top:2px"></p>
<details id="coords" style="margin:12px 0 28px"><summary class="note">Enter coordinates</summary>
<div class="two">
<div><label class="lab" for="lat">Latitude</label><input id="lat" autocomplete="off"></div>
<div><label class="lab" for="lon">Longitude</label><input id="lon" autocomplete="off"></div>
</div>
<p class="note">In Google Maps, press and hold a spot, then tap the coordinates to copy them.</p>
</details>
<div class="group">
<label class="lab" for="radius" style="margin-top:0">Watch radius <b id="radiusVal"></b></label>
<input id="radius" type="range" min="1" max="13" step="1">
<p class="note" style="margin-top:0">Near an airport, 5 to 9 miles catches arrivals without far-off traffic.</p>
<label class="lab" for="tz">Time zone</label>
<div class="field"><select id="tz">
<option value="PST8PDT,M3.2.0,M11.1.0">Pacific</option>
<option value="MST7MDT,M3.2.0,M11.1.0">Mountain</option>
<option value="MST7">Arizona</option>
<option value="CST6CDT,M3.2.0,M11.1.0">Central</option>
<option value="EST5EDT,M3.2.0,M11.1.0">Eastern</option>
<option value="AKST9AKDT,M3.2.0,M11.1.0">Alaska</option>
<option value="HST10">Hawaii</option>
<option value="GMT0BST,M3.5.0/1,M10.5.0">UK and Ireland</option>
<option value="CET-1CEST,M3.5.0,M10.5.0/3">Central Europe</option>
<option value="JST-9">Japan</option>
<option value="AEST-10AEDT,M10.1.0,M4.1.0/3">Sydney and Melbourne</option>
<option value="UTC0">UTC</option>
</select><svg width="12" height="44" aria-hidden="true"><path d="M1 19l5 5 5-5"/></svg></div>
<p class="msg" id="locMsg" role="status"></p>
<div class="acts"><button class="box solid" id="save" type="button" disabled>Save</button></div>
</div>
</section>

<section id="display" class="page" hidden><button class="back" type="button" aria-label="Back"><svg width="20" height="16"><path d="M19 8H1M8 1L1 8l7 7"/></svg></button>
<h1 tabindex="-1">Display</h1>
<p class="msg bad" id="prefMsg" role="alert" style="margin:-12px 0 20px"></p>
<div class="group"><h2>Brightness</h2>
<label class="lab" for="brightDay">Day <b id="brightDayVal"></b></label>
<input id="brightDay" type="range" min="5" max="100" step="5">
<label class="lab" for="brightNight" style="margin-top:8px">Night <b id="brightNightVal"></b></label>
<input id="brightNight" type="range" min="1" max="100" step="1">
<p class="note" style="margin-top:0">Changes over around sunset and sunrise. Colors are warmer at night.</p>
</div>
<div class="group"><h2 id="qh">Quiet hours</h2>
<div class="seg" role="radiogroup" aria-labelledby="qh" style="margin-top:14px">
<label><input type="radio" name="quietMode" value="0">Off</label><label><input type="radio" name="quietMode" value="1">Dim</label><label><input type="radio" name="quietMode" value="2">Screen off</label></div>
<div class="two" id="quietHours">
<div><label class="lab" for="quietStart">From</label><div class="field"><select id="quietStart"></select><svg width="12" height="44" aria-hidden="true"><path d="M1 19l5 5 5-5"/></svg></div></div>
<div><label class="lab" for="quietEnd">Until</label><div class="field"><select id="quietEnd"></select><svg width="12" height="44" aria-hidden="true"><path d="M1 19l5 5 5-5"/></svg></div></div>
</div></div>
<div class="group"><h2 id="ck">Clock</h2>
<div class="seg" role="radiogroup" aria-labelledby="ck" style="margin-top:14px">
<label><input type="radio" name="clock24" value="0">12-hour</label><label><input type="radio" name="clock24" value="1">24-hour</label></div></div>
<div class="group"><h2 id="un">Units</h2>
<div class="seg" role="radiogroup" aria-labelledby="un" style="margin-top:14px">
<label><input type="radio" name="units" value="0">ft, mph, mi</label><label><input type="radio" name="units" value="1">ft, kt, nm</label><label><input type="radio" name="units" value="2">m, km/h, km</label></div></div>
<div class="group"><label class="check"><h2>Highlight unusual aircraft</h2><input type="checkbox" id="notable"></label>
<p class="note">Widebodies, first sightings, rare airlines and military light up the edge and stay on screen while they're nearby, unless a plane is right overhead. Emergencies always show.</p>
</div>
</section>

<section id="history" class="page" hidden><button class="back" type="button" aria-label="Back"><svg width="20" height="16"><path d="M19 8H1M8 1L1 8l7 7"/></svg></button>
<h1 tabindex="-1">History</h1>
<p style="margin:0">The past month of flights, for swiping back and the stats page.</p>
<div class="acts" id="clearAsk"><button class="box" id="histClear" type="button">Clear history</button></div>
<div id="clearSure" hidden><p style="margin:24px 0 0">Clear every flight and all stats? This can't be undone.</p>
<div class="acts"><button class="box solid" id="histYes" type="button">Clear history</button><button class="box" id="histNo" type="button">Keep it</button></div></div>
<p class="msg" id="histMsg" role="status"></p>
</section>

<section id="software" class="page" hidden><button class="back" type="button" aria-label="Back"><svg width="20" height="16"><path d="M19 8H1M8 1L1 8l7 7"/></svg></button>
<h1 tabindex="-1">Software</h1>
<dl class="facts" id="facts"></dl>
<div class="group">
<p class="note" style="margin:0">Checks for updates every night and installs them itself.</p>
<p class="msg" id="otaMsg" role="status"></p>
<div class="acts" style="margin-top:16px"><button class="box" id="otaCheck" type="button">Check for updates</button></div>
</div>
<div class="group"><h2>Health reports</h2>
<p class="note">Every hour, sends the version, time since it started, Wi-Fi signal, free memory and whether flights are loading. Never the location, the network's name or the flights.</p>
<div id="healthOff"><label class="lab" for="healthUrl">Send to</label>
<input id="healthUrl" type="url" inputmode="url" placeholder="https://" autocomplete="off" autocapitalize="none" autocorrect="off" spellcheck="false">
<div class="acts"><button class="box" id="healthSave" type="button">Turn on</button></div></div>
<div id="healthOn" hidden><p class="msg" id="healthMsg" role="status"></p>
<div class="acts"><button class="box" id="healthStop" type="button">Turn off</button></div></div>
<p class="msg bad" id="healthErr" role="alert"></p></div>
<div class="group" id="histWrap"><h2>Restarts and updates</h2><dl class="facts" id="otaHist" style="margin-top:14px"></dl></div>
</section>
</main>

<section id="picker" class="page" hidden>
<div id="pickMap" style="position:relative"><div id="pin"></div></div><button class="back" type="button" aria-label="Back"><svg width="20" height="16"><path d="M19 8H1M8 1L1 8l7 7"/></svg></button>
<div id="pickBar"><div class="plain" id="pickName"></div><button class="box solid" id="pickUse" type="button">Use</button></div>
</section>
<script>
const $=id=>document.getElementById(id);
const radio=(n,v)=>{const e=document.querySelector('input[name='+n+']'+(v===undefined?':checked':'[value="'+v+'"]'));if(v===undefined)return e?e.value:'0';if(e)e.checked=true;};
let state=null,place='',locDirty=false;
function setMsg(el,text,bad){el.textContent=text||'';el.classList.toggle('bad',!!bad);}
const post=(url,body)=>fetch(url,{method:'POST',body}).then(r=>r.json());

// ---- pages
const PARENT={picker:'location'};
let page='home',direct=true;const scrolls={};
function route(){
  let to=location.hash.slice(1);if(!$(to)||!$(to).classList.contains('page'))to='home';
  if(to==='picker'&&(!map||page==='home')){location.replace('#location');return;}  // opened cold
  const from=page,up=PARENT[from]===to||to==='home';
  scrolls[from]=scrollY;page=to;direct=(PARENT[to]||'home')!==from;
  for(const s of document.querySelectorAll('.page'))s.hidden=s.id!==to;
  document.body.style.overflow=to==='picker'?'hidden':'';
  scrollTo(0,up&&scrolls[to]||0);
  if(from!==to){const h=$(to).querySelector('h1');if(h)h.focus({preventScroll:true});}
  if(to==='location')showMap();
  if(to==='picker')openPicker();
  if(to==='wifi'&&!scanned)scan();
  if(to==='history')askClear(false);
}
addEventListener('hashchange',route);
for(const b of document.querySelectorAll('.back'))b.onclick=()=>{  // the arrow and the phone's own back agree
  const up=PARENT[page]||'';if(direct)location.replace('#'+up);else history.back();};

// ---- state
function hourLabel(h){return radio('clock24')==='1'?String(h).padStart(2,'0')+':00':((h%12)||12)+(h<12?' AM':' PM');}
function fillHours(){for(const id of ['quietStart','quietEnd']){const sel=$(id),v=sel.value;sel.textContent='';
  for(let h=0;h<24;h++)sel.add(new Option(hourLabel(h),h));if(v!=='')sel.value=v;}}
function radiusText(nm){const u=radio('units');return u==='2'?Math.round(nm*1.852)+' km':u==='1'?nm+' nm':Math.round(nm*1.15078)+' mi';}
function showRadius(){$('radiusVal').textContent=radiusText(+$('radius').value);}
function showPrefs(){$('brightDayVal').textContent=$('brightDay').value+'%';$('brightNightVal').textContent=$('brightNight').value+'%';
  $('quietHours').hidden=radio('quietMode')==='0';
  $('mDisp').textContent=$('brightDay').value+'% by day, '+$('brightNight').value+'% at night';}
function coords(){const lat=parseFloat($('lat').value),lon=parseFloat($('lon').value);
  return lat>=-90&&lat<=90&&lon>=-180&&lon<=180?[lat,lon]:null;}
function showPicked(){const c=coords();$('picked').textContent=c?place||'Custom location':'';$('pickedAt').textContent=c?c[0].toFixed(4)+', '+c[1].toFixed(4):'';
  if(page==='location')showMap();}
function dirty(on){locDirty=on;$('save').disabled=!on;if(on)setMsg($('locMsg'),'');showMenu();}
function showMenu(){const s=state;if(!s)return;
  $('mWifi').textContent=s.mode==='online'?s.ssid:s.mode==='setup'?'Not connected':'Connecting to '+s.ssid;
  $('mLoc').textContent=locDirty?'Changes not saved':(s.place||'Custom location')+' · '+radiusText(s.radius);
  const o=s.ota||{};
  $('mSoft').textContent=o.phase==='downloading'?'Installing '+o.latest+', '+o.pct+'%':o.phase==='restarting'?'Restarting':s.version;}
function facts(el,rows){el.textContent='';for(const [k,v] of rows){const d=document.createElement('div'),a=document.createElement('dt'),b=document.createElement('dd');
  a.textContent=k;b.textContent=v;d.append(a,b);el.append(d);}}

let misses=0,prefSeq=0,loading=false;
async function loadState(){
  if(loading)return;loading=true;
  const seq=prefSeq;let s;
  try{s=await (await fetch('/api/state',{cache:'no-store'})).json();}
  catch(e){if(++misses>1)$('offline').hidden=false;return;}finally{loading=false;}
  misses=0;$('offline').hidden=true;
  const first=!state,net=first||state.ssid!==s.ssid||state.mode!==s.mode||String(state.nets)!==String(s.nets);state=s;
  if(/^Couldn't/.test(s.message))setMsg($('wifiMsg'),s.message,true);
  else if(s.joining||/^Joining/.test(s.message))setMsg($('wifiMsg'),s.message);
  else if(s.mode==='online')setMsg($('wifiMsg'),'');
  if(seq===prefSeq&&s.prefs){const p=s.prefs;  // unless one was changed since asking
    radio('clock24',p.clock24?1:0);radio('units',p.units);fillHours();radio('quietMode',p.quietMode);
    if(document.activeElement!==$('brightDay'))$('brightDay').value=p.brightDay;
    if(document.activeElement!==$('brightNight'))$('brightNight').value=p.brightNight;
    $('quietStart').value=p.quietStart;$('quietEnd').value=p.quietEnd;$('notable').checked=p.notable;showPrefs();}
  if(!locDirty){
    const moved=first||+$('lat').value!==+s.lat||+$('lon').value!==+s.lon||place!==(s.place||'');
    $('lat').value=s.lat;$('lon').value=s.lon;$('radius').value=s.radius;$('tz').value=s.tz;place=s.place||'';
    if($('tz').value!==s.tz){$('tz').add(new Option('Custom ('+s.tz+')',s.tz));$('tz').value=s.tz;}
    if(moved)showPicked();}
  showRadius();showMenu();
  $('join').disabled=s.joining;
  const rows=[['Version',s.version+((s.ota||{}).pending?' (confirming)':'')],['Address',s.host+'.local']];
  if(s.ip)rows.push(['IP address',s.ip]);
  if(s.cloudCover>=0)rows.push(['Cloud cover',s.cloudCover+'%']);
  facts($('facts'),rows);
  const o=s.ota||{};
  if(o.phase&&o.phase!=='idle')setMsg($('otaMsg'),o.phase==='downloading'?'Installing '+o.latest+', '+o.pct+'%':o.phase==='restarting'?'Installed '+o.latest+', restarting':'Checking...');
  else if(o.message)setMsg($('otaMsg'),o.message,!/^(Up to date|Updated)/.test(o.message));
  const he=s.health||{};$('healthOff').hidden=!!he.on;$('healthOn').hidden=!he.on;
  if(he.on)setMsg($('healthMsg'),!he.ok?'The last report to '+he.host+' didn\'t get through. It tries again in 5 minutes.':he.at?'Last sent to '+he.host+' '+new Date(he.at*1000).toLocaleString([],{month:'short',day:'numeric',hour:'numeric',minute:'2-digit'}):'Sending to '+he.host,!he.ok);
  const h=o.history||[];$('histWrap').hidden=!h.length;
  facts($('otaHist'),h.map(e=>[e.at?new Date(e.at*1000).toLocaleString([],{month:'short',day:'numeric',hour:'numeric',minute:'2-digit'}):'Time unknown',e.ver+' '+e.what+(e.why?', '+e.why:'')]));
  if(first&&s.mode==='setup'&&!location.hash)location.hash='wifi';  // first thing to do
  if(net)drawNets();
}

// ---- Wi-Fi
let nets=[],scanned=false,chosen=null,all=false,savedPick=false;
function drawNets(){
  const box=$('nets'),form=$('joinForm'),cur=state&&state.ssid,up=state&&state.mode==='online',rows=[],had=document.activeElement;
  const seen=new Set();
  if(cur){const n=nets.find(x=>x.ssid===cur);rows.push({ssid:cur,open:n&&n.open,saved:true,end:up?'Connected':'Saved'});seen.add(cur);}
  for(const name of state&&state.nets||[])if(!seen.has(name)){seen.add(name);rows.push({ssid:name,saved:true,end:'Saved'});}
  for(const n of nets)if(!seen.has(n.ssid)){seen.add(n.ssid);rows.push(n);}
  const cap=7,more=!all&&rows.length>cap+1&&!rows.slice(cap).some(r=>r.ssid===chosen);
  form.remove();box.textContent='';
  const row=(name,end,key,fn)=>{const b=document.createElement('button'),l=document.createElement('span'),r=document.createElement('span');
    b.type='button';b.className='item plain';l.textContent=name;r.className='end';r.textContent=end||'';b.append(l,r);b.onclick=fn;box.append(b);
    if(key!==undefined){b.setAttribute('aria-expanded',key===chosen);if(key===chosen){box.append(form);form.hidden=false;}}};
  const pick=(key,open,saved)=>()=>{chosen=chosen===key?null:key;setMsg($('joinMsg'),'',true);$('pass').value='';showPass(false);
    $('otherWrap').hidden=key!=='';$('passWrap').hidden=!!open;$('later').hidden=$('laterNote').hidden=key!=='';
    $('forget').hidden=!saved||(up&&key===cur);$('pass').placeholder=saved?'Saved':'';savedPick=!!saved;drawNets();
    if(chosen!==null)(key===''?$('other'):open?$('join'):$('pass')).focus();};
  for(const r of more?rows.slice(0,cap):rows)row(r.ssid,r.end||(r.open?'Open':''),r.ssid,pick(r.ssid,r.open,r.saved));
  if(!scanned){const p=document.createElement('p');p.className='item note plain';p.style.margin=0;p.textContent='Looking for networks...';box.append(p);}
  if(more)row('More networks',String(rows.length-cap),undefined,()=>{all=true;drawNets();});
  row('Other network','','',pick('',false));
  if(chosen===null){document.body.append(form);form.hidden=true;}
  else if(had&&form.contains(had))had.focus();
}
async function scan(){
  scanned=false;$('rescan').disabled=true;drawNets();
  for(let i=0;i<15;i++){
    let r;try{r=await (await fetch('/api/scan',{cache:'no-store'})).json();}catch(e){break;}
    if(!r.scanning){nets=r.networks||[];break;}
    await new Promise(res=>setTimeout(res,1000));
  }
  scanned=true;$('rescan').disabled=false;drawNets();
}
$('rescan').onclick=scan;
function showPass(on){$('pass').type=on?'text':'password';$('show').textContent=on?'Hide':'Show';$('show').setAttribute('aria-label',on?'Hide password':'Show password');}
$('show').onclick=()=>showPass($('pass').type==='password');
$('joinForm').onsubmit=async e=>{e.preventDefault();
  const ssid=chosen||$('other').value.trim(),open=$('passWrap').hidden,pass=open?'':$('pass').value;
  if(!ssid){setMsg($('joinMsg'),'Enter the network name.',true);return;}
  if(!open&&(chosen&&!savedPick||pass)&&pass.length<8){setMsg($('joinMsg'),'Wi-Fi passwords have at least 8 characters.',true);return;}
  $('join').disabled=true;setMsg($('joinMsg'),'',true);
  try{const j=await post('/api/wifi',new URLSearchParams({ssid,pass}));if(!j.ok){setMsg($('joinMsg'),j.error,true);$('join').disabled=false;return;}}catch(e){}
  chosen=null;showPass(false);$('pass').value='';drawNets();scrollTo(0,0);
  setMsg($('wifiMsg'),'Joining '+ssid+'. Your phone may lose the display for a moment. If it does, the display shows how it went.');
  clearInterval(poll);poll=setInterval(loadState,2000);
};

$('later').onclick=async()=>{const ssid=$('other').value.trim(),pass=$('pass').value;
  if(!ssid){setMsg($('joinMsg'),'Enter the network name.',true);return;}
  if(pass&&pass.length<8){setMsg($('joinMsg'),'Wi-Fi passwords have at least 8 characters.',true);return;}
  try{const j=await post('/api/wifi',new URLSearchParams({ssid,pass,later:1}));
    if(!j.ok){setMsg($('joinMsg'),j.error,true);return;}
    chosen=null;showPass(false);$('pass').value=$('other').value='';await loadState();drawNets();scrollTo(0,0);
  }catch(e){setMsg($('joinMsg'),'Couldn\'t reach the display.',true);}
};
$('forget').onclick=async()=>{
  try{const j=await post('/api/wifi/forget',new URLSearchParams({ssid:chosen}));
    if(!j.ok){setMsg($('joinMsg'),j.error,true);return;}
    chosen=null;await loadState();drawNets();
  }catch(e){setMsg($('joinMsg'),'Couldn\'t reach the display.',true);}
};

// ---- the map: Leaflet with OpenStreetMap's own tiles (no API key), loaded by the phone from the
// internet, so there's none on the setup hotspot and the page works the same without it.
// On the page it's a still picture, so a finger on it scrolls the page. Tapping it opens a
// full-screen map that slides under a fixed pin.
let map,ring,pick,pickRing,leaflet;
function loadLeaflet(){return leaflet||(leaflet=new Promise((ok,no)=>{
  // Stylesheet loaded here too, not in <head>, so the setup hotspot never waits on it.
  const css=document.createElement('link');css.rel='stylesheet';css.href='https://unpkg.com/leaflet@1.9.4/dist/leaflet.css';
  css.integrity='sha256-p4NxAoJBhIIN+hmNHrzRCf9tD/miZyoHS5obTRR9BMY=';css.crossOrigin='';document.head.append(css);
  const sc=document.createElement('script');
  sc.src='https://unpkg.com/leaflet@1.9.4/dist/leaflet.js';sc.integrity='sha256-20nQCchB9co0qIjJZRGuk2/Z9VM+kNiyxNV1lvTlZBo=';
  sc.crossOrigin='';sc.onload=()=>ok();sc.onerror=()=>{leaflet=null;no();};document.head.append(sc);}));}
const INK=()=>getComputedStyle(document.documentElement).getPropertyValue('--ink').trim();
function makeMap(id,opts){
  const m=L.map(id,opts);m.attributionControl.setPrefix('');
  L.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png',{maxZoom:19,attribution:'&copy; OpenStreetMap'}).addTo(m);return m;}
const ringAt=(m,c)=>L.circle(c,{radius:1,color:INK(),weight:1,opacity:.7,fillOpacity:.05,interactive:false}).addTo(m);
async function showMap(){
  if(!coords()||!state||state.mode==='setup')return;
  try{await loadLeaflet();}catch(e){return;}
  const c=coords();if(!c||page!=='location')return;
  $('mapOpen').hidden=false;
  if(!map){map=makeMap('map',{zoomControl:false,dragging:false,touchZoom:false,scrollWheelZoom:false,doubleClickZoom:false,boxZoom:false,keyboard:false,zoomAnimation:false});
    map.setView(c,10);ring=ringAt(map,c);
    L.circleMarker(c,{radius:6,color:INK(),weight:1,fillColor:INK(),fillOpacity:1,interactive:false}).addTo(map);}
  map.eachLayer(l=>{if(l.setLatLng)l.setLatLng(c);});
  map.invalidateSize();fitRing();
}
function fitRing(){ring.setRadius(+$('radius').value*1852);map.fitBounds(ring.getLatLng().toBounds(ring.getRadius()*2),{padding:[8,8],animate:false});}
$('mapOpen').onclick=()=>{location.hash='picker';};
let spot='',nameSeq=0,nameTimer;
function openPicker(){
  const c=coords();spot=place;$('pickName').textContent=place||'Custom location';clearTimeout(nameTimer);nameSeq++;
  if(!pick){pick=makeMap('pickMap',{zoomControl:false,inertia:false,touchZoom:'center',scrollWheelZoom:'center',doubleClickZoom:'center'});
    L.control.zoom({position:'topright'}).addTo(pick);pick.setView(c,16,{animate:false});pickRing=ringAt(pick,c);
    pick.on('move',()=>pickRing.setLatLng(pick.getCenter()));
    pick.on('dragend',nameSoon);
    pick.on('dragstart',()=>{nameSeq++;clearTimeout(nameTimer);});}
  pickRing.setRadius(+$('radius').value*1852);pick.invalidateSize({animate:false});pick.setView(c,16,{animate:false});pickRing.setLatLng(c);
}
// Name where the pin landed by its nearest address.
async function nameAt(lat,lon){
  try{const r=await (await fetch('https://nominatim.openstreetmap.org/reverse?format=jsonv2&addressdetails=1&zoom=18&lat='+lat.toFixed(5)+'&lon='+lon.toFixed(5))).json();
    return r&&r.address?labelFor(r):'';}catch(e){return '';}}
function nameSoon(){spot='';$('pickName').textContent='...';clearTimeout(nameTimer);const seq=++nameSeq;
  nameTimer=setTimeout(async()=>{const at=pick.getCenter().wrap(),name=await nameAt(at.lat,at.lng);
    if(seq===nameSeq){spot=name;$('pickName').textContent=name||at.lat.toFixed(4)+', '+at.lng.toFixed(4);}},900);}
$('pickUse').onclick=()=>{const at=pick.getCenter().wrap(),was=coords();nameSeq++;clearTimeout(nameTimer);
  if(Math.abs(at.lat-was[0])>1e-5||Math.abs(at.lng-was[1])>1e-5)use(at.lat,at.lng,spot);
  if(direct)location.replace('#location');else history.back();};

// ---- location: address search in the browser
const TZ={'America/Los_Angeles':'PST8PDT,M3.2.0,M11.1.0','America/Vancouver':'PST8PDT,M3.2.0,M11.1.0','America/Tijuana':'PST8PDT,M3.2.0,M11.1.0',
'America/Denver':'MST7MDT,M3.2.0,M11.1.0','America/Boise':'MST7MDT,M3.2.0,M11.1.0','America/Edmonton':'MST7MDT,M3.2.0,M11.1.0','America/Phoenix':'MST7',
'America/Chicago':'CST6CDT,M3.2.0,M11.1.0','America/Winnipeg':'CST6CDT,M3.2.0,M11.1.0','America/New_York':'EST5EDT,M3.2.0,M11.1.0',
'America/Toronto':'EST5EDT,M3.2.0,M11.1.0','America/Detroit':'EST5EDT,M3.2.0,M11.1.0','America/Indiana/Indianapolis':'EST5EDT,M3.2.0,M11.1.0',
'America/Kentucky/Louisville':'EST5EDT,M3.2.0,M11.1.0','America/Anchorage':'AKST9AKDT,M3.2.0,M11.1.0','Pacific/Honolulu':'HST10',
'Europe/London':'GMT0BST,M3.5.0/1,M10.5.0','Europe/Dublin':'GMT0BST,M3.5.0/1,M10.5.0','Asia/Tokyo':'JST-9',
'Australia/Sydney':'AEST-10AEDT,M10.1.0,M4.1.0/3','Australia/Melbourne':'AEST-10AEDT,M10.1.0,M4.1.0/3','UTC':'UTC0','GMT':'UTC0'};
for(const z of ['Paris','Berlin','Madrid','Rome','Amsterdam','Brussels','Vienna','Zurich','Stockholm','Oslo','Copenhagen','Prague','Warsaw','Budapest'])TZ['Europe/'+z]='CET-1CEST,M3.5.0,M10.5.0/3';

const ABBR={Avenue:'Ave',Street:'St',Road:'Rd',Boulevard:'Blvd',Drive:'Dr',Place:'Pl',Court:'Ct',Lane:'Ln',Terrace:'Ter',
  Parkway:'Pkwy',Way:'Way',North:'N',South:'S',East:'E',West:'W',Northeast:'NE',Northwest:'NW',Southeast:'SE',Southwest:'SW'};
const shortRoad=r=>r.split(' ').map(w=>ABBR[w]||w).join(' ');
// Street address when the result is one ("1455 22nd Ave E, Seattle"); otherwise
// the place or neighbourhood. OSM's neighbourhood boundaries are coarse and often
// not what locals call the spot, so they're a last resort for exact addresses.
function labelFor(r){const a=r.address||{};
  const street=a.house_number&&a.road?a.house_number+' '+shortRoad(a.road):'';
  const near=street||r.name||a.neighbourhood||a.suburb||a.quarter||a.road,town=a.city||a.town||a.village||a.hamlet||a.county;
  const l=[near,town].filter(Boolean).filter((v,i,arr)=>arr.indexOf(v)===i).join(', ');
  return (l||r.display_name.split(',').slice(0,2).join(',')).slice(0,46);}

async function use(lat,lon,name){
  $('lat').value=lat.toFixed(5);$('lon').value=lon.toFixed(5);place=name;dirty(true);
  $('results').hidden=true;setMsg($('findMsg'),'');showPicked();
  const at=$('lat').value+$('lon').value;
  if(!name)nameAt(lat,lon).then(n=>{if(n&&locDirty&&!place&&at===$('lat').value+$('lon').value){place=n;showPicked();}});
  try{const z=await (await fetch('https://api.open-meteo.com/v1/forecast?latitude='+lat.toFixed(2)+'&longitude='+lon.toFixed(2)+'&timezone=auto&forecast_days=1')).json();
    if(TZ[z.timezone])$('tz').value=TZ[z.timezone];
    else setMsg($('locMsg'),'Check the time zone ('+z.timezone+').');
  }catch(e){setMsg($('locMsg'),'Check the time zone.');}
}
$('findForm').onsubmit=async e=>{e.preventDefault();
  const q=$('addr').value.trim();if(!q)return;
  const box=$('results');box.textContent='';box.hidden=true;setMsg($('findMsg'),'Searching...');$('find').disabled=true;$('addr').blur();
  try{
    const res=await (await fetch('https://nominatim.openstreetmap.org/search?format=jsonv2&addressdetails=1&limit=5&q='+encodeURIComponent(q))).json();
    if(!res.length){setMsg($('findMsg'),'Nothing found. Try adding the city.',true);return;}
    setMsg($('findMsg'),'');
    if(res.length===1){use(+res[0].lat,+res[0].lon,labelFor(res[0]));return;}
    for(const r of res){const b=document.createElement('button'),t=document.createElement('span');b.type='button';b.className='item';t.textContent=r.display_name;b.append(t);
      b.onclick=()=>use(+r.lat,+r.lon,labelFor(r));box.append(b);}
    box.hidden=false;
  }catch(e){
    setMsg($('findMsg'),state&&state.mode==='setup'?'Address search needs internet. Connect the display to Wi-Fi first, or enter coordinates.':'Couldn\'t reach the address search. Try again, or enter coordinates.',true);
    $('coords').open=true;
  }finally{$('find').disabled=false;}
};
['lat','lon'].forEach(id=>$(id).addEventListener('input',()=>{
  const pair=$(id).value.split(',');  // both, as Google Maps copies them
  if(pair.length===2&&pair[1].trim()){$('lat').value=pair[0].trim();$('lon').value=pair[1].trim();}
  place='';dirty(true);showPicked();}));
$('radius').addEventListener('input',()=>{dirty(true);showRadius();if(map)fitRing();});
$('tz').addEventListener('change',()=>dirty(true));
$('save').onclick=async()=>{
  const c=coords();
  if(!c){setMsg($('locMsg'),'Those coordinates don\'t look right.',true);return;}
  $('save').disabled=true;
  try{
    const j=await post('/api/settings',new URLSearchParams({lat:c[0].toFixed(5),lon:c[1].toFixed(5),radius:$('radius').value,tz:$('tz').value,place}));
    if(j.ok){dirty(false);Object.assign(state,{lat:c[0],lon:c[1],radius:+$('radius').value,tz:$('tz').value,place});showMenu();setMsg($('locMsg'),'Saved.');}
    else{$('save').disabled=false;setMsg($('locMsg'),j.error||'Couldn\'t save.',true);}
  }catch(e){$('save').disabled=false;setMsg($('locMsg'),'Couldn\'t reach the display.',true);}
};

// ---- display: each change is saved as it's made
let saving=Promise.resolve();
function savePrefs(){
  const seq=++prefSeq;
  saving=saving.then(async()=>{
    if(seq!==prefSeq)return;  // a newer change is waiting
    const body=new URLSearchParams({clock24:radio('clock24'),units:radio('units'),brightDay:$('brightDay').value,
      brightNight:$('brightNight').value,quietMode:radio('quietMode'),quietStart:$('quietStart').value,quietEnd:$('quietEnd').value,
      notable:$('notable').checked?'1':'0'});
    try{const j=await post('/api/prefs',body);setMsg($('prefMsg'),j.ok?'':j.error||'Couldn\'t save.',true);}
    catch(e){setMsg($('prefMsg'),'Couldn\'t reach the display, so that change isn\'t saved.',true);}
    prefSeq++;
  });
}
$('display').addEventListener('input',()=>{prefSeq++;showPrefs();});
$('display').addEventListener('change',e=>{if(e.target.name==='clock24')fillHours();showPrefs();showRadius();showMenu();savePrefs();});

const setHealth=async url=>{setMsg($('healthErr'),'',true);
  try{const j=await post('/api/health',new URLSearchParams({url}));if(j.ok){$('healthUrl').value='';loadState();}else setMsg($('healthErr'),j.error,true);}
  catch(e){setMsg($('healthErr'),'Couldn\'t reach the display.',true);}};
$('healthSave').onclick=()=>{const u=$('healthUrl').value.trim();if(u)setHealth(u);else setMsg($('healthErr'),'Enter an address that starts with https://',true);};
$('healthStop').onclick=()=>setHealth('');

$('otaCheck').onclick=async()=>{
  try{await post('/api/ota/check');setMsg($('otaMsg'),'Checking...');}catch(e){setMsg($('otaMsg'),'Couldn\'t reach the display.',true);}
};

function askClear(on){$('clearAsk').hidden=on;$('clearSure').hidden=!on;if(page!=='history'||on)setMsg($('histMsg'),'');}
$('histClear').onclick=()=>askClear(true);$('histNo').onclick=()=>askClear(false);
$('histYes').onclick=async()=>{askClear(false);
  try{const j=await post('/api/history/clear');setMsg($('histMsg'),j.ok?'History cleared.':'Couldn\'t clear it.',!j.ok);}
  catch(e){setMsg($('histMsg'),'Couldn\'t reach the display.',true);}
};

fillHours();route();loadState();
let poll=setInterval(loadState,5000);
</script></body></html>)HTML";
