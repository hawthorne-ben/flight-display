// The single page served by portal.cpp. Plain HTML/CSS/JS with no bundled assets.
// It talks to /api/state, /api/scan, /api/wifi, /api/settings and /api/prefs.
// Address search runs in the phone's browser (OpenStreetMap Nominatim for the
// address, Open-Meteo for its time zone), so it needs the phone to have internet:
// on the setup hotspot it doesn't, and the page says so and offers coordinates.
#pragma once
#include <pgmspace.h>

static const char PORTAL_PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Flight Display</title>
<style>
:root{--bg:#111;--card:#1a1a1a;--line:#2e2e2e;--text:#ececec;--muted:#8e8e8e;--accent:#ececec;--on-accent:#111;--bad:#e5675f;--good:#8fbf98}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--text);font:16px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;padding:24px 16px 48px}
main{max-width:440px;margin:0 auto}
h1{font-size:13px;letter-spacing:.14em;text-transform:uppercase;color:var(--muted);margin:0 0 4px;font-weight:600}
.status{font-size:22px;font-weight:600;margin:0 0 24px}
.status small{display:block;font-size:14px;font-weight:400;color:var(--muted);margin-top:2px}
section{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:18px;margin-bottom:16px}
h2{font-size:15px;margin:0 0 14px;font-weight:600}
label{display:block;font-size:13px;color:var(--muted);margin:12px 0 6px}
input,select{width:100%;font:inherit;color:var(--text);background:var(--bg);border:1px solid var(--line);border-radius:9px;padding:11px 12px;-webkit-appearance:none;appearance:none}
input:focus,select:focus{outline:none;border-color:#6a6a6a}
input[type=range]{padding:0;border:0;background:none;-webkit-appearance:auto;appearance:auto;accent-color:var(--text)}
input[type=checkbox]{width:auto;-webkit-appearance:auto;appearance:auto;accent-color:var(--text);margin:0 8px 0 0;vertical-align:-2px}
select{padding-right:36px;background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='12' height='8'%3E%3Cpath d='M1 1l5 5 5-5' fill='none' stroke='%238e8e8e' stroke-width='1.6'/%3E%3C/svg%3E");background-repeat:no-repeat;background-position:right 14px center}
.row{display:flex;gap:10px}.row>div{flex:1}
.inline{display:flex;gap:8px}.inline input{flex:1}.inline button{width:auto;margin:0;padding:11px 16px}
button{width:100%;margin-top:16px;font:inherit;font-weight:600;color:var(--on-accent);background:var(--accent);border:0;border-radius:9px;padding:12px}
button:disabled{opacity:.5}
.link{background:none;color:var(--text);width:auto;padding:0;margin:0 0 0 6px;font-weight:500;font-size:13px;text-decoration:underline;text-underline-offset:2px}
.results{margin-top:8px}
.results button{display:block;text-align:left;margin:6px 0 0;background:var(--bg);color:var(--text);border:1px solid var(--line);font-weight:400;font-size:14px}
#map{height:240px;margin-top:12px;border-radius:10px;border:1px solid var(--line);background:#1d1d1d}#map.hidden{display:none}.leaflet-container{font:12px system-ui;background:#1d1d1d}.dark{filter:invert(1) hue-rotate(180deg) brightness(.85) contrast(.9) saturate(.5)}
.picked{margin-top:12px;font-size:15px}.picked small{display:block;color:var(--muted);font-size:13px}
.msg{font-size:14px;margin-top:12px;min-height:1em;color:var(--muted)}
.msg.bad{color:var(--bad)}.msg.good{color:var(--good)}
.hint{font-size:13px;color:var(--muted);margin-top:8px}
details{margin-top:14px}summary{font-size:13px;color:var(--muted);cursor:pointer}
.val{float:right;color:var(--text)}
.check{display:block;margin-top:14px;color:var(--text);font-size:15px}
footer{text-align:center;font-size:12px;color:var(--muted);margin-top:24px}footer div{margin-top:6px}footer a{color:inherit}
.hidden{display:none}
</style></head><body><main>
<h1>Flight Display</h1>
<p class="status" id="status">Loading...</p>

<section>
<h2>Wi-Fi</h2>
<label for="net">Network <button class="link" id="rescan" type="button">Refresh</button></label>
<select id="net"><option>Looking for networks...</option></select>
<div id="otherWrap" class="hidden"><label for="other">Network name</label><input id="other" autocomplete="off" autocapitalize="none"></div>
<label for="pass">Password</label>
<input id="pass" type="password" autocomplete="current-password">
<button id="join" type="button">Join network</button>
<div class="msg" id="wifiMsg"></div>
</section>

<section>
<h2>Location</h2>
<label for="addr">Find an address or place</label>
<div class="inline"><input id="addr" autocomplete="street-address" placeholder="e.g. 1st Ave & Pike St, Seattle"><button id="find" type="button">Find</button></div>
<div class="results" id="results"></div>
<div class="picked" id="picked"></div>
<div id="map" class="hidden"></div>
<p class="hint" id="mapHint" hidden>Drag the pin (or tap the map) to fine-tune. The circle is the watch radius.</p>
<details id="coords"><summary>Enter coordinates instead</summary>
<div class="row">
<div><label for="lat">Latitude</label><input id="lat" inputmode="decimal"></div>
<div><label for="lon">Longitude</label><input id="lon" inputmode="decimal"></div>
</div>
<p class="hint">In Google Maps, long-press (or right-click) a spot and tap the coordinates to copy them.</p>
</details>
<label for="radius">Watch radius <span class="val" id="radiusVal"></span></label>
<input id="radius" type="range" min="1" max="13" step="1">
<p class="hint">How far out a plane can be and still show. Under the approach, 5 to 9 miles catches arrivals without far-off traffic.</p>
<label for="tz">Time zone</label>
<select id="tz">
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
</select>
<button id="save" type="button">Save location</button>
<div class="msg" id="locMsg"></div>
</section>

<section>
<h2>Display</h2>
<div class="row">
<div><label for="clock24">Clock</label><select id="clock24"><option value="0">12-hour</option><option value="1">24-hour</option></select></div>
<div><label for="units">Units</label><select id="units"><option value="0">ft, mph, mi</option><option value="1">ft, kt, nm</option><option value="2">m, km/h, km</option></select></div>
</div>
<label for="brightDay">Daytime brightness <span class="val" id="brightDayVal"></span></label>
<input id="brightDay" type="range" min="5" max="100" step="5">
<label for="brightNight">Night brightness <span class="val" id="brightNightVal"></span></label>
<input id="brightNight" type="range" min="1" max="100" step="1">
<p class="hint">It eases between the two around sunset and sunrise, and warms its colours at night.</p>
<label for="quietMode">Quiet hours</label>
<select id="quietMode"><option value="0">Off</option><option value="1">Dim and hold still</option><option value="2">Screen off</option></select>
<div class="row" id="quietHours">
<div><label for="quietStart">From</label><select id="quietStart"></select></div>
<div><label for="quietEnd">Until</label><select id="quietEnd"></select></div>
</div>
<label class="check"><input type="checkbox" id="notable">Highlight unusual aircraft</label>
<p class="hint">Widebodies, first sightings, rare airlines, military. These light up the edge and stay on screen while they're nearby, unless a plane is right overhead. Emergencies always show.</p>
<button id="savePrefs" type="button">Save display settings</button>
<div class="msg" id="prefMsg"></div>
</section>

<section>
<h2>Software</h2>
<p class="hint" id="otaInfo"></p>
<button id="otaCheck" type="button">Check for updates</button>
<div class="msg" id="otaMsg"></div>
<details><summary>Recent restarts and updates</summary><ul id="otaHist" class="hint"></ul></details>
</section>

<section>
<h2>History</h2>
<p class="hint">The past month of flights, for swiping back and the stats page.</p>
<button id="histClear" type="button">Clear history</button>
<div class="msg" id="histMsg"></div>
</section>

<footer><div id="foot"></div><div id="sky"></div>
<div>Ground imagery: <a href="https://s2maps.eu" target="_blank" rel="noopener">Sentinel-2 cloudless</a> by EOX IT Services GmbH
(contains modified Copernicus Sentinel data 2023). Weather: <a href="https://open-meteo.com" target="_blank" rel="noopener">Open-Meteo</a>.</div></footer>
</main>
<script>
const $=id=>document.getElementById(id);
let state=null,pollTimer=null,place='';

function setMsg(el,text,kind){el.textContent=text||'';el.className='msg'+(kind?' '+kind:'');}
function hourLabel(h){return $('clock24').value==='1'?String(h).padStart(2,'0')+':00':((h%12)||12)+(h<12?' AM':' PM');}
function fillHours(){for(const id of ['quietStart','quietEnd']){const sel=$(id),v=sel.value;sel.textContent='';
  for(let h=0;h<24;h++)sel.add(new Option(hourLabel(h),h));if(v!=='')sel.value=v;}}
function showRadius(){const nm=+$('radius').value,u=$('units').value;$('radiusVal').textContent=u==='2'?(nm*1.852).toFixed(1)+' km':u==='1'?nm+' nm':(nm*1.15078).toFixed(1)+' mi';}
function showBright(){$('brightDayVal').textContent=$('brightDay').value+'%';$('brightNightVal').textContent=$('brightNight').value+'%';
  $('quietHours').classList.toggle('hidden',$('quietMode').value==='0');}
function showPicked(){const el=$('picked');el.textContent='';const lat=parseFloat($('lat').value),lon=parseFloat($('lon').value);
  if(!(lat>=-90&&lat<=90))return;const b=document.createElement('span'),sm=document.createElement('small');
  b.textContent=place||'Custom location';sm.textContent=lat.toFixed(4)+', '+lon.toFixed(4);el.append(b,sm);showMap();}

// Preview map: Leaflet with OpenStreetMap's own tiles (no API key), darkened with a CSS filter. Loaded
// from the internet by the phone, so it's skipped on the setup hotspot (no internet)
// and the page works the same without it.
let map,pin,ring,leaflet;
function loadLeaflet(){return leaflet||(leaflet=new Promise((ok,no)=>{
  // Stylesheet loaded here too, not in <head>, so the setup hotspot never waits on it.
  const css=document.createElement('link');css.rel='stylesheet';css.href='https://unpkg.com/leaflet@1.9.4/dist/leaflet.css';
  css.integrity='sha256-p4NxAoJBhIIN+hmNHrzRCf9tD/miZyoHS5obTRR9BMY=';css.crossOrigin='';document.head.append(css);
  const sc=document.createElement('script');
  sc.src='https://unpkg.com/leaflet@1.9.4/dist/leaflet.js';sc.integrity='sha256-20nQCchB9co0qIjJZRGuk2/Z9VM+kNiyxNV1lvTlZBo=';
  sc.crossOrigin='';sc.onload=ok;sc.onerror=no;document.head.append(sc);}));}
async function showMap(){
  const lat=parseFloat($('lat').value),lon=parseFloat($('lon').value);
  if(!(lat>=-90&&lat<=90&&lon>=-180&&lon<=180)||(state&&state.mode==='setup'))return;
  try{await loadLeaflet();}catch(e){return;}
  $('map').classList.remove('hidden');$('mapHint').hidden=false;
  if(!map){
    map=L.map('map',{zoomControl:false,attributionControl:true});
    L.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png',{maxZoom:19,className:'dark',
      attribution:'&copy; OpenStreetMap'}).addTo(map);
    ring=L.circle([lat,lon],{radius:1,color:'#ececec',weight:1,opacity:.6,fillOpacity:.06,interactive:false}).addTo(map);
    pin=L.circleMarker([lat,lon],{radius:7,color:'#111',weight:2,fillColor:'#ececec',fillOpacity:1}).addTo(map);
    const moveTo=ll=>{$('lat').value=ll.lat.toFixed(5);$('lon').value=ll.lng.toFixed(5);$('lat').dataset.touched=1;
      place='';showPicked();nameSpot(ll.lat,ll.lng);};
    map.on('click',e=>moveTo(e.latlng));
    // circleMarker isn't draggable; drag a transparent marker on top of it instead.
    const handle=L.marker([lat,lon],{draggable:true,opacity:0}).addTo(map);
    handle.on('drag',e=>pin.setLatLng(e.target.getLatLng()));
    handle.on('dragend',e=>moveTo(e.target.getLatLng()));
    map._handle=handle;
  }
  pin.setLatLng([lat,lon]);map._handle.setLatLng([lat,lon]);
  ring.setLatLng([lat,lon]);ring.setRadius(+$('radius').value*1852);
  map.invalidateSize();fitRing();
}
function fitRing(){map.fitBounds(ring.getLatLng().toBounds(ring.getRadius()*2),{padding:[8,8]});}
// Name a dropped pin by its nearest address.
let nameSeq=0;
async function nameSpot(lat,lon){const seq=++nameSeq;
  try{const r=await (await fetch('https://nominatim.openstreetmap.org/reverse?format=jsonv2&addressdetails=1&zoom=18&lat='+lat.toFixed(5)+'&lon='+lon.toFixed(5))).json();
    if(seq===nameSeq&&r&&r.address){place=labelFor(r);showPicked();}}catch(e){}}

async function loadState(){
  try{const r=await fetch('/api/state',{cache:'no-store'});state=await r.json();}catch(e){return;}
  const s=state;
  const st=$('status');st.textContent='';
  const main=document.createElement('span'),sub=document.createElement('small');
  if(s.mode==='online'){main.textContent='Connected to '+s.ssid;sub.textContent='Watching around '+(s.place||'your location');}
  else if(s.mode==='setup'){main.textContent='Set up Wi-Fi';sub.textContent=s.ssid?('Saved network: "'+s.ssid+'"'):'Pick your home network below';}
  else{main.textContent='Connecting to '+s.ssid+'...';}
  st.append(main,sub);
  if(/^(Joining|Couldn't|Connected)/.test(s.message))setMsg($('wifiMsg'),s.message,/^Couldn't/.test(s.message)?'bad':(/^Connected/.test(s.message)?'good':''));
  if(!$('lat').dataset.touched){$('lat').value=s.lat;$('lon').value=s.lon;$('radius').value=s.radius;$('tz').value=s.tz;place=s.place||'';
    if($('tz').value!==s.tz){const o=new Option('Custom ('+s.tz+')',s.tz);$('tz').add(o);$('tz').value=s.tz;}
    showRadius();showPicked();}
  if(!$('savePrefs').dataset.touched&&s.prefs){const p=s.prefs;
    $('clock24').value=p.clock24?'1':'0';$('units').value=p.units;fillHours();showRadius();
    $('brightDay').value=p.brightDay;$('brightNight').value=p.brightNight;$('quietMode').value=p.quietMode;
    $('quietStart').value=p.quietStart;$('quietEnd').value=p.quietEnd;$('notable').checked=p.notable;showBright();}
  $('foot').textContent='Firmware '+s.version+(s.ip?' · '+s.ip:'')+' · '+s.host+'.local';
  const g=s.ground||{},sky=[];
  if(g.want)sky.push(g.have>=g.want?'Satellite ground ready ('+g.have+' tiles)':g.full?'Satellite ground: flash full at '+g.have+' of '+g.want+' tiles':'Downloading satellite ground: '+g.have+' of '+g.want+' tiles');
  if(s.cloudCover>=0)sky.push('cloud cover '+s.cloudCover+'%');
  $('sky').textContent=sky.join(' · ');
  $('join').disabled=s.joining;
  const o=s.ota||{};
  $('otaInfo').textContent='Running '+s.version+(o.pending?' (new: confirming)':'')+'. It checks for updates every night and installs them itself.';
  if(o.phase&&o.phase!=='idle')setMsg($('otaMsg'),o.phase==='downloading'?'Downloading '+o.latest+': '+o.pct+'%':o.phase==='restarting'?'Installed '+o.latest+', restarting':'Checking...','');
  else if(o.message)setMsg($('otaMsg'),o.message,/^(Up to date|Updated)/.test(o.message)?'good':'');
  const ul=$('otaHist');ul.textContent='';
  for(const h of o.history||[]){const li=document.createElement('li');
    li.textContent=(h.at?new Date(h.at*1000).toLocaleString():'time unknown')+' · '+h.ver+' · '+h.what+(h.why?' ('+h.why+')':'');ul.append(li);}
}

async function scan(){
  const sel=$('net');
  for(let i=0;i<15;i++){
    let r;try{r=await (await fetch('/api/scan',{cache:'no-store'})).json();}catch(e){break;}
    if(!r.scanning){
      sel.textContent='';
      const seen=new Set();
      for(const n of r.networks){if(seen.has(n.ssid))continue;seen.add(n.ssid);
        sel.add(new Option(n.ssid+(n.open?' (open)':''),n.ssid));}
      sel.add(new Option('Other network...','__other'));
      if(state&&state.ssid&&seen.has(state.ssid))sel.value=state.ssid;
      sel.onchange();return;
    }
    await new Promise(res=>setTimeout(res,1000));
  }
  sel.textContent='';sel.add(new Option('Other network...','__other'));sel.onchange();
}
$('net').onchange=()=>{$('otherWrap').classList.toggle('hidden',$('net').value!=='__other');};
$('rescan').onclick=()=>{$('net').innerHTML='<option>Looking for networks...</option>';scan();};

$('join').onclick=async()=>{
  const ssid=$('net').value==='__other'?$('other').value.trim():$('net').value;
  if(!ssid){setMsg($('wifiMsg'),'Choose a network.','bad');return;}
  const body=new URLSearchParams({ssid,pass:$('pass').value});
  $('join').disabled=true;
  setMsg($('wifiMsg'),'Joining "'+ssid+'"... Your phone may disconnect from the display for a moment. If it does, check the display to see how it went.');
  try{await fetch('/api/wifi',{method:'POST',body});}catch(e){}
  clearInterval(pollTimer);pollTimer=setInterval(loadState,2000);
};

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

async function pick(r){
  const lat=+r.lat,lon=+r.lon;
  $('lat').value=lat.toFixed(5);$('lon').value=lon.toFixed(5);place=labelFor(r);$('lat').dataset.touched=1;
  $('results').textContent='';showPicked();
  setMsg($('locMsg'),'Looking up the time zone...');
  try{const z=await (await fetch('https://api.open-meteo.com/v1/forecast?latitude='+lat.toFixed(3)+'&longitude='+lon.toFixed(3)+'&timezone=auto&forecast_days=1')).json();
    if(TZ[z.timezone]){$('tz').value=TZ[z.timezone];setMsg($('locMsg'),'Time zone set to '+$('tz').selectedOptions[0].text+'. Press Save to use this location.');}
    else setMsg($('locMsg'),'Choose the time zone ('+z.timezone+') below, then press Save.');
  }catch(e){setMsg($('locMsg'),'Check the time zone below, then press Save.');}
}

async function find(){
  const q=$('addr').value.trim();if(!q)return;
  const box=$('results');box.textContent='';setMsg($('locMsg'),'Searching...');$('find').disabled=true;
  try{
    const res=await (await fetch('https://nominatim.openstreetmap.org/search?format=jsonv2&addressdetails=1&limit=5&q='+encodeURIComponent(q))).json();
    if(!res.length){setMsg($('locMsg'),'Nothing found. Try adding the city.','bad');return;}
    setMsg($('locMsg'),res.length>1?'Pick the right one:':'');
    if(res.length===1){pick(res[0]);return;}
    for(const r of res){const b=document.createElement('button');b.type='button';b.textContent=r.display_name;b.onclick=()=>pick(r);box.append(b);}
  }catch(e){
    setMsg($('locMsg'),state&&state.mode==='setup'?'Address search needs internet, which the setup hotspot doesn\'t have. Finish Wi-Fi first, or enter coordinates below.':'Couldn\'t reach the address search. Try again, or enter coordinates below.','bad');
    $('coords').open=true;
  }finally{$('find').disabled=false;}
}
$('find').onclick=find;
$('addr').addEventListener('keydown',e=>{if(e.key==='Enter'){e.preventDefault();find();}});

['lat','lon'].forEach(id=>$(id).addEventListener('input',()=>{$('lat').dataset.touched=1;place='';showPicked();}));
$('radius').addEventListener('input',()=>{$('lat').dataset.touched=1;showRadius();if(ring){ring.setRadius(+$('radius').value*1852);fitRing();}});
$('tz').addEventListener('change',()=>{$('lat').dataset.touched=1;});
$('save').onclick=async()=>{
  const lat=parseFloat($('lat').value),lon=parseFloat($('lon').value),radius=parseInt($('radius').value,10);
  if(!(lat>=-90&&lat<=90&&lon>=-180&&lon<=180)){setMsg($('locMsg'),'Those coordinates don\'t look right.','bad');return;}
  try{
    const r=await fetch('/api/settings',{method:'POST',body:new URLSearchParams({lat:lat.toFixed(5),lon:lon.toFixed(5),radius,tz:$('tz').value,place})});
    const j=await r.json();setMsg($('locMsg'),j.ok?'Saved. The display switches over on its next update.':(j.error||'Couldn\'t save.'),j.ok?'good':'bad');
    if(j.ok){delete $('lat').dataset.touched;loadState();}
  }catch(e){setMsg($('locMsg'),'Couldn\'t reach the display.','bad');}
};

// ---- display preferences
['clock24','units','brightDay','brightNight','quietMode','quietStart','quietEnd','notable'].forEach(id=>{
  const mark=()=>{$('savePrefs').dataset.touched=1;showBright();};$(id).addEventListener('input',mark);$(id).addEventListener('change',mark);});
$('clock24').addEventListener('change',fillHours);
$('units').addEventListener('change',showRadius);
$('savePrefs').onclick=async()=>{
  const body=new URLSearchParams({clock24:$('clock24').value,units:$('units').value,brightDay:$('brightDay').value,
    brightNight:$('brightNight').value,quietMode:$('quietMode').value,quietStart:$('quietStart').value,quietEnd:$('quietEnd').value,
    notable:$('notable').checked?'1':'0'});
  try{const j=await (await fetch('/api/prefs',{method:'POST',body})).json();
    setMsg($('prefMsg'),j.ok?'Saved.':(j.error||'Couldn\'t save.'),j.ok?'good':'bad');if(j.ok)delete $('savePrefs').dataset.touched;
  }catch(e){setMsg($('prefMsg'),'Couldn\'t reach the display.','bad');}
};

$('otaCheck').onclick=async()=>{
  try{await fetch('/api/ota/check',{method:'POST'});setMsg($('otaMsg'),'Checking...','');}catch(e){setMsg($('otaMsg'),'Couldn\'t reach the display.','bad');}
};

$('histClear').onclick=async()=>{
  if(!confirm('Clear all flight history and stats? This can\'t be undone.'))return;
  try{const r=await fetch('/api/history/clear',{method:'POST'});const j=await r.json();
    setMsg($('histMsg'),j.ok?'History cleared.':'Couldn\'t clear it.',j.ok?'good':'bad');}
  catch(e){setMsg($('histMsg'),'Couldn\'t reach the display.','bad');}
};

fillHours();
loadState().then(scan);
pollTimer=setInterval(loadState,5000);
</script></body></html>)HTML";
