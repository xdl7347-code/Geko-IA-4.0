#pragma once

static const char kGekoPage[] = R"HTML(<!doctype html>
<html lang="es"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Geko IA</title>
<style>
body{margin:0;background:#0d0f12;color:#eef;font:15px system-ui,sans-serif;padding:16px;max-width:560px;margin:auto}
h1{color:#a6ff3d;margin:4px 0}h2{font-size:15px;color:#a6ff3d;margin:0 0 8px}
section{background:#16191e;border:1px solid #2a2f37;border-radius:12px;padding:14px;margin:12px 0}
input,select,button{font:inherit;background:#0d0f12;color:#eef;border:1px solid #333a44;border-radius:8px;padding:8px;margin:3px 0}
button{background:#a6ff3d;color:#111;border:0;font-weight:600;cursor:pointer}
#clock{font-size:46px;font-weight:700}#chat{max-height:260px;overflow:auto}
.u,.a{padding:7px 10px;border-radius:10px;margin:5px 0}.u{background:#24313f;margin-left:40px}.a{background:#1f2b17;margin-right:40px}
li{margin:6px 0}small{color:#99a}label{display:inline-block;margin-right:6px}
</style></head><body>
<h1>Geko IA</h1><div id="msg"><small>Escribe el PIN que aparece en la pantalla de Geko</small></div>
<div id="login"><input id="pin" inputmode="numeric" maxlength="6" placeholder="PIN"><button onclick="login()">Entrar</button></div>
<div id="app" hidden>
<section><div id="clock">--:--</div><div id="date"></div>
País: <select id="country" onchange="cmd({cmd:'country',code:this.value})"></select></section>
<section><h2>Conversación</h2><div id="chat"></div></section>
<section><h2>Volumen y brillo</h2>
Volumen <input type="range" id="volume" min="0" max="100" step="5" onchange="cmd({cmd:'volume',value:+this.value})"><br>
Brillo <input type="range" id="brightness" min="5" max="100" step="5" onchange="cmd({cmd:'brightness',value:+this.value})"></section>
<section><h2>Nueva alarma</h2><input type="time" id="atime"> <input id="atext" maxlength="60" placeholder="Nombre"><br>
<select id="adays"><option value="127">Todos los días</option><option value="62">Lunes a viernes</option><option value="65">Fin de semana</option><option value="0">Una sola vez</option></select>
<button onclick="alarm()">Guardar</button></section>
<section><h2>Nuevo recordatorio</h2><input type="datetime-local" id="rwhen"> <input id="rtext" maxlength="60" placeholder="¿Qué te recuerdo?"><button onclick="cmd({cmd:'add_reminder',when:v('rwhen'),text:v('rtext')})">Guardar</button></section>
<section><h2>Mis avisos</h2><ul id="items"></ul><button onclick="cmd({cmd:'stop'})">Apagar alarma</button></section>
<section><h2>Bienestar y opciones</h2>
<button onclick="cmd({cmd:'pomodoro',on:true})">Iniciar pomodoro</button> <button onclick="cmd({cmd:'pomodoro',on:false})">Parar</button><br>
Agua: <select id="water" onchange="cmd({cmd:'water',minutes:+this.value})"><option value="0">Apagado</option><option value="30">Cada 30 min</option><option value="60">Cada hora</option><option value="120">Cada 2 horas</option></select><br>
<label><input type="checkbox" id="only_wake" onchange="cmd({cmd:'options',only_wake:this.checked})"> Pedir «Geko» antes de cada orden</label><br>
<label><input type="checkbox" id="night" onchange="cmd({cmd:'options',night:this.checked})"> Bajar brillo de noche</label></section>
<section><h2>Mensaje a la pantalla</h2><input id="say" maxlength="100"><button onclick="cmd({cmd:'say',text:v('say')})">Enviar</button></section>
</div>
<script>
const $=id=>document.getElementById(id),v=id=>$(id).value;let pin='',timer;
try{pin=localStorage.getItem('gekoPin')||''}catch(e){}
function el(tag,text,cls){const e=document.createElement(tag);e.textContent=text;if(cls)e.className=cls;return e}
async function load(){const r=await fetch('/api/state',{headers:{'X-Pin':pin}});
 if(!r.ok){clearInterval(timer);timer=0;$('app').hidden=true;$('login').hidden=false;if(pin)$('msg').textContent='PIN incorrecto';return}
 const s=await r.json();$('app').hidden=false;$('login').hidden=true;
 if(!timer){timer=setInterval(()=>load().catch(()=>{}),3000);try{localStorage.setItem('gekoPin',pin)}catch(e){}}
 $('clock').textContent=s.time.slice(0,5);$('date').textContent=s.date;
 if(!$('country').length)s.countries.forEach(c=>$('country').add(new Option(c.name,c.code)));
 for(const k of['country','volume','brightness','water'])if(document.activeElement!==$(k))$(k).value=s[k];
 $('only_wake').checked=s.only_wake;$('night').checked=s.night;
 $('chat').replaceChildren(...s.chat.map(m=>el('div',m.text,m.role==='user'?'u':'a')));
 $('items').replaceChildren(...s.items.map(i=>{const t=i.type?new Date(i.at*1000).toLocaleString('es',{hour12:false}):String(i.hour).padStart(2,'0')+':'+String(i.minute).padStart(2,'0');
  const li=el('li',(i.type?'Recordatorio ':'Alarma ')+t+' · '+i.text+(i.enabled?'':' (hecha)')+' '),b=el('button','Borrar');b.onclick=()=>cmd({cmd:'delete',id:i.id});li.append(b);return li}))}
async function cmd(c){const r=await fetch('/api/cmd',{method:'POST',headers:{'X-Pin':pin},body:JSON.stringify(c)});
 try{$('msg').textContent=(await r.json()).message}catch(e){$('msg').textContent='Error'}load()}
function alarm(){const t=v('atime');if(!t){$('msg').textContent='Elige la hora';return}
 const[h,m]=t.split(':').map(Number);cmd({cmd:'add_alarm',hour:h,minute:m,days:+v('adays'),text:v('atext')})}
function login(){pin=v('pin').trim();load()}
if(pin)load();
</script></body></html>)HTML";
