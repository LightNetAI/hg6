/* Web UI - tiny pages, options fetched separately.
 *
 * Measured on this unit: responses up to ~1.1 KB are 100% reliable, ~1.3 KB
 * upwards intermittently lose their body (the synchronous WebServer writes the
 * body with one client.write() and ignores a short write). So each page is a
 * small static shell and the <option> lists come from /opts?k=... in their own
 * (<=350 B) responses.
 */
static const char CSS_UI[] PROGMEM =
  "body{font-family:system-ui,Arial;background:#111;color:#eee;margin:14px;max-width:520px}"
  "a{display:block;padding:11px;margin:8px 0;background:#222;border:1px solid #444;"
  "border-radius:6px;color:#8df;text-decoration:none}"
  "select,input{width:100%;box-sizing:border-box;padding:6px;margin:5px 0;background:#222;"
  "color:#eee;border:1px solid #444;border-radius:5px}"
  "button{padding:8px 12px;margin:6px 6px 0 0;background:#0a7;color:#fff;border:0;border-radius:5px}"
  ".m{color:#9c9;font-size:13px}"
  "#rain{height:44px;margin:6px 0;border-radius:6px;cursor:crosshair;"
  "background:linear-gradient(to right,#f00 0%,#ff0 17%,#0f0 33%,#0ff 50%,#00f 67%,#f0f 83%,#f00 100%)}";

#define UI_HEAD "<!doctype html><html><head><meta charset=\"utf-8\">" \
                "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">" \
                "<link rel=\"icon\" href=\"data:,\"><link rel=\"stylesheet\" href=\"/s.css\">"

/* shared helpers: g() sends a GET and reports the reply, fo() fills a select */
#define UI_JS \
  "function g(u){var m=document.getElementById('m');m.textContent='...';" \
  "fetch(u).then(function(r){return r.text()}).then(function(t){m.textContent=t})" \
  ".catch(function(){m.textContent='failed'})}" \
  "function fo(i,k){fetch('/opts?k='+k).then(function(r){return r.text()})" \
  ".then(function(t){document.getElementById(i).innerHTML=t})}"

static const char MENU_UI[] PROGMEM = UI_HEAD R"HTML(<title>HG6 clock</title></head><body>
<b>HG6 clock</b><p class="m" id="s">%IP%</p>
<a href="/disp">Display</a><a href="/anim">Animation</a><a href="/led">LED strip</a>
<a href="/net">Network</a><a href="/mqttcfg">MQTT</a>
<script>fetch('/status').then(function(r){return r.json()}).then(function(j){
document.getElementById('s').textContent=(j.ip&&j.ip.length?j.ip:j.apip)+' | '+(j.ntp||'')
}).catch(function(){})</script></body></html>)HTML";

static const char DISP_UI[] PROGMEM = UI_HEAD R"HTML(<title>Display</title></head><body>
<b>Display</b><p class="m" id="m"> </p>
<select id="mode" onchange="g('/display?getstate='+this.value)"></select>
<select id="theme" onchange="g('/themeselect?getstate='+this.value)"></select>
<select id="unit" onchange="g('/Celsius?getstate='+(this.value=='C'?1:0))"></select>
<input type="range" min="8" max="247" value="%BRIGHT%" onchange="g('/updateLEDBrightness?ledBrightness='+this.value)">
<a href="/">back</a><script>)HTML" UI_JS R"HTML(
fo('mode','mode');fo('theme','theme');fo('unit','unit')</script></body></html>)HTML";

static const char ANIM_UI[] PROGMEM = UI_HEAD R"HTML(<title>Animation</title></head><body>
<b>Animation</b><p class="m" id="m"> </p>
<select id="gif" onchange="g('/giflist?getstate='+this.value)"></select>
<select id="pass" onchange="g('/gifpass?getstate='+this.value)"></select>
<select id="rand" onchange="g('/gifrand?getstate='+this.value)"></select>
<select id="loops" onchange="g('/gifloops?getstate='+this.value)"></select>
<select id="gap" onchange="g('/gifgap?getstate='+this.value)"></select>
<select id="pos" onchange="g('/gifpos?getstate='+this.value)"></select>
<button onclick="g('/redisplay')">Repaint</button><button onclick="g('/reinit')">Re-init</button>
<button onclick="g('/restart')">Restart</button>
<a href="/">back</a><script>)HTML" UI_JS R"HTML(
fo('gif','gif');fo('pass','pass');fo('rand','rand');fo('loops','loops');fo('gap','gap');fo('pos','pos')</script></body></html>)HTML";

static const char LED_UI[] PROGMEM = UI_HEAD R"HTML(<title>LED</title></head><body>
<b>LED strip</b> <span class="m" id="m">#%LEDCOLOUR%</span>
<select id="led" onchange="g('/Ws2812Mode?getstate='+this.value)"></select>
<div id="rain" onclick="pk(event)"></div>
<input type="range" min="0" max="255" value="%LEDBRIGHT%" onchange="g('/Ws2812?ledBrightness='+this.value)">
<input type="range" min="200" max="5000" step="100" value="%LEDSPEED%" onchange="g('/Ws2812Speed?speed='+this.value)">
<a href="/">back</a><script>)HTML" UI_JS R"HTML(
fo('led','led');
function co(v){g('/Ws2812Colour?r='+parseInt(v.substr(1,2),16)+'&g='+parseInt(v.substr(3,2),16)+'&b='+parseInt(v.substr(5,2),16))}
function pk(e){var r=e.currentTarget.getBoundingClientRect(),x=(e.clientX-r.left)/r.width;
if(x<0)x=0;if(x>1)x=1;co(hx(x*360,100,50))}
function hx(h,s,l){s/=100;l/=100;var c=(1-Math.abs(2*l-1))*s,x=c*(1-Math.abs((h/60)%2-1)),m=l-c/2,r=0,g=0,b=0;
if(h<60){r=c;g=x}else if(h<120){r=x;g=c}else if(h<180){g=c;b=x}else if(h<240){g=x;b=c}else if(h<300){r=x;b=c}else{r=c;b=x}
function f(v){v=Math.round((v+m)*255);if(v<0)v=0;if(v>255)v=255;return('0'+v.toString(16)).slice(-2)}
return'#'+f(r)+f(g)+f(b)}
</script></body></html>)HTML";

static const char NET_UI[] PROGMEM = UI_HEAD R"HTML(<title>Network</title></head><body>
<b>Network</b><p class="m" id="m"> </p>
<input id="ssid" value="%SSID%" placeholder="Wi-Fi SSID">
<input id="pass" type="password" placeholder="password (blank = keep)">
<input id="ntp" value="%NTP%" placeholder="NTP server">
<button onclick="sv()">Save</button><a href="/">back</a>
<script>function sv(){var m=document.getElementById('m');m.textContent='saving...';
var s=document.getElementById('ssid').value.trim(),p=document.getElementById('pass').value;
var n=document.getElementById('ntp').value.trim();
fetch('/ntp?server='+encodeURIComponent(n)).then(function(){
var q='/wifi?ssid='+encodeURIComponent(s);if(p)q+='&pass='+encodeURIComponent(p);
document.getElementById('pass').value='';return fetch(q)})
.then(function(){m.textContent='saved'}).catch(function(){m.textContent='failed'})}
</script></body></html>)HTML";

/* Hidden console page (not linked from the menu). */
static const char SERIAL_UI[] PROGMEM = UI_HEAD R"HTML(<title>Serial log</title>
<style>body{font-family:ui-monospace,Consolas,monospace;font-size:12px;color:#cfc}
pre{white-space:pre-wrap;word-break:break-word}</style></head><body>
<b>Serial log</b><p class="m" id="m">%IP%</p><pre id="l"></pre><a href="/">back</a>
<script>function r(){fetch('/log.txt?n=1200').then(function(x){return x.text()}).then(function(t){
document.getElementById('l').textContent=t;setTimeout(r,3000)}).catch(function(){setTimeout(r,5000)})}r()
</script></body></html>)HTML";
