"""Local review page for the preview samples: grouped into collapsible sections,
newest first, with a comment box per sample. Comments save as you type to
tools/preview/comments.json, which Claude reads back; mark one resolved once
it's dealt with. Samples whose image changed since you last looked get a badge.

    python3 tools/preview/review.py        # http://localhost:8765

Re-run tools/preview/run.sh and reload to see new renders; comments stay
attached to the sample name.
"""
import hashlib
import json
import os
import re
import sys
import time
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlparse

HERE = Path(__file__).resolve().parent
OUT = HERE / "out"
COMMENTS = HERE / "comments.json"
PORT = int(os.environ.get("PORT", "8765"))

# Section per sample, first match wins. Order here is the order on the page.
GROUPS = [
    ("Places", r"_over_"),
    ("Sky and weather", r"_sky_|night"),
    ("Setup and system", r"setup|connecting|hold|settings_link|change_wifi|cant_reach|stale|clear_skies"),
    ("Plane silhouettes", r"^gallery"),
    ("Flights", r""),
]


def group_of(name):
    for g, pat in GROUPS:
        if re.search(pat, name):
            return g
    return GROUPS[-1][0]


PAGE = r"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Flight display review</title>
<style>
:root{--bg:#121214;--panel:#1a1a1d;--card:#1f1f23;--line:#2f2f35;--text:#ececec;--muted:#8e8e96;--accent:#7fb2ff;--new:#f2b84b;--good:#8fbf98}
*{box-sizing:border-box}html,body{margin:0;height:100%}
body{background:var(--bg);color:var(--text);font:14px/1.45 system-ui,sans-serif;display:grid;grid-template-columns:240px 1fr;grid-template-rows:auto 1fr}
header{grid-column:1/-1;display:flex;gap:12px;align-items:center;padding:10px 16px;border-bottom:1px solid var(--line);background:var(--panel)}
h1{font-size:15px;margin:0 8px 0 0;white-space:nowrap}
input[type=search]{background:var(--bg);color:var(--text);border:1px solid var(--line);border-radius:8px;padding:6px 10px;width:220px}
.btn{white-space:nowrap;background:var(--card);color:var(--text);border:1px solid var(--line);border-radius:8px;padding:6px 10px;cursor:pointer;font:inherit}
.btn:hover{border-color:#4a4a55}.btn.on{border-color:var(--accent);color:var(--accent)}
#stamp{margin-left:auto;color:var(--muted);font-size:12px;white-space:nowrap}
nav{border-right:1px solid var(--line);padding:12px;overflow:auto;background:var(--panel)}
nav a{display:flex;justify-content:space-between;gap:8px;padding:7px 10px;border-radius:8px;color:var(--text);text-decoration:none}
nav a:hover{background:var(--card)}nav .n{color:var(--muted);font-size:12px}
nav h3{font-size:11px;letter-spacing:.06em;text-transform:uppercase;color:var(--muted);margin:16px 10px 6px}
nav label{display:flex;gap:8px;align-items:center;padding:5px 10px;cursor:pointer;color:var(--muted)}
main{overflow:auto;padding:16px 20px 60px}
details.sec{margin-bottom:14px;border:1px solid var(--line);border-radius:12px;background:var(--panel)}
details.sec>summary{list-style:none;cursor:pointer;padding:12px 16px;display:flex;gap:10px;align-items:center;font-weight:600}
details.sec>summary::-webkit-details-marker{display:none}
details.sec>summary:before{content:'\25B8';color:var(--muted);transition:transform .15s}
details.sec[open]>summary:before{transform:rotate(90deg)}
.pill{font-size:11px;font-weight:500;border-radius:999px;padding:1px 8px;background:var(--card);color:var(--muted);border:1px solid var(--line)}
.pill.new{color:#1a1206;background:var(--new);border-color:var(--new)}.pill.open{color:var(--accent);border-color:#34507a}
summary .act{margin-left:auto;font-weight:400}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(400px,1fr));gap:14px;padding:0 14px 14px}
.card{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:10px}
.card.has{border-color:#34507a}.card.done{opacity:.55}
.card h2{font:600 12px ui-monospace,monospace;margin:0 0 8px;display:flex;gap:8px;align-items:center}
.card h2 .when{margin-left:auto;color:var(--muted);font-weight:400}
img{display:block;width:100%;height:auto;border-radius:6px;image-rendering:pixelated;cursor:zoom-in;background:#000}
textarea{width:100%;min-height:52px;margin-top:8px;background:var(--bg);color:var(--text);border:1px solid var(--line);border-radius:8px;padding:7px;font:inherit;resize:vertical}
.row{display:flex;justify-content:space-between;align-items:center;margin-top:4px;color:var(--muted);font-size:12px}
.row label{display:flex;gap:6px;align-items:center;cursor:pointer}.saved{color:var(--good)}
#general{margin-bottom:14px}
#lb{position:fixed;inset:0;background:rgba(0,0,0,.88);display:none;z-index:9;grid-template-columns:1fr 360px;gap:20px;padding:24px}
#lb.on{display:grid}#lb img{max-width:100%;max-height:calc(100vh - 48px);width:auto;margin:auto;cursor:default}
#lb aside{background:var(--panel);border-radius:12px;padding:16px;display:flex;flex-direction:column;gap:10px}
#lb aside h2{font:600 13px ui-monospace,monospace;margin:0}#lb textarea{flex:1;min-height:140px}
#lb .hint{color:var(--muted);font-size:12px}
</style></head><body>
<header><h1>Flight display review</h1>
<input type="search" id="filter" placeholder="Filter samples  ( / )">
<button class="btn" id="order" title="Sort order"></button>
<button class="btn" id="expand">Expand all</button><button class="btn" id="collapse">Collapse all</button>
<button class="btn" id="seenAll" title="Clear the changed badges">Mark all seen</button>
<span id="stamp"></span></header>
<nav><h3>Sections</h3><div id="toc"></div>
<h3>Show</h3>
<label><input type="checkbox" id="onlyNew"> Only changed</label>
<label><input type="checkbox" id="onlyOpen"> Only open comments</label>
<label><input type="checkbox" id="hideDone"> Hide resolved</label>
<h3>Keys</h3><div style="padding:0 10px;color:var(--muted);font-size:12px">Click an image for full size; ← → to step, Esc to close.</div>
</nav>
<main id="main"><section id="general"></section><div id="secs"></div></main>
<div id="lb"><img id="lbImg" alt=""><aside><h2 id="lbName"></h2><div class="hint" id="lbPos"></div><div id="lbBox"></div>
<div class="hint">← → previous / next · Esc close</div></aside></div>
<script>
const $=id=>document.getElementById(id);let data={},images=[],visible=[],lbIndex=-1;
const store={get:(k,d)=>{try{return JSON.parse(localStorage.getItem('review.'+k))??d}catch(e){return d}},set:(k,v)=>localStorage.setItem('review.'+k,JSON.stringify(v))};
let seen=store.get('seen',{}),openSecs=store.get('open',null),newestFirst=store.get('newest',true);
const isNew=im=>seen[im.name]!==im.hash;
function markSeen(list){for(const im of list)seen[im.name]=im.hash;store.set('seen',seen);}
const num=n=>{const m=n.match(/^(\d+)/);return m?+m[1]:1e9;};
async function load(){
  const r=await (await fetch('/api/list',{cache:'no-store'})).json();images=r.images;data=r.comments;
  if(!Object.keys(seen).length)markSeen(images);  // first visit: nothing is "changed"
  $('stamp').textContent='Rendered '+new Date(r.rendered*1000).toLocaleString();render();}
function commentBox(name,big){
  const c=data[name]||{text:'',resolved:false};const wrap=document.createElement('div');
  const ta=document.createElement('textarea');ta.placeholder=name==='_general'?'General notes for this round...':'Comment on this sample...';ta.value=c.text;
  const row=document.createElement('div');row.className='row';const st=document.createElement('span');
  const lb=document.createElement('label');const cb=document.createElement('input');cb.type='checkbox';cb.checked=!!c.resolved;lb.append(cb,'Resolved');row.append(st,lb);
  let t;const save=async()=>{const r=await fetch('/api/comment',{method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify({name,text:ta.value,resolved:cb.checked})});data[name]=(await r.json()).comment;
    st.textContent='Saved';st.className='saved';setTimeout(()=>st.textContent='',1500);if(!big)refreshCard(name);updateCounts();};
  ta.oninput=()=>{st.textContent='...';st.className='';clearTimeout(t);t=setTimeout(save,600);};cb.onchange=save;
  wrap.append(ta,row);return wrap;}
function refreshCard(name){const el=document.querySelector(`.card[data-name="${name}"]`);if(!el)return;const c=data[name]||{};
  el.classList.toggle('has',!!(c.text&&c.text.trim()));el.classList.toggle('done',!!c.resolved);}
function card(im){
  const c=data[im.name]||{};const el=document.createElement('div');el.className='card';el.dataset.name=im.name;
  const h=document.createElement('h2');h.append(im.name);
  if(isNew(im)){const b=document.createElement('span');b.className='pill new';b.textContent='changed';h.append(b);}
  const w=document.createElement('span');w.className='when';w.textContent=c.updated?'commented '+new Date(c.updated*1000).toLocaleDateString():'';h.append(w);
  const img=document.createElement('img');img.loading='lazy';img.src='/img/'+im.file+'?v='+im.hash;img.onclick=()=>openLb(im.name);
  el.append(h,img,commentBox(im.name));refreshCardEl(el,c);return el;}
function refreshCardEl(el,c){el.classList.toggle('has',!!(c.text&&c.text.trim()));el.classList.toggle('done',!!c.resolved);}
function passes(im){const c=data[im.name]||{},q=$('filter').value.toLowerCase();
  if(q&&!im.name.toLowerCase().includes(q))return false;
  if($('onlyNew').checked&&!isNew(im))return false;
  if($('onlyOpen').checked&&!(c.text&&c.text.trim()&&!c.resolved))return false;
  if($('hideDone').checked&&c.resolved)return false;return true;}
function groups(){const order=[...new Set(images.map(i=>i.group))];return order.map(g=>({g,items:images.filter(i=>i.group===g)
  .sort((a,b)=>newestFirst?num(b.name)-num(a.name):num(a.name)-num(b.name))}));}
function render(){
  $('order').textContent=newestFirst?'Newest first':'Oldest first';
  const gen=$('general');gen.textContent='';const gd=document.createElement('details');gd.className='sec';gd.open=!!(data._general&&data._general.text);
  const gs=document.createElement('summary');gs.textContent='General notes';gd.append(gs);const gb=commentBox('_general');gb.style.padding='0 14px 14px';gd.append(gb);gen.append(gd);
  const secs=$('secs');secs.textContent='';visible=[];const toc=$('toc');toc.textContent='';
  for(const {g,items} of groups()){
    const shown=items.filter(passes);if(!shown.length)continue;visible.push(...shown);
    const id='sec-'+g.replace(/\W+/g,'-');const d=document.createElement('details');d.className='sec';d.id=id;
    d.open=openSecs?openSecs.includes(g):true;
    d.ontoggle=()=>{const o=new Set(openSecs||groups().map(x=>x.g));d.open?o.add(g):o.delete(g);openSecs=[...o];store.set('open',openSecs);};
    const s=document.createElement('summary');const nNew=shown.filter(isNew).length,nOpen=shown.filter(i=>{const c=data[i.name]||{};return c.text&&c.text.trim()&&!c.resolved}).length;
    s.append(g+' ');const p=document.createElement('span');p.className='pill';p.textContent=shown.length;s.append(p);
    if(nNew){const x=document.createElement('span');x.className='pill new';x.textContent=nNew+' changed';s.append(x);}
    if(nOpen){const x=document.createElement('span');x.className='pill open';x.textContent=nOpen+' open';s.append(x);}
    const act=document.createElement('span');act.className='act';const ms=document.createElement('button');ms.className='btn';ms.textContent='Mark seen';
    ms.onclick=e=>{e.preventDefault();markSeen(items);render();};if(nNew)act.append(ms);s.append(act);
    const grid=document.createElement('div');grid.className='grid';for(const im of shown)grid.append(card(im));d.append(s,grid);secs.append(d);
    const a=document.createElement('a');a.href='#'+id;a.innerHTML='<span></span><span class="n"></span>';a.firstChild.textContent=g;
    a.lastChild.textContent=(nNew?nNew+' new · ':'')+shown.length;a.onclick=e=>{e.preventDefault();d.open=true;d.scrollIntoView({behavior:'smooth'});};toc.append(a);}
}
function updateCounts(){/* counts refresh on next render; keep typing smooth */}
function openLb(name){lbIndex=visible.findIndex(i=>i.name===name);showLb();}
function showLb(){const im=visible[lbIndex];if(!im)return;$('lb').classList.add('on');$('lbImg').src='/img/'+im.file+'?v='+im.hash;
  $('lbName').textContent=im.name;$('lbPos').textContent=(lbIndex+1)+' of '+visible.length+' · '+im.group;
  const box=$('lbBox');box.textContent='';box.append(commentBox(im.name,true));markSeen([im]);}
function closeLb(){$('lb').classList.remove('on');lbIndex=-1;render();}
$('lb').onclick=e=>{if(e.target.id==='lb')closeLb();};
document.addEventListener('keydown',e=>{
  if(lbIndex>=0){if(e.target.tagName==='TEXTAREA'&&e.key!=='Escape')return;
    if(e.key==='Escape')closeLb();else if(e.key==='ArrowRight'){lbIndex=Math.min(visible.length-1,lbIndex+1);showLb();}
    else if(e.key==='ArrowLeft'){lbIndex=Math.max(0,lbIndex-1);showLb();}return;}
  if(e.key==='/'&&e.target.tagName!=='INPUT'&&e.target.tagName!=='TEXTAREA'){e.preventDefault();$('filter').focus();}});
['filter','onlyNew','onlyOpen','hideDone'].forEach(id=>$(id).addEventListener('input',render));
$('order').onclick=()=>{newestFirst=!newestFirst;store.set('newest',newestFirst);render();};
$('expand').onclick=()=>{openSecs=groups().map(x=>x.g);store.set('open',openSecs);render();};
$('collapse').onclick=()=>{openSecs=[];store.set('open',openSecs);render();};
$('seenAll').onclick=()=>{markSeen(images);render();};
load();
</script></body></html>"""


def read_comments():
    try:
        return json.loads(COMMENTS.read_text())
    except (FileNotFoundError, json.JSONDecodeError):
        return {}


class Handler(SimpleHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send_body(self, body, ctype, extra=None):
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def send_json(self, obj):
        self.send_body(json.dumps(obj).encode(), "application/json")

    def do_GET(self):
        path = urlparse(self.path).path
        if path == "/":
            self.send_body(PAGE.encode(), "text/html; charset=utf-8")
        elif path == "/api/list":
            files = sorted(p for p in OUT.glob("*.png") if p.name != "review.png")
            images = []
            for p in files:
                data = p.read_bytes()
                images.append({"name": p.stem, "file": p.name, "group": group_of(p.stem),
                               "hash": hashlib.sha1(data).hexdigest()[:12], "mtime": int(p.stat().st_mtime)})
            order = {g: i for i, (g, _) in enumerate(GROUPS)}
            images.sort(key=lambda i: (order[i["group"]], i["name"]))
            rendered = max((i["mtime"] for i in images), default=0)
            self.send_json({"images": images, "comments": read_comments(), "rendered": rendered})
        elif path.startswith("/img/"):
            p = OUT / Path(path[5:]).name
            if not p.is_file() or p.suffix != ".png":
                self.send_error(404)
                return
            self.send_body(p.read_bytes(), "image/png", {"Cache-Control": "no-cache"})
        else:
            self.send_error(404)

    def do_POST(self):
        if urlparse(self.path).path != "/api/comment":
            self.send_error(404)
            return
        req = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))) or b"{}")
        name = str(req.get("name", ""))[:80]
        if not name:
            self.send_error(400)
            return
        comments = read_comments()
        c = {"text": str(req.get("text", "")), "resolved": bool(req.get("resolved")), "updated": int(time.time())}
        if c["text"].strip() or c["resolved"]:
            comments[name] = c
        else:
            comments.pop(name, None)
        COMMENTS.write_text(json.dumps(comments, indent=2, sort_keys=True) + "\n")
        self.send_json({"comment": c})


if __name__ == "__main__":
    srv = ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    print(f"review: http://localhost:{PORT}  (comments -> {COMMENTS.relative_to(HERE.parents[1])})", file=sys.stderr)
    srv.serve_forever()
