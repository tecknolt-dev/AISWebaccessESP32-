// web_page.h -- single self-contained page (no external resources: works on the AP with no internet).
#pragma once

static const char INDEX_HTML[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>SLR350Ni AIS</title>
<style>
:root{--bg:#f6f7f9;--fg:#1b1f24;--mut:#5b6670;--card:#fff;--line:#d8dde3;--acc:#0b6bcb;
--a:#0b6bcb;--b:#c2410c;--s:#15803d;--n:#7c3aed;--u:#6b7280}
@media (prefers-color-scheme:dark){:root{--bg:#12161b;--fg:#e6e9ed;--mut:#9aa5b1;--card:#1a2027;--line:#2c353f;--acc:#5aa9ff;
--a:#5aa9ff;--b:#fb923c;--s:#4ade80;--n:#c4a1ff;--u:#9ca3af}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--fg);font:15px/1.4 system-ui,sans-serif}
main{max-width:1000px;margin:0 auto;padding:12px 16px 32px}
h1{font-size:1.2rem;margin:4px 0 10px}
.chips{display:flex;flex-wrap:wrap;gap:8px;margin-bottom:12px}
.chip{background:var(--card);border:1px solid var(--line);border-radius:8px;padding:6px 10px}
.chip b{display:block;font-size:1.05rem}.chip span{color:var(--mut);font-size:.78rem}
.card{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:10px;margin-bottom:12px}
canvas{width:100%;height:280px;display:block}
.legend{display:flex;gap:14px;flex-wrap:wrap;color:var(--mut);font-size:.8rem;margin-top:6px}
.legend i{display:inline-block;width:10px;height:10px;border-radius:50%;margin-right:4px}
.wrap{overflow-x:auto}table{border-collapse:collapse;width:100%;font-variant-numeric:tabular-nums}
th,td{text-align:left;padding:5px 8px;border-bottom:1px solid var(--line);white-space:nowrap}
th{cursor:pointer;color:var(--mut);font-weight:600;font-size:.8rem;user-select:none}
th.on{color:var(--acc)}td.n{text-align:right}
#err{background:#b42318;color:#fff;border-radius:8px;padding:6px 10px;margin-bottom:10px}
small{color:var(--mut)}a{color:var(--acc)}
@media (max-width:600px){
 th:nth-child(5),td:nth-child(5),th:nth-child(6),td:nth-child(6),th:nth-child(8),td:nth-child(8){display:none}
 td:nth-child(3){white-space:normal;min-width:6em}
 th,td{padding:5px 4px;font-size:13px}}
</style></head><body><main>
<h1>SLR350Ni AIS receiver <small id="clock"></small></h1>
<div id="err" hidden>No response from the ESP32 &mdash; retrying&hellip;</div>
<div class="chips" id="chips"></div>
<div class="card"><canvas id="plot"></canvas>
<div class="legend"><span><i style="background:var(--a)"></i>Class A</span><span><i style="background:var(--b)"></i>Class B</span>
<span><i style="background:var(--s)"></i>Base station</span><span><i style="background:var(--n)"></i>Aid to navigation</span>
<span id="scale"></span></div></div>
<div class="card wrap"><table><thead><tr id="head"></tr></thead><tbody id="rows"></tbody></table></div>
<small>Raw feed: <a href="/nmea">/nmea</a> &middot; JSON: <a href="/api/stations">/api/stations</a> &middot; NMEA TCP port <span id="tcp"></span></small>
</main>
<script>
const $=s=>document.querySelector(s);
const esc=s=>String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));
const COLS=[['mmsi','MMSI'],['cls','Class'],['name','Name'],['km','Range km'],['sog','SOG kn'],['dest','Destination'],['age','Age'],['n','Msgs']];
const CLSN={A:'A',B:'B',S:'Base',N:'AtoN','?':'?'};
let data=null,sortKey='age',dir=1;
function age(s){return s<90?s+' s':s<5400?Math.round(s/60)+' min':(s/3600).toFixed(1)+' h'}
function chip(v,l){return '<div class="chip"><b>'+esc(v)+'</b><span>'+esc(l)+'</span></div>'}
function render(){
  const d=data,st=d.stats;
  $('#clock').textContent=d.time?d.time.replace('T',' ').replace(/\.\d+Z/,' UTC'):'(no time yet)';
  $('#tcp').textContent=st.tcp_port;
  let c='';
  c+=chip(st.stations,'stations in table');
  c+=chip(st.serial_age<0?'none':(st.serial_age<30?'OK':st.serial_age+' s silent'),'AIS serial link');
  c+=chip(st.sentences+' / '+st.bad_cs,'sentences ok / bad checksum');
  c+=chip(st.far_km>0?st.far_km.toFixed(1)+' km':'-','farthest since boot'+(st.far_name?(' ('+st.far_name+')'):''));
  c+=chip(st.n_far,'stations beyond '+st.far_thresh+' km now');
  c+=chip(st.ref_link==null?'n/a':st.ref_link.toFixed(0)+' %','reference beacon link, 60 min');
  c+=chip(st.tcp_clients,'TCP clients');
  c+=chip(st.sd,'SD log');
  c+=chip(st.wifi,'network');
  $('#chips').innerHTML=c;
  $('#head').innerHTML=COLS.map(([k,l])=>'<th data-k="'+k+'" class="'+(k==sortKey?'on':'')+'">'+l+(k==sortKey?(dir>0?' ▲':' ▼'):'')+'</th>').join('');
  const rows=d.stations.slice().sort((a,b)=>{
    let x=a[sortKey],y=b[sortKey];
    if(x==null)x=sortKey=='km'?-1:'';if(y==null)y=sortKey=='km'?-1:'';
    return (x<y?-1:x>y?1:0)*dir});
  $('#rows').innerHTML=rows.map(s=>'<tr><td>'+s.mmsi+'</td><td>'+CLSN[s.cls]+'</td><td>'+esc(s.name||'')+'</td><td class="n">'+
    (s.km==null?'':s.km.toFixed(1))+'</td><td class="n">'+(s.sog==null?'':s.sog.toFixed(1))+'</td><td>'+esc(s.dest||'')+
    '</td><td class="n">'+age(s.age)+'</td><td class="n">'+s.n+'</td></tr>').join('');
  plot();
}
function plot(){
  const cv=$('#plot'),dpr=window.devicePixelRatio||1,w=cv.clientWidth,h=cv.clientHeight;
  cv.width=w*dpr;cv.height=h*dpr;const g=cv.getContext('2d');g.setTransform(dpr,0,0,dpr,0,0);
  const css=getComputedStyle(document.documentElement),col=n=>css.getPropertyValue(n).trim();
  const pts=data.stations.filter(s=>s.km!=null);
  const maxr=Math.max(5,...pts.map(s=>s.km));
  const R=[5,10,20,50,100,200,500,1000,2000,5000,10000,20000].find(x=>x>=maxr)||maxr;
  const cx=w/2,cy=h/2,rad=Math.min(w,h)/2-14,k=rad/R;
  g.strokeStyle=col('--line');g.fillStyle=col('--mut');g.font='11px system-ui';g.lineWidth=1;
  [R/2,R].forEach(r=>{g.beginPath();g.arc(cx,cy,r*k,0,6.2832);g.stroke();g.fillText(r+' km',cx+4,cy-r*k+11)});
  g.beginPath();g.moveTo(cx-rad,cy);g.lineTo(cx+rad,cy);g.moveTo(cx,cy-rad);g.lineTo(cx,cy+rad);g.stroke();
  g.fillText('N',cx+4,cy-rad-2);
  const hl=data.home.lat,ho=data.home.lon,cl=Math.cos(hl*Math.PI/180);
  g.fillStyle=col('--fg');g.fillRect(cx-3,cy-3,6,6);
  const cc={A:'--a',B:'--b',S:'--s',N:'--n'};
  pts.forEach(s=>{
    const dx=(s.lon-ho)*cl,dy=s.lat-hl,a=Math.atan2(dx,dy),r=s.km*k;
    g.fillStyle=col(cc[s.cls]||'--u');g.beginPath();g.arc(cx+Math.sin(a)*r,cy-Math.cos(a)*r,3.5,0,6.2832);g.fill()});
  $('#scale').textContent='outer ring '+R+' km (bearing approximate, range exact)';
}
$('#head').addEventListener('click',e=>{const k=e.target.dataset.k;if(!k)return;
  if(k==sortKey)dir=-dir;else{sortKey=k;dir=(k=='km'||k=='n'||k=='sog')?-1:1}render()});
async function poll(){
  try{const r=await fetch('/api/stations',{cache:'no-store'});data=await r.json();$('#err').hidden=true;render()}
  catch(e){$('#err').hidden=false}
}
window.addEventListener('resize',()=>{if(data)plot()});
poll();setInterval(poll,3000);
</script></body></html>)HTML";
