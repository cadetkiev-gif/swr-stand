#pragma once
// Веб-сторінка керування (одна сторінка, оновлення раз на 2 с).
static const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="uk"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Стенд SWR</title>
<style>
:root{--bg:#f6f7f9;--card:#fff;--tx:#1c2430;--mut:#64707f;--bd:#dfe3e8;--ok:#1e8e4e;--warn:#b7791f;--bad:#c53030;--acc:#2b6cb0}
@media (prefers-color-scheme:dark){:root{--bg:#12161c;--card:#1b222b;--tx:#e6ebf1;--mut:#93a0b0;--bd:#2c3642;--ok:#48bb78;--warn:#ecc94b;--bad:#fc8181;--acc:#63b3ed}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--tx);font:15px/1.4 system-ui,sans-serif}
header{display:flex;gap:12px;align-items:center;flex-wrap:wrap;padding:12px 16px;border-bottom:1px solid var(--bd);background:var(--card);position:sticky;top:0}
h1{font-size:18px;margin:0;flex:1}main{padding:16px;display:grid;gap:12px;grid-template-columns:repeat(auto-fit,minmax(300px,1fr));max-width:1200px;margin:auto}
section{background:var(--card);border:1px solid var(--bd);border-radius:8px;padding:12px}
h2{font-size:13px;text-transform:uppercase;letter-spacing:.05em;color:var(--mut);margin:0 0 8px}
.badge{padding:3px 10px;border-radius:12px;font-weight:600;font-size:13px;border:1px solid var(--bd)}
.ok{color:var(--ok)}.warn{color:var(--warn)}.bad{color:var(--bad)}
table{width:100%;border-collapse:collapse}td,th{padding:3px 4px;text-align:left;font-variant-numeric:tabular-nums}th{color:var(--mut);font-weight:500}td.n{text-align:right}
label{display:block;font-size:12px;color:var(--mut);margin-top:6px}
input,textarea{width:100%;padding:6px;border:1px solid var(--bd);border-radius:6px;background:var(--bg);color:var(--tx);font:inherit}
.row{display:grid;grid-template-columns:1fr 1fr;gap:8px}.row3{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
button{padding:7px 12px;border-radius:6px;border:1px solid var(--bd);background:var(--card);color:var(--tx);cursor:pointer;font:inherit}
button.p{background:var(--acc);border-color:var(--acc);color:#fff}button.d{border-color:var(--bad);color:var(--bad)}
.btns,#scales td:last-child{display:flex;align-items:center}
#scales td:last-child{flex-wrap:wrap;gap:6px}
a{color:var(--acc)}
.btns{display:flex;gap:8px;flex-wrap:wrap;margin-top:8px}small{color:var(--mut)}#msg{position:fixed;bottom:12px;left:50%;transform:translateX(-50%);background:var(--tx);color:var(--bg);padding:8px 14px;border-radius:6px;display:none}
</style></head><body>
<header><h1>Стенд випарної касети SWR</h1><span id="state" class="badge">…</span><span id="exp"></span><small id="net"></small></header>
<main>
<section><h2>Температури, °C</h2><table id="temps"></table></section>
<section><h2>Маси та результати</h2><table id="res"></table></section>
<section><h2>Потужність та енергія</h2><table id="pw"></table></section>
<section><h2>Уставки</h2>
 <div class="row"><div><label>Гаряча плита, °C</label><input id="sp_hot"></div><div><label>Холодна плита, °C</label><input id="sp_cold"></div></div>
 <div class="row"><div><label>Подача, г/хв (за калібруванням)</label><input id="sp_feed"></div><div><label>Подача, % (ручна; порожньо = за г/хв)</label><input id="sp_feedpct"></div></div>
 <div class="btns"><button class="p" onclick="setSp()">Застосувати</button></div></section>
<section><h2>Експеримент</h2>
 <label>ID (латиниця, цифри, _ -; порожньо = авто)</label><input id="e_id">
 <label>Конфігурація касети</label><input id="e_cass" placeholder="напр.: 5 камер, гніт A, зазор 5 мм">
 <label>Склад води</label><input id="e_water" placeholder="напр.: NaCl 3 г/л">
 <label>Примітки (лише в meta-файлі)</label><textarea id="e_notes" rows="2"></textarea>
 <div class="btns"><button class="p" onclick="startExp()">Старт</button><button onclick="post('/api/stop')">Стоп (охолодження)</button><button class="d" onclick="post('/api/reset')">Скинути аварію</button></div></section>
<section><h2>Калібрування ваг</h2>
 <small>1) Порожня вага → «Тара». 2) Покласти відому масу, ввести кг → «Калібрувати».</small>
 <table id="scales"></table></section>
<section><h2>Калібрування насоса подачі</h2>
 <small>Задайте ручний duty, виміряйте масу за час, додайте точку (duty, г/хв) у зростаючому порядку.</small>
 <div id="pump"></div>
 <div class="row"><div><label>duty, %</label><input id="pd"></div><div><label>виміряно, г/хв</label><input id="pg"></div></div>
 <div class="btns"><button onclick="pumpAdd()">Додати точку</button><button class="d" onclick="post('/api/pump',{action:'clear'})">Очистити</button></div></section>
<section><h2>ПІД-регулятори</h2><small>Kp [1/°C], Ki=1/Ti [1/с], Kd=Td [с]. Змінювати обережно.</small>
 <div class="row3"><div><label>Гаряча Kp</label><input id="h_kp"></div><div><label>Ki</label><input id="h_ki"></div><div><label>Kd</label><input id="h_kd"></div></div>
 <div class="row3"><div><label>Холодна Kp</label><input id="c_kp"></div><div><label>Ki</label><input id="c_ki"></div><div><label>Kd</label><input id="c_kd"></div></div>
 <div class="btns"><button onclick="setPid()">Зберегти ПІД</button></div></section>
<section><h2>Файли на SD</h2><div id="files"></div><div class="btns"><button onclick="loadFiles()">Оновити список</button></div></section>
</main><div id="msg"></div>
<script>
const $=id=>document.getElementById(id);let inited=false;
const f=(v,d=2)=>v==null?'—':Number(v).toFixed(d);
const hms=t=>{t=Math.max(0,Math.floor(t));const p=n=>String(n).padStart(2,'0');return p(Math.floor(t/3600))+':'+p(Math.floor(t%3600/60))+':'+p(t%60)};
function toast(t){const m=$('msg');m.textContent=t;m.style.display='block';setTimeout(()=>m.style.display='none',3500)}
async function post(url,obj){const r=await fetch(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(obj||{})});const t=await r.text();toast(t||(r.ok?'ОК':'Помилка '+r.status));return r.ok}
const row=(a,b,c)=>`<tr><td>${a}</td><td class="n">${b}</td><td>${c||''}</td></tr>`;
function render(s){
 const st=$('state');st.textContent=s.state+(s.fault!='none'?': '+s.fault:'');st.className='badge '+(s.state=='fault'?'bad':s.state=='run'?'ok':s.state=='cooldown'?'warn':'');
 $('exp').textContent=s.exp.active?('● '+s.exp.id+'  ⏱ '+hms(s.exp.elapsed)):(s.exp.elapsed>0?('⏱ '+hms(s.exp.elapsed)+' (завершено)'):'');
 $('net').textContent=`Wi-Fi ${s.net.wifi?s.net.ip+' ('+s.net.rssi+' dBm)':'нема'} · час ${s.net.time?'ок':'нема'} · SD ${s.sd?'ок':'нема'} · хмара ${s.cloud.enabled?(s.cloud.code?('HTTP '+s.cloud.code):'…')+', в черзі '+s.cloud.pending+' Б':'вимкн.'}`;
 let h='<tr><th></th><th>гаряча</th><th>холодна</th></tr>';
 for(let i=0;i<5;i++)h+=`<tr><td>т.${i+1}</td><td class="n">${f(s.hot[i],1)}</td><td class="n">${f(s.cold[i],1)}</td></tr>`;
 h+=`<tr><td><b>середня</b></td><td class="n"><b>${f(s.hotMean,1)}</b></td><td class="n"><b>${f(s.coldMean,1)}</b></td></tr>`;
 h+=`<tr><td>подача / повітря</td><td class="n">${f(s.tFeed,1)}</td><td class="n">${f(s.tAir,1)}</td></tr>`;
 h+=`<tr><td>нагрів / насос охол. / вент.</td><td class="n">${f(s.heater*100,0)}%</td><td class="n">${f(s.coolPct,0)}% / ${f(s.fanPct,0)}%</td></tr>`;
 $('temps').innerHTML=h;
 $('res').innerHTML=row('Вага подачі',f(s.kg.feed,3),'кг')+row('Вага дистиляту',f(s.kg.dist,3),'кг')+row('Вага концентрату',f(s.kg.conc,3),'кг')
  +row('Використано подачі',f(s.m.feedUsed,3),'кг')+row('Дистилят',f(s.m.dist,3),'кг')+row('Концентрат',f(s.m.conc,3),'кг')
  +row('Випаровано',f(s.m.evap*100,1),'%')+row('Коеф. концентрування',f(s.m.cf,2),'×')+row('Баланс мас (залишок)',f(s.m.bal,3),'кг')
  +row('Провідність дистиляту',f(s.cond,1),'мкСм/см')+row('Доливи/зливи',s.refills,'')
  +row('Рівень / термопредохр.',(s.level?'є':'<b class=bad>немає</b>'),(s.fuse?'цілий':'<b class=bad>розімкн.</b>'));
 $('pw').innerHTML=row('Нагрів',f(s.p.heater,0),'Вт')+row('Насос подачі',f(s.p.feed,1),'Вт')+row('Насос охолодж.',f(s.p.cool,1),'Вт')+row('Вентилятор',f(s.p.fan,1),'Вт')+row('Плата',f(s.p.board,1),'Вт')
  +row('Енергія нагріву',f(s.e.heater,3),'кВт·год')+row('Енергія DC',f(s.e.dc,4),'кВт·год')+row('Енергія всього',f(s.e.tot,3),'кВт·год')+row('Питома',f(s.m.spec,3),'кВт·год/кг');
 $('scales').innerHTML=['feed','dist','conc'].map(c=>`<tr><td>${{feed:'Подача',dist:'Дистилят',conc:'Концентрат'}[c]}</td><td class="n">${f(s.kg[c],3)} кг</td><td><button onclick="post('/api/tare',{ch:'${c}'})">Тара</button> <input id="k_${c}" placeholder="кг" style="width:70px"> <button onclick="post('/api/cal',{ch:'${c}',kg:$('k_${c}').value})">Калібрувати</button></td></tr>`).join('');
 $('pump').innerHTML='<table>'+s.pump.map(p=>`<tr><td>${p[0]} %</td><td>${p[1]} г/хв</td></tr>`).join('')+'</table>';
 if(!inited){inited=true;$('sp_hot').value=s.sp.hot;$('sp_cold').value=s.sp.cold;$('sp_feed').value=s.sp.feed;$('sp_feedpct').value=s.sp.feedPct<0?'':s.sp.feedPct;
  for(const k of ['h_kp','h_ki','h_kd','c_kp','c_ki','c_kd'])$(k).value=s.pid[k];loadFiles()}
}
async function tick(){try{const r=await fetch('/api/status');render(await r.json())}catch(e){$('state').textContent='нема зв\'язку'}}
function setSp(){post('/api/setpoints',{hot:$('sp_hot').value,cold:$('sp_cold').value,feed:$('sp_feed').value||0,feedpct:$('sp_feedpct').value===''?-1:$('sp_feedpct').value})}
function startExp(){post('/api/start',{id:$('e_id').value,cassette:$('e_cass').value,water:$('e_water').value,notes:$('e_notes').value})}
function pumpAdd(){post('/api/pump',{action:'add',duty:$('pd').value,gpm:$('pg').value})}
function setPid(){const o={};for(const k of ['h_kp','h_ki','h_kd','c_kp','c_ki','c_kd'])o[k]=$(k).value;post('/api/pid',o)}
async function loadFiles(){try{const r=await fetch('/api/files');const a=await r.json();$('files').innerHTML=a.map(x=>`<div><a href="/dl?f=${encodeURIComponent(x[0])}">${x[0]}</a> <small>${(x[1]/1024).toFixed(1)} КБ</small></div>`).join('')||'<small>порожньо</small>'}catch(e){}}
tick();setInterval(tick,2000);
</script></body></html>)HTML";
