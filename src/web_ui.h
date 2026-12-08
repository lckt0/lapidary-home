// Single-page web UI served by every node. User-facing text is Turkish.
#pragma once
#include <pgmspace.h>

const char WEB_UI[] PROGMEM = R"HTML(<!doctype html>
<html lang="tr"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="theme-color" content="#000000">
<title>Lapidary Home</title>
<style>
:root{--bg:#000;--panel:#1c1c1c;--line:#333;--text:#eee;--muted:#999;--accent:#3b82f6;--ok:#22c55e;--err:#f87171}
*{box-sizing:border-box}
body{margin:0 auto;background:var(--bg);color:var(--text);font:16px system-ui,sans-serif;padding:16px;max-width:560px}
header{display:flex;justify-content:space-between;align-items:baseline;margin-bottom:12px}
h1{font-size:20px;margin:0}
#conn{color:var(--muted);font-size:12px}
.card{background:var(--panel);border-radius:10px;padding:14px;margin-bottom:12px}
.card.off{opacity:.55}
.top{display:flex;justify-content:space-between;align-items:center;gap:8px}
.name{font-weight:600;font-size:17px}
.dot{display:inline-block;width:8px;height:8px;border-radius:50%;background:var(--muted);margin-right:6px}
.on .dot{background:var(--ok)}
.status{font-size:26px;font-weight:600;margin:8px 0 4px}
.info,.help{color:var(--muted);font-size:12px}
.msg{color:var(--err);font-size:13px;min-height:1em;margin-top:6px}
.row{display:flex;gap:8px;flex-wrap:wrap;margin-top:8px}
button{flex:1;min-width:64px;padding:12px 8px;border:1px solid var(--line);border-radius:8px;background:#000;color:var(--text);font-size:15px}
button:active{background:var(--accent)}
button:disabled{opacity:.4}
input[type=range]{width:100%;margin-top:6px}
input[type=number],input[type=text],input[type=password]{width:100%;padding:9px;background:#000;color:var(--text);border:1px solid var(--line);border-radius:6px;font-size:15px}
label{display:block;font-size:13px;color:var(--muted);margin:10px 0 4px}
label.chk{display:flex;gap:8px;align-items:center}
details{margin-top:10px;border-top:1px solid var(--line);padding-top:8px}
summary{color:var(--muted);font-size:14px;cursor:pointer;padding:4px 0}
h3{font-size:13px;color:var(--muted);margin:14px 0 4px;font-weight:600}
pre{white-space:pre-wrap;font-size:12px;color:var(--muted);margin:6px 0 0}
</style></head><body>
<header><h1>Lapidary Home</h1><span id="conn"></span></header>
<div id="devices"></div>

<div class="card">
  <details><summary>Mesh ağı (tüm düğümler)</summary>
    <div class="help">Bütün düğümler aynı ağ adı, şifre ve kanalı kullanmalı. Değişiklik o an çevrimiçi olan tüm düğümlere gönderilir ve hepsi yeniden başlar. Kapalı olan düğümler yeni ad/şifreyi alamaz; onları sonra tek tek ayarlamanız gerekir.</div>
    <label>Ağ adı</label><input id="meshSsid" type="text" maxlength="32">
    <label>Şifre (8–63 karakter, boş bırakılırsa değişmez)</label><input id="meshPass" type="password" maxlength="63">
    <label>Kanal (1–13; köprü varsa modemin kanalına kendiliğinden geçer)</label><input id="meshCh" type="number" min="1" max="13">
    <div class="row"><button id="meshSave">Tüm düğümlere uygula</button></div>
    <div class="msg" id="meshMsg"></div>
  </details>
  <details><summary>Yazılım güncelleme (bu düğüm)</summary>
    <div class="help">PlatformIO'nun ürettiği <code>firmware.bin</code> dosyasını seçin. Yükleme sırasında motor durur, ardından düğüm yeniden başlar.</div>
    <div class="row"><input id="fw" type="file" accept=".bin"></div>
    <div class="row"><button id="fwSend">Yükle</button></div>
    <div class="msg" id="fwMsg"></div>
  </details>
</div>

<template id="tCurtain">
<div class="card">
  <div class="top"><span class="name"><span class="dot"></span><span data-f="name"></span></span><span class="info" data-f="where"></span></div>
  <div class="status" data-f="status">–</div>
  <input data-f="slider" type="range" min="0" max="100" step="1">
  <div class="row">
    <button data-c="close">Kapat</button>
    <button data-c="stop">Dur</button>
    <button data-c="open">Aç</button>
  </div>
  <div class="msg" data-f="msg"></div>
  <details><summary>Kalibrasyon ve ayarlar</summary>
    <h3>Kalibrasyon</h3>
    <div class="row">
      <button data-jog="-2048">◀◀</button><button data-jog="-256">◀</button>
      <button data-c="stop">Dur</button>
      <button data-jog="256">▶</button><button data-jog="2048">▶▶</button>
    </div>
    <div class="row">
      <button data-c="set_closed">Burası kapalı</button>
      <button data-c="set_open">Burası açık</button>
    </div>
    <div class="help" style="margin-top:8px">
      1) Perdeyi oklarla tam kapalı konuma getirip "Burası kapalı"ya basın.
      2) ▶ yönünde tam açık konuma götürüp "Burası açık"a basın.
      ▶ perdeyi kapatıyorsa aşağıdan yönü ters çevirip baştan başlayın.
    </div>
    <h3>Motor</h3>
    <label>Hız (yarım adım/sn, 100–1200)</label><input data-f="speed" type="number" min="100" max="1200">
    <label>İvme (yarım adım/sn², 100–3000)</label><input data-f="accel" type="number" min="100" max="3000">
    <label class="chk"><input data-f="invert" type="checkbox"> Yönü ters çevir (kalibrasyon sıfırlanır)</label>
    <div class="row"><button data-a="settings">Motor ayarlarını kaydet</button></div>
    <h3>Ad</h3>
    <input data-f="newName" type="text" maxlength="32" placeholder="ör. Salon perdesi">
    <div class="row"><button data-a="rename">Adı kaydet</button></div>
    <h3>Ev Wi-Fi ve internet</h3>
    <div class="help">Bu düğüm ev modemine bağlanır ve origin sunucusu üzerinden tüm cihazları internete açar; evdeki telefonlar da bu düğümün adresinden ulaşır. Evde yalnızca bir köprü yeterli. Düğüm yeniden başlar; mesh modemin kanalına taşınır. Şifreyi her kayıtta yeniden girin.</div>
    <label>Modem ağ adı (boş = köprü kapalı)</label><input data-f="bSsid" type="text" maxlength="32">
    <label>Modem şifresi</label><input data-f="bPass" type="password" maxlength="64">
    <label>Origin (boş = internet yok, yalnız ev ağı)</label><input data-f="bOrigin" type="text" maxlength="95" placeholder="https://home.lapidary.me">
    <div class="row"><button data-a="bridge">Köprüyü kaydet</button><button data-a="restart">Yeniden başlat</button></div>
    <div class="help" data-f="pair" style="word-break:break-all"></div>
    <pre data-f="node"></pre>
  </details>
</div>
</template>

<template id="tGeneric">
<div class="card">
  <div class="top"><span class="name"><span class="dot"></span><span data-f="name"></span></span><span class="info" data-f="where"></span></div>
  <pre data-f="node"></pre>
  <div class="msg" data-f="msg"></div>
</div>
</template>

<script>
const $=id=>document.getElementById(id);
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
const ERR={not_calibrated:'Önce kalibrasyon yapın.',busy:'Motor hareket ediyor; önce durdurun.',bad_args:'Geçersiz değer.',unknown_cmd:'Cihaz bu komutu tanımıyor.',open_not_positive:'Açık uç, kapalı ucun ▶ tarafında olmalı; yönü ters çevirin.',timeout:'Cihaz yanıt vermedi.',update_failed:'Güncelleme başarısız.',not_found:'Bulunamadı.'};
const TYPES={curtain:'Perde'};
const DEFAULT_ORIGIN='https://home.lapidary.me';
const CLOUD={off:'kapalı',wifi:'modem bekleniyor',connecting:'bağlanıyor',online:'bağlı',rejected:'origin reddetti (ev henüz uygulamaya eklenmedi ya da anahtar yanlış)'};
let localCloud=null;
const hex=n=>Array.from(crypto.getRandomValues(new Uint8Array(n)),b=>b.toString(16).padStart(2,'0')).join('');
function showPair(t,code){
  t.f('pair').textContent=code?'Eşleştirme kodu (Lapidary Home uygulaması → Ev ekle → Kod ile; bu kodu bilen evi yönetir): '+code:'';
}
const cards={};
let selfId=0, meshLoaded=false;

async function send(id,cmd,args,card){
  const out=card?card.querySelector('[data-f=msg]'):$('meshMsg');
  out.textContent='';
  try{
    const r=await fetch('/api/cmd',{method:'POST',body:new URLSearchParams({id,cmd,...(args||{})})});
    const j=await r.json();
    if(!j.ok){out.textContent=ERR[j.error]||j.error;return false}
    if(j.pending){
      for(let i=0;i<36;i++){
        await sleep(300);
        const q=await (await fetch('/api/result?seq='+j.seq)).json();
        if(q.done){if(!q.ok){out.textContent=ERR[q.error]||q.error;return false}break}
      }
    }
    refresh();
    return true;
  }catch(e){out.textContent='Bağlantı hatası.';return false}
}

function nodeText(d){
  const n=d.node||{};
  const l=['Düğüm '+d.id+' · yazılım '+(d.fw||'?')];
  if(n.ap)l.push('Mesh adresi: http://'+n.ap+'/');
  if(n.host)l.push('mDNS: http://'+n.host+'.local/');
  if(n.bridge)l.push('Köprü: '+n.bridgeSsid+(n.bridgeUp?' · bağlı · '+n.sta:' · bağlanamadı'));
  if(n.origin)l.push('İnternet: '+n.origin+' · '+(CLOUD[n.cloud]||n.cloud));
  l.push('Kanal '+n.channel+' · komşu '+n.peers+' · boş bellek '+n.heap+' B · açık '+Math.round((n.uptime||0)/60)+' dk');
  if(d.type!=='curtain')l.push('Durum: '+JSON.stringify(d.state));
  return l.join('\n');
}

function makeCard(d){
  const t=$(d.type==='curtain'?'tCurtain':'tGeneric').content.firstElementChild.cloneNode(true);
  const f=k=>t.querySelector('[data-f='+k+']');
  t.f=f; t.loaded=false; t.dragging=false;
  t.querySelectorAll('[data-c]').forEach(b=>b.onclick=()=>send(t.devId,b.dataset.c,null,t));
  t.querySelectorAll('[data-jog]').forEach(b=>b.onclick=()=>send(t.devId,'jog',{steps:b.dataset.jog},t));
  const act=(a,fn)=>{const b=t.querySelector('[data-a='+a+']');if(b)b.onclick=fn};
  act('settings',()=>{
    if(f('invert').checked!==t.invert&&!confirm('Yön değişince kalibrasyon sıfırlanır. Devam edilsin mi?'))return;
    send(t.devId,'settings',{speed:f('speed').value,accel:f('accel').value,invert:f('invert').checked?1:0},t).then(ok=>{if(ok)t.loaded=false});
  });
  act('rename',()=>send(t.devId,'rename',{name:f('newName').value.trim()},t).then(ok=>{if(ok)t.loaded=false}));
  act('bridge',()=>{
    const ssid=f('bSsid').value.trim(), origin=f('bOrigin').value.trim().replace(/\/+$/,'');
    const n=t.node||{}, args={ssid,password:f('bPass').value};
    let code='';
    if(ssid&&origin){
      if(!/^https?:\/\/[^\/?#@\s]+$/.test(origin)){t.f('msg').textContent='Origin "https://alan.adı" biçiminde olmalı.';return}
      if(origin!==n.origin||!n.home){
        const c=t.devId===selfId&&localCloud&&localCloud.key?localCloud:null;
        const home=c?c.home:hex(8), key=c?c.key:hex(32);
        Object.assign(args,{origin,home,key});
        code='lhome:1:'+home+':'+key+':'+origin;
      }
    }else if(n.origin){args.origin=''}
    if(!confirm(ssid?'Düğüm "'+ssid+'" ağına köprü olarak yeniden başlasın mı?':'Köprü kapatılıp düğüm yeniden başlasın mı?'))return;
    send(t.devId,'bridge',args,t).then(ok=>{if(ok&&code)showPair(t,code)});
  });
  act('restart',()=>{if(confirm('Düğüm yeniden başlasın mı?'))send(t.devId,'restart',null,t)});
  const s=f('slider');
  if(s){
    s.addEventListener('input',()=>t.dragging=true);
    s.addEventListener('change',()=>{t.dragging=false;send(t.devId,'move',{percent:s.value},t)});
  }
  return t;
}

function update(t,d){
  const f=t.f, s=d.state||{};
  t.devId=d.id;
  t.node=d.node||{};
  t.classList.toggle('on',d.online);
  t.classList.toggle('off',!d.online);
  f('name').textContent=d.name||(TYPES[d.type]||d.type);
  f('where').textContent=d.local?'bu düğüm':(d.online?(TYPES[d.type]||d.type):'çevrimdışı');
  f('node').textContent=nodeText(d);
  if(d.type!=='curtain')return;
  let st=s.calibrated?('%'+s.percent+' açık'):'Kalibre edilmedi';
  if(s.moving)st+=' · hareket ediyor';
  f('status').textContent=d.online?st:'Çevrimdışı';
  if(!t.dragging&&s.calibrated)f('slider').value=s.percent;
  f('slider').disabled=!s.calibrated||!d.online;
  t.querySelectorAll('button').forEach(b=>b.disabled=!d.online);
  t.invert=!!s.invert;
  if(!t.loaded){
    f('speed').value=s.speed;f('accel').value=s.accel;f('invert').checked=!!s.invert;
    f('newName').value=d.name||'';
    f('bSsid').value=(d.node&&d.node.bridgeSsid)||'';
    f('bOrigin').value=(d.node&&d.node.origin)||DEFAULT_ORIGIN;
    if(d.local&&localCloud&&localCloud.key&&localCloud.origin)showPair(t,'lhome:1:'+localCloud.home+':'+localCloud.key+':'+localCloud.origin);
    t.loaded=true;
  }
}

async function refresh(){
  try{
    const j=await (await fetch('/api/devices')).json();
    selfId=j.self;
    const list=j.devices.sort((a,b)=>(b.local-a.local)||String(a.name).localeCompare(String(b.name),'tr'));
    const box=$('devices'), seen={};
    list.forEach(d=>{
      seen[d.id]=1;
      let c=cards[d.id];
      if(!c){c=cards[d.id]=makeCard(d)}
      box.appendChild(c);
      update(c,d);
    });
    Object.keys(cards).forEach(id=>{if(!seen[id]){cards[id].remove();delete cards[id]}});
    const me=list.find(d=>d.local);
    if(me&&!meshLoaded){$('meshSsid').value=me.node.meshSsid;$('meshCh').value=me.node.meshChannel;meshLoaded=true}
    $('conn').textContent=list.filter(d=>d.online).length+' cihaz çevrimiçi';
  }catch(e){$('conn').textContent='Bağlantı yok'}
}

$('meshSave').onclick=()=>{
  const args={ssid:$('meshSsid').value.trim(),channel:$('meshCh').value};
  if($('meshPass').value)args.password=$('meshPass').value;
  if(!confirm('Mesh ayarları tüm düğümlere gönderilsin ve hepsi yeniden başlasın mı? Telefonunuzu yeni ağa yeniden bağlamanız gerekebilir.'))return;
  send(0,'mesh',args,null).then(ok=>{if(ok)$('meshMsg').textContent='Gönderildi; düğümler yeniden başlıyor.'});
};

$('fwSend').onclick=async()=>{
  const file=$('fw').files[0];
  if(!file){$('fwMsg').textContent='Önce dosya seçin.';return}
  const fd=new FormData();fd.append('firmware',file,file.name);
  $('fwMsg').textContent='Yükleniyor…';
  try{
    const r=await fetch('/api/update',{method:'POST',body:fd});
    const j=await r.json();
    $('fwMsg').textContent=j.ok?'Tamam; düğüm yeniden başlıyor.':(ERR[j.error]||j.error);
  }catch(e){$('fwMsg').textContent='Bağlantı hatası.'}
};

async function loop(){
  if(!localCloud){try{localCloud=await (await fetch('/api/cloud')).json()}catch(e){}}
  await refresh();setTimeout(loop,1000)
}
loop();
</script>
</body></html>)HTML";
