#include "web.h"

#include <Arduino.h>
#include <HTTPUpdateServer.h>
#include <WebServer.h>

#include "link.h"
#include "net.h"

namespace {

constexpr uint32_t WRITE_TIMEOUT_MS = 6000;
#ifndef FW_BUILD  // set by tools/fw_version.py on every build
#define FW_BUILD __DATE__ " " __TIME__
#endif

HTTPUpdateServer updater;

WebServer& srv() { return net_server(); }

// ---- JSON helpers ----

String cfg_json(const gpsdo::Config& c) {
  char b[256];
  snprintf(b, sizeof(b),
           "{\"out1\":%s,\"out2\":%s,\"level\":%u,\"fin\":%lu,\"n3\":%lu,\"n2_hs\":%u,"
           "\"n2_ls\":%lu,\"n1_hs\":%u,\"nc1_ls\":%lu,\"nc2_ls\":%lu,\"skew\":%u,\"bw\":%u}",
           c.out1 ? "true" : "false", c.out2 ? "true" : "false", c.level, (unsigned long)c.fin,
           (unsigned long)c.n3, c.n2_hs, (unsigned long)c.n2_ls, c.n1_hs, (unsigned long)c.nc1_ls,
           (unsigned long)c.nc2_ls, c.skew, c.bw);
  return b;
}

// printf here has no %f: frequencies as integer milli-Hz.
// Fosc (~5.6 GHz) does not fit in 32 bits, so the whole part is printed in
// two pieces.
String mhz_json(double f) {
  uint64_t m = (uint64_t)(f * 1000.0 + 0.5);
  uint64_t whole = m / 1000;
  unsigned long hi = (unsigned long)(whole / 1000000000ULL);
  unsigned long lo = (unsigned long)(whole % 1000000000ULL);
  char b[40];
  if (hi)
    snprintf(b, sizeof(b), "%lu%09lu.%03u", hi, lo, (unsigned)(m % 1000));
  else
    snprintf(b, sizeof(b), "%lu.%03u", lo, (unsigned)(m % 1000));
  return b;
}

String plan_json(const gpsdo::Config& c) {
  gpsdo::Plan p = gpsdo::plan(c);
  const char* err = gpsdo::validate(c);
  return "{\"f3\":" + mhz_json(p.f3) + ",\"fosc\":" + mhz_json(p.fosc) +
         ",\"fout1\":" + mhz_json(p.fout1) + ",\"fout2\":" + mhz_json(p.fout2) +
         ",\"error\":" + (err ? "\"" + String(err) + "\"" : String("null")) + "}";
}

void send_json(const String& body, int code = 200) {
  srv().sendHeader("Cache-Control", "no-store");
  srv().send(code, "application/json", body);
}

void send_error(const char* msg, int code = 400) {
  send_json(String("{\"ok\":false,\"error\":\"") + msg + "\"}", code);
}

// Reads a whole-number form field; false if missing or not a number.
bool arg_u32(const char* name, uint32_t& out) {
  if (!srv().hasArg(name)) return false;
  String v = srv().arg(name);
  v.trim();
  if (v.isEmpty()) return false;
  for (char ch : v)
    if (ch < '0' || ch > '9') return false;
  out = strtoul(v.c_str(), nullptr, 10);
  return true;
}

// Every config field from the form. `missing` names the first absent one.
bool cfg_from_args(gpsdo::Config& c, const char*& missing) {
  uint32_t v;
  struct {
    const char* name;
    uint32_t* dst32;
    uint8_t* dst8;
  } fields[] = {{"fin", &c.fin, nullptr},       {"n3", &c.n3, nullptr},
                {"n2_hs", nullptr, &c.n2_hs},   {"n2_ls", &c.n2_ls, nullptr},
                {"n1_hs", nullptr, &c.n1_hs},   {"nc1_ls", &c.nc1_ls, nullptr},
                {"nc2_ls", &c.nc2_ls, nullptr}, {"skew", nullptr, &c.skew},
                {"bw", nullptr, &c.bw},         {"level", nullptr, &c.level}};
  for (auto& f : fields) {
    if (!arg_u32(f.name, v) || (f.dst8 && v > 255)) {
      missing = f.name;
      return false;
    }
    if (f.dst32) *f.dst32 = v;
    if (f.dst8) *f.dst8 = (uint8_t)v;
  }
  if (c.level > 3) {
    missing = "level";
    return false;
  }
  c.out1 = srv().arg("out1") == "1";
  c.out2 = srv().arg("out2") == "1";
  return true;
}

// Queues a request and waits until the link has re-read the configuration.
bool post_and_wait(const Request& r, DevState& after) {
  uint32_t seq = link_snapshot().cfg_seq;
  if (!link_post(r)) return false;
  uint32_t t0 = millis();
  while (millis() - t0 < WRITE_TIMEOUT_MS) {
    delay(20);
    after = link_snapshot();
    if (after.cfg_seq != seq) return true;
  }
  return false;
}

// ---- handlers ----

void api_status() {
  DevState d = link_snapshot();
  String j = "{\"connected\":";
  j += d.connected ? "true" : "false";
  j += ",\"have_status\":";
  j += d.have_status ? "true" : "false";
  if (d.have_status) {
    j += ",\"sat\":";
    j += d.st.sat_lock ? "true" : "false";
    j += ",\"pll\":";
    j += d.st.pll_lock ? "true" : "false";
    j += ",\"loss\":" + String(d.st.loss_count) + ",\"flags\":" + String(d.st.raw_flags);
  }
  j += ",\"have_cfg\":";
  j += d.have_cfg ? "true" : "false";
  if (d.have_cfg) j += ",\"cfg\":" + cfg_json(d.cfg) + ",\"plan\":" + plan_json(d.cfg);
  j += ",\"cfg_seq\":" + String(d.cfg_seq) + ",\"fw\":\"" + FW_BUILD + "\"}";
  send_json(j);
}

// Plan and limit check of the form values, without touching the device.
void api_check() {
  gpsdo::Config c;
  const char* missing;
  if (!cfg_from_args(c, missing)) return send_error(missing);
  send_json("{\"ok\":true,\"plan\":" + plan_json(c) + "}");
}

// "Find": dividers for fin, f1, f2 (all in Hz). Returns the form values to use.
void api_find() {
  uint32_t fin, f1, f2;
  if (!arg_u32("fin", fin) || !arg_u32("f1", f1) || !arg_u32("f2", f2))
    return send_error("fin, f1, f2 required");
  gpsdo::Config c;
  c.fin = fin;
  if (!gpsdo::find(fin, f1, f2, c))
    return send_json("{\"ok\":false,\"error\":\"Bu iki frekans birlikte üretilemiyor\"}");
  send_json("{\"ok\":true,\"cfg\":" + cfg_json(c) + ",\"plan\":" + plan_json(c) + "}");
}

void api_apply() {
  DevState d = link_snapshot();
  if (!d.connected || !d.have_cfg) return send_error("GPSDO bağlı değil", 503);
  Request r{};
  r.type = REQ_WRITE_CONFIG;
  const char* missing;
  if (!cfg_from_args(r.cfg, missing)) return send_error(missing);
  if (const char* err = gpsdo::validate(r.cfg)) return send_error(err);
  DevState after;
  if (!post_and_wait(r, after)) return send_error("GPSDO yanıt vermedi", 504);
  Serial.printf("web: applied, %s\n", after.last_write_ok ? "OK" : "FAILED");
  if (!after.last_write_ok) return send_error("Yazma başarısız", 502);
  send_json("{\"ok\":true,\"cfg\":" + cfg_json(after.cfg) + "}");
}

// bits: 1 = OUT1 LED blinks, 2 = OUT2, 0 = stop.
void api_identify() {
  uint32_t bits;
  if (!arg_u32("bits", bits) || bits > 3) return send_error("bits");
  Request r{};
  r.type = REQ_IDENTIFY;
  r.arg = (uint8_t)bits;
  DevState after;
  if (!post_and_wait(r, after)) return send_error("GPSDO yanıt vermedi", 504);
  send_json(after.last_write_ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"Yazma başarısız\"}");
}

// ---- page ----

const char PAGE[] = R"HTML(<!DOCTYPE html><html lang=tr><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>TA-GPS GPSDO</title><style>
body{font-family:sans-serif;max-width:46em;margin:1em auto;padding:0 1em;color:#222}
h2{margin:.2em 0}h3{margin:1.2em 0 .4em;border-bottom:1px solid #ccc}
.top{display:flex;justify-content:space-between;align-items:baseline}
.led{display:inline-block;width:.9em;height:.9em;border-radius:50%;background:#bbb;vertical-align:middle;margin-right:.3em}
.on{background:#2b2}.off{background:#d33}
table{border-collapse:collapse}td,th{padding:.3em .5em;text-align:left}
input[type=number],input[type=text]{width:9em;padding:.25em}
input.w{width:12em}button{padding:.4em .9em;margin:.2em .3em .2em 0}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(11em,1fr));gap:.5em 1em}
.grid label{display:block;font-size:.85em;color:#555}
.msg{min-height:1.3em;font-weight:bold}.bad{color:#c22}.good{color:#282}
.mono{font-family:monospace}.dim{color:#777;font-size:.85em}
</style></head><body>
<div class=top><h2>TA-GPS GPSDO</h2><a href=/wifi>Wi-Fi ayarları</a></div>
<p id=conn class=dim>Bağlanıyor…</p>

<h3>Durum</h3>
<p><span id=sat class=led></span>GPS kilidi &nbsp; <span id=pll class=led></span>PLL kilidi
&nbsp; Kayıp sayacı: <b id=loss>-</b></p>

<h3>Çıkışlar <span class=dim>(cihazdaki değerler)</span></h3>
<table><tr><th></th><th>Frekans (Hz)</th><th>Açık</th><th></th></tr>
<tr><td>OUT1</td><td class=mono id=cur1>-</td><td><input type=checkbox id=out1></td>
<td><button onclick="ident(1)">Tanımla</button></td></tr>
<tr><td>OUT2</td><td class=mono id=cur2>-</td><td><input type=checkbox id=out2></td>
<td><button onclick="ident(2)">Tanımla</button></td></tr></table>
<p>Çıkış seviyesi: <select id=level><option value=0>8 mA</option><option value=1>16 mA</option>
<option value=2>24 mA</option><option value=3>32 mA</option></select>
&nbsp;<button onclick="ident(0)">Tanımlamayı durdur</button></p>

<h3>Frekans planlayıcı</h3>
<div class=grid>
<div><label>GPS referansı fin (Hz)</label><input id=fin type=number min=10000 max=16000000></div>
<div><label>OUT1 hedef (Hz)</label><input id=f1 type=number class=w></div>
<div><label>OUT2 hedef (Hz)</label><input id=f2 type=number class=w></div>
</div>
<p><button onclick="find()">Bul (Find)</button> <span class=dim>PLL bölücülerini hesaplar, cihaza yazmaz.</span></p>

<h3>PLL ayarları</h3>
<div class=grid>
<div><label>N3 (N31) giriş bölücü</label><input id=n3 type=number min=1></div>
<div><label>N2_HS (4..11)</label><input id=n2_hs type=number min=4 max=11></div>
<div><label>N2_LS (çift)</label><input id=n2_ls type=number min=2></div>
<div><label>N1_HS (4..11)</label><input id=n1_hs type=number min=4 max=11></div>
<div><label>NC1_LS (1 ya da çift)</label><input id=nc1_ls type=number min=1></div>
<div><label>NC2_LS (1 ya da çift)</label><input id=nc2_ls type=number min=1></div>
<div><label>BW (BWSEL 0..15)</label><input id=bw type=number min=0 max=15></div>
<div><label>SKEW</label><input id=skew type=number min=0></div>
</div>
<table class=mono>
<tr><td>F3</td><td id=pf3>-</td><td class=dim>10 kHz – 2 MHz</td></tr>
<tr><td>Fosc</td><td id=pfosc>-</td><td class=dim>4.85 – 5.67 GHz</td></tr>
<tr><td>OUT1</td><td id=pout1>-</td><td class=dim>450 Hz – 808 MHz</td></tr>
<tr><td>OUT2</td><td id=pout2>-</td><td class=dim></td></tr></table>
<p class=msg id=msg></p>
<p><button onclick="apply()"><b>Uygula (cihaza yaz)</b></button>
<button onclick="load()">Cihazdan oku</button></p>

<h3>Firmware</h3>
<p class=dim>Pico firmware: <span id=fw>-</span> &nbsp; <a href=/update>Firmware güncelle</a></p>

<script>
const F=['fin','n3','n2_hs','n2_ls','n1_hs','nc1_ls','nc2_ls','bw','skew'];
const $=id=>document.getElementById(id);
let dev=null,loaded=false,seq=-1;
function fmt(s){if(s==null)return'-';let[a,b]=String(s).split('.');
 a=a.replace(/\B(?=(\d{3})+(?!\d))/g,' ');return b&&+b?a+'.'+b:a}
function setLed(e,v){e.className='led '+(v==null?'':v?'on':'off')}
function msg(t,ok){const m=$('msg');m.textContent=t||'';m.className='msg '+(ok?'good':'bad')}
function form(){const p=new URLSearchParams();for(const k of F)p.set(k,$(k).value);
 p.set('level',$('level').value);p.set('out1',$('out1').checked?1:0);p.set('out2',$('out2').checked?1:0);return p}
function fill(c){for(const k of F)$(k).value=c[k];$('level').value=c.level;
 $('out1').checked=c.out1;$('out2').checked=c.out2}
function showPlan(p){$('pf3').textContent=fmt(p.f3)+' Hz';$('pfosc').textContent=fmt(p.fosc)+' Hz';
 $('pout1').textContent=fmt(p.fout1)+' Hz';$('pout2').textContent=fmt(p.fout2)+' Hz';
 msg(p.error?'Geçersiz: '+p.error:'',!p.error)}
async function post(url,p){const r=await fetch(url,{method:'POST',body:p});return r.json()}
function load(){if(!dev||!dev.have_cfg)return;fill(dev.cfg);showPlan(dev.plan);
 $('f1').value=Math.round(dev.plan.fout1);$('f2').value=Math.round(dev.plan.fout2);msg('')}
async function poll(){try{const d=await (await fetch('/api/status')).json();dev=d;
 $('conn').textContent=d.connected?'GPSDO bağlı':'GPSDO bağlı değil (USB)';
 setLed($('sat'),d.have_status?d.sat:null);setLed($('pll'),d.have_status?d.pll:null);
 $('loss').textContent=d.have_status?d.loss:'-';$('fw').textContent=d.fw;
 if(d.have_cfg){$('cur1').textContent=fmt(d.plan.fout1)+(d.cfg.out1?'':' (kapalı)');
  $('cur2').textContent=fmt(d.plan.fout2)+(d.cfg.out2?'':' (kapalı)');
  if(!loaded){loaded=true;load()}}}
 catch(e){$('conn').textContent='Cihaza ulaşılamıyor'}}
let t=null;function check(){clearTimeout(t);t=setTimeout(async()=>{
 const r=await post('/api/check',form());if(r.ok)showPlan(r.plan);else msg('Eksik alan: '+r.error)},300)}
for(const k of F)$(k).addEventListener('input',check);
async function find(){msg('Hesaplanıyor…',true);
 const p=new URLSearchParams({fin:$('fin').value,f1:$('f1').value,f2:$('f2').value});
 const r=await post('/api/find',p);if(!r.ok)return msg(r.error);
 for(const k of F)if(k!='bw'&&k!='skew')$(k).value=r.cfg[k];$('skew').value=0;
 showPlan(r.plan);msg('Bulundu. Cihaza yazmak için Uygula.',true)}
async function apply(){msg('Yazılıyor…',true);try{const r=await post('/api/apply',form());
 if(r.ok){fill(r.cfg);msg('Cihaza yazıldı.',true);poll()}else msg('Hata: '+r.error)}
 catch(e){msg('Hata: cihaza ulaşılamadı')}}
async function ident(b){const r=await post('/api/identify',new URLSearchParams({bits:b}));
 msg(r.ok?(b?'OUT'+b+' LED\'i yanıp sönüyor.':'Tanımlama durdu.'):'Hata: '+r.error,r.ok)}
poll();setInterval(poll,1000);
</script></body></html>
)HTML";

const char UPDATE_PAGE[] = R"HTML(<!DOCTYPE html><html lang=tr><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>TA-GPS firmware</title><style>
body{font-family:sans-serif;max-width:36em;margin:1em auto;padding:0 1em;color:#222}
button{padding:.5em 1em}progress{width:100%;height:1.2em}
.msg{font-weight:bold;min-height:1.3em}.bad{color:#c22}.good{color:#282}.dim{color:#777;font-size:.9em}
</style></head><body>
<h2>Firmware güncelle</h2><p><a href=/>&larr; GPSDO ayarları</a></p>
<p class=dim>Şu anki firmware: <span id=fw>-</span></p>
<p>Derlenmiş <b>firmware.bin</b> dosyasını seç
(<code>.pio/build/picow/firmware.bin</code>; <code>.bin.gz</code> de olur, UF2 olmaz).</p>
<p><input type=file id=file accept=".bin,.gz"></p>
<p><button onclick="up()">Yükle ve yeniden başlat</button></p>
<progress id=prog max=100 value=0></progress>
<p class=msg id=msg></p>
<p class=dim>Yükleme bitince cihaz yeniden başlar, yeni firmware'i yerine kopyalar
(birkaç saniye) ve açılış gösterisiyle açılır. Bu sırada gücü kesme.</p>
<script>
const $=id=>document.getElementById(id);
fetch('/api/status').then(r=>r.json()).then(d=>$('fw').textContent=d.fw).catch(()=>{});
function msg(t,ok){$('msg').textContent=t;$('msg').className='msg '+(ok?'good':'bad')}
function up(){const f=$('file').files[0];if(!f)return msg('Önce bir dosya seç.');
 if(/\.uf2$/i.test(f.name))return msg('UF2 değil, firmware.bin seçmelisin.');
 const fd=new FormData();fd.append('firmware',f,f.name);
 const x=new XMLHttpRequest();x.open('POST','/update');
 x.upload.onprogress=e=>{if(e.lengthComputable)$('prog').value=e.loaded*100/e.total};
 x.onload=()=>{if(x.status==200&&/Success/.test(x.responseText)){$('prog').value=100;
   msg('Yüklendi. Cihaz yeniden başlıyor, 20 sn sonra sayfa yenilenecek.',true);
   setTimeout(()=>location.href='/',20000)}else msg('Hata: '+x.responseText)};
 x.onerror=()=>msg('Bağlantı koptu. Yükleme tamamlanmamış olabilir.');
 msg('Yükleniyor… ('+Math.round(f.size/1024)+' KB)',true);x.send(fd)}
</script></body></html>
)HTML";

void update_page() {
  srv().sendHeader("Cache-Control", "no-store");
  srv().send(200, "text/html; charset=utf-8", UPDATE_PAGE);
}

void page() {
  srv().sendHeader("Cache-Control", "no-store");
  srv().send(200, "text/html; charset=utf-8", PAGE);
}

}  // namespace

void web_setup() {
  srv().on("/", HTTP_GET, page);
  srv().on("/api/status", HTTP_GET, api_status);
  srv().on("/api/check", HTTP_POST, api_check);
  srv().on("/api/find", HTTP_POST, api_find);
  srv().on("/api/apply", HTTP_POST, api_apply);
  srv().on("/api/identify", HTTP_POST, api_identify);
  // Registered before the updater so this page wins over its plain GET page;
  // the updater handles the upload POST to the same path.
  srv().on("/update", HTTP_GET, update_page);
  updater.setup(&srv(), "/update");
}
