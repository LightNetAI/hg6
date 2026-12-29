/* Web UI for the HG6 clock, split into small pages.
 *
 * Every page is deliberately kept under ~2 KB: on this unit's link a response
 * larger than one socket buffer comes back as HTTP 200 with an empty body, so a
 * single 5 KB settings page was unreliable. / (/disp /net /led /mqttcfg are each
 * a separate small document.
 *
 * Placeholders are filled in by handleCompact(), handleDispPage(),
 * handleNetPage() and handleLedPage() in hg6_customer.ino.
 */
static const char COMPACT_UI[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>HG6 clock</title>
<link rel="icon" href="data:,"><style>
body{font-family:system-ui,Arial;background:#111;color:#eee;max-width:520px;margin:14px auto;padding:0 14px}
a{display:block;padding:14px;margin:10px 0;background:#222;border:1px solid #444;border-radius:8px;color:#8df;text-decoration:none;font-size:17px}
.m{color:#9c9;font-size:14px}
</style></head><body>
<h2>HG6 clock</h2><p class="m" id="s">%IP%</p>
<a href="/disp">Display &amp; animation</a>
<a href="/net">Network &amp; NTP</a>
<a href="/led">LED strip</a>
<a href="/mqttcfg">MQTT</a>
<script>fetch('/status').then(function(r){return r.json()}).then(function(j){
document.getElementById('s').textContent=(j.ip&&j.ip.length?j.ip:j.apip)+' | '+j.temp+'C '+j.hum+'% | '+(j.ntp||'');
}).catch(function(){});</script>
</body></html>)HTML";

static const char DISP_UI[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Display</title>
<link rel="icon" href="data:,"><style>
body{font-family:system-ui,Arial;background:#111;color:#eee;max-width:520px;margin:14px auto;padding:0 14px}
label{display:block;margin-top:10px;font-size:14px;color:#bbb}
select,input{width:100%;box-sizing:border-box;padding:7px;margin-top:3px;background:#222;color:#eee;border:1px solid #444;border-radius:5px}
button{margin:12px 6px 0 0;padding:9px 14px;background:#0a7;color:#fff;border:0;border-radius:5px;font-size:15px}
button.alt{background:#345}.m{color:#9c9;font-size:13px}
</style></head><body>
<h2>Display &amp; animation</h2><p class="m" id="msg"> </p>
<label>Content</label><select onchange="go('/display?getstate='+this.value)">%MODEOPTS%</select>
<label>Theme</label><select onchange="go('/themeselect?getstate='+this.value)">%THEMEOPTS%</select>
<label>Temperature unit</label><select onchange="go('/Celsius?getstate='+(this.value=='C'?1:0))">%UNITOPTS%</select>
<label>Screen brightness (%BRIGHT%)</label><input type="range" min="8" max="247" value="%BRIGHT%" onchange="go('/updateLEDBrightness?ledBrightness='+this.value)">
<label>Animation</label><select onchange="go('/giflist?getstate='+this.value)">%GIFOPTS%</select>
<label>Pass time across the six panels</label><select onchange="go('/gifpass?getstate='+this.value)">%PASSOPTS%</select>
<p><button class="alt" onclick="go('/redisplay')">Repaint</button><button class="alt" onclick="go('/reinit')">Re-init</button><button class="alt" onclick="go('/restart')">Restart</button></p>
<p><a style="color:#8df" href="/">back</a></p>
<script>function go(u){var m=document.getElementById('msg');m.textContent='...';
fetch(u).then(function(r){return r.text()}).then(function(t){m.textContent=u.split('?')[0]+': '+t;})
.catch(function(){m.textContent='failed';});}</script>
</body></html>)HTML";

static const char NET_UI[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Network</title>
<link rel="icon" href="data:,"><style>
body{font-family:system-ui,Arial;background:#111;color:#eee;max-width:520px;margin:14px auto;padding:0 14px}
label{display:block;margin-top:10px;font-size:14px;color:#bbb}
input{width:100%;box-sizing:border-box;padding:7px;margin-top:3px;background:#222;color:#eee;border:1px solid #444;border-radius:5px}
button{margin-top:12px;padding:9px 14px;background:#0a7;color:#fff;border:0;border-radius:5px;font-size:15px}
.m{color:#9c9;font-size:13px}
</style></head><body>
<h2>Network &amp; NTP</h2><p class="m" id="msg"> </p>
<label>Wi-Fi SSID</label><input id="ssid" value="%SSID%">
<label>Wi-Fi password</label><input id="pass" type="password" placeholder="blank = keep saved one">
<label>NTP server</label><input id="ntp" value="%NTP%">
<button onclick="save()">Save</button>
<p><a style="color:#8df" href="/">back</a></p>
<script>function save(){var m=document.getElementById('msg');m.textContent='saving...';
var s=document.getElementById('ssid').value.trim(),p=document.getElementById('pass').value;
var n=document.getElementById('ntp').value.trim();
fetch('/ntp?server='+encodeURIComponent(n)).then(function(){
var q='/wifi?ssid='+encodeURIComponent(s);if(p)q+='&pass='+encodeURIComponent(p);
document.getElementById('pass').value='';return fetch(q);})
.then(function(){m.textContent='saved';}).catch(function(){m.textContent='save failed';});}</script>
</body></html>)HTML";

/* LED strip page */
static const char LED_UI[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>LED strip</title>
<link rel="icon" href="data:,"><style>
body{font-family:system-ui,Arial;background:#111;color:#eee;max-width:520px;margin:14px auto;padding:0 14px}
label{display:block;margin-top:10px;font-size:14px;color:#bbb}
select,input{width:100%;box-sizing:border-box;padding:7px;margin-top:3px;background:#222;color:#eee;border:1px solid #444;border-radius:5px}
input[type=color]{height:44px;padding:2px}.m{color:#9c9;font-size:13px}
#rain{height:46px;margin-top:8px;border-radius:6px;cursor:crosshair;
background:linear-gradient(to right,#ff0000 0%,#ffff00 17%,#00ff00 33%,#00ffff 50%,#0000ff 67%,#ff00ff 83%,#ff0000 100%)}
</style></head><body>
<h2>LED strip</h2><p class="m" id="msg">6x WS2812</p>
<label>Effect</label><select onchange="go('/Ws2812Mode?getstate='+this.value)">%LEDOPTS%</select>
<label>Colour (now #%LEDCOLOUR%) - tap the rainbow</label>
<div id="rain" onclick="pick(event)"></div>
<input type="color" value="#%LEDCOLOUR%" onchange="col(this.value)">
<label>LED brightness (%LEDBRIGHT%)</label><input type="range" min="0" max="255" value="%LEDBRIGHT%" onchange="go('/Ws2812?ledBrightness='+this.value)">
<label>Breath / rainbow speed (%LEDSPEED% ms)</label><input type="range" min="200" max="5000" step="100" value="%LEDSPEED%" onchange="go('/Ws2812Speed?speed='+this.value)">
<p><a style="color:#8df" href="/">back</a></p>
<script>
function go(u){var m=document.getElementById('msg');m.textContent='...';
fetch(u).then(function(r){return r.text()}).then(function(t){m.textContent=u.split('?')[0]+': '+t;})
.catch(function(){m.textContent='failed';});}
function col(v){go('/Ws2812Colour?r='+parseInt(v.substr(1,2),16)+'&g='+parseInt(v.substr(3,2),16)+'&b='+parseInt(v.substr(5,2),16));}
function pick(e){var r=e.currentTarget.getBoundingClientRect();
var x=(e.clientX-r.left)/r.width;if(x<0)x=0;if(x>1)x=1;col(hsl2hex(x*360,100,50));}
function hsl2hex(h,s,l){s/=100;l/=100;
var c=(1-Math.abs(2*l-1))*s,x=c*(1-Math.abs((h/60)%2-1)),m=l-c/2,r=0,g=0,b=0;
if(h<60){r=c;g=x}else if(h<120){r=x;g=c}else if(h<180){g=c;b=x}
else if(h<240){g=x;b=c}else if(h<300){r=x;b=c}else{r=c;b=x}
function f(v){v=Math.round((v+m)*255);if(v<0)v=0;if(v>255)v=255;
return ('0'+v.toString(16)).slice(-2)}
return '#'+f(r)+f(g)+f(b);}
</script></body></html>)HTML";

/* Hidden serial-console page (not linked from the menu). The log itself is
 * fetched separately in <=1.6 KB windows, which always fit one socket write. */
static const char SERIAL_UI[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Serial log</title>
<link rel="icon" href="data:,"><style>
body{font-family:ui-monospace,Consolas,monospace;background:#0b0b0b;color:#cfc;margin:10px;font-size:12px}
pre{white-space:pre-wrap;word-break:break-word;margin:0}
.m{font-family:system-ui,Arial;color:#9c9;font-size:13px}
a{color:#8df}
</style></head><body>
<h3>Serial log</h3><p class="m" id="m">loading...</p><pre id="l"></pre>
<p class="m"><a href="/">back</a> &nbsp; <a href="/log.txt?n=1600">raw</a></p>
<script>
function r(){fetch('/log.txt?n=1400').then(function(x){return x.text()}).then(function(t){
var p=document.getElementById('l');p.textContent=t;
document.getElementById('m').textContent=new Date().toLocaleTimeString()+' - last 1400 bytes, refreshing';
window.scrollTo(0,document.body.scrollHeight);setTimeout(r,3000);})
.catch(function(){document.getElementById('m').textContent='device busy, retrying';setTimeout(r,5000);});}
r();
</script></body></html>)HTML";
