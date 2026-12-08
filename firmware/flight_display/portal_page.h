// The single page served by portal.cpp. Plain HTML/CSS/JS, no external assets (the setup
// hotspot has no internet). It talks to /api/state, /api/scan, /api/wifi and /api/settings.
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
select{padding-right:36px;background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='12' height='8'%3E%3Cpath d='M1 1l5 5 5-5' fill='none' stroke='%238e8e8e' stroke-width='1.6'/%3E%3C/svg%3E");background-repeat:no-repeat;background-position:right 14px center}
.row{display:flex;gap:10px}.row>div{flex:1}
button{width:100%;margin-top:16px;font:inherit;font-weight:600;color:var(--on-accent);background:var(--accent);border:0;border-radius:9px;padding:12px}
button:disabled{opacity:.5}
.link{background:none;color:var(--text);width:auto;padding:0;margin:0 0 0 6px;font-weight:500;font-size:13px;text-decoration:underline;text-underline-offset:2px}
.msg{font-size:14px;margin-top:12px;min-height:1em;color:var(--muted)}
.msg.bad{color:var(--bad)}.msg.good{color:var(--good)}
.hint{font-size:13px;color:var(--muted);margin-top:8px}
footer{text-align:center;font-size:12px;color:var(--muted);margin-top:24px}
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
<div class="row">
<div><label for="lat">Latitude</label><input id="lat" inputmode="decimal"></div>
<div><label for="lon">Longitude</label><input id="lon" inputmode="decimal"></div>
</div>
<p class="hint">In Google Maps, long-press (or right-click) your home and tap the coordinates to copy them.</p>
<label for="radius">Watch radius (nautical miles)</label>
<input id="radius" type="number" min="1" max="50" step="1">
<label for="tz">Time zone</label>
<select id="tz">
<option value="PST8PDT,M3.2.0,M11.1.0">Pacific</option>
<option value="MST7MDT,M3.2.0,M11.1.0">Mountain</option>
<option value="MST7">Arizona</option>
<option value="CST6CDT,M3.2.0,M11.1.0">Central</option>
<option value="EST5EDT,M3.2.0,M11.1.0">Eastern</option>
<option value="UTC0">UTC</option>
</select>
<button id="save" type="button">Save</button>
<div class="msg" id="locMsg"></div>
</section>

<footer id="foot"></footer>
</main>
<script>
const $=id=>document.getElementById(id);
let state=null,pollTimer=null;

function setMsg(el,text,kind){el.textContent=text||'';el.className='msg'+(kind?' '+kind:'');}

async function loadState(){
  try{
    const r=await fetch('/api/state',{cache:'no-store'});state=await r.json();
  }catch(e){return;}
  const s=state;
  const st=$('status');st.textContent='';
  const main=document.createElement('span'),sub=document.createElement('small');
  if(s.mode==='online'){main.textContent='Connected to '+s.ssid;sub.textContent='Showing flights within '+s.radius+' nm';}
  else if(s.mode==='setup'){main.textContent='Set up Wi-Fi';sub.textContent=s.ssid?('Can\'t reach "'+s.ssid+'"'):'Pick your home network below';}
  else{main.textContent='Connecting to '+s.ssid+'...';}
  st.append(main,sub);
  if(/^(Joining|Couldn't|Connected)/.test(s.message))setMsg($('wifiMsg'),s.message,/^Couldn't/.test(s.message)?'bad':(/^Connected/.test(s.message)?'good':''));
  if(!$('lat').dataset.touched){$('lat').value=s.lat;$('lon').value=s.lon;$('radius').value=s.radius;$('tz').value=s.tz;
    if($('tz').value!==s.tz){const o=new Option('Custom ('+s.tz+')',s.tz);$('tz').add(o);$('tz').value=s.tz;}}
  $('foot').textContent='Firmware '+s.version+(s.ip?' · '+s.ip:'')+' · '+s.host+'.local';
  $('join').disabled=s.joining;
}

async function scan(){
  const sel=$('net');
  for(let i=0;i<15;i++){
    let r;try{r=await (await fetch('/api/scan',{cache:'no-store'})).json();}catch(e){break;}
    if(!r.scanning){
      sel.textContent='';
      const seen=new Set();
      for(const n of r.networks){if(seen.has(n.ssid))continue;seen.add(n.ssid);
        const o=new Option(n.ssid+(n.open?' (open)':''),n.ssid);sel.add(o);}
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

['lat','lon','radius'].forEach(id=>$(id).addEventListener('input',()=>{$('lat').dataset.touched=1;}));
$('tz').addEventListener('change',()=>{$('lat').dataset.touched=1;});
$('save').onclick=async()=>{
  const lat=parseFloat($('lat').value),lon=parseFloat($('lon').value),radius=parseInt($('radius').value,10);
  if(!(lat>=-90&&lat<=90&&lon>=-180&&lon<=180)){setMsg($('locMsg'),'Those coordinates don\'t look right.','bad');return;}
  if(!(radius>=1&&radius<=50)){setMsg($('locMsg'),'Radius must be 1 to 50 nm.','bad');return;}
  try{
    const r=await fetch('/api/settings',{method:'POST',body:new URLSearchParams({lat,lon,radius,tz:$('tz').value})});
    const j=await r.json();setMsg($('locMsg'),j.ok?'Saved.':(j.error||'Couldn\'t save.'),j.ok?'good':'bad');
    if(j.ok)delete $('lat').dataset.touched;
  }catch(e){setMsg($('locMsg'),'Couldn\'t reach the display.','bad');}
};

loadState().then(scan);
pollTimer=setInterval(loadState,5000);
</script></body></html>)HTML";
