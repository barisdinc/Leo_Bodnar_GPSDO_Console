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

// Shared stylesheet of every page (/s.css): dark "instrument" look, sizes
// follow the browser width.
const char CSS[] = R"CSS(
:root{--bg:#0d0f12;--p1:#1c2027;--p2:#15181d;--line:#2c323b;--txt:#e7eaef;--dim:#8b94a1;
--red:#ff3b2f;--amb:#ffb020;--ok:#35d05a;--bad:#ff4d4d;font-size:clamp(15px,.55vw + 10px,26px)}
*{box-sizing:border-box}
body{margin:0;min-height:100vh;color:var(--txt);font-family:system-ui,-apple-system,"Segoe UI",Roboto,sans-serif;
background:radial-gradient(70vw 40vw at 15% -10%,#24313f 0,transparent 60%),radial-gradient(60vw 40vw at 100% 0,#2a1d1a 0,transparent 55%),linear-gradient(#0e1013,#08090b)}
a{color:var(--amb)}
header{display:flex;align-items:center;flex-wrap:wrap;gap:1rem 1.5rem;padding:1rem 2.5vw;
background:linear-gradient(#1d2128,#13161b);border-bottom:1px solid var(--line);box-shadow:0 4px 18px #0009}
.logo{width:2.6rem;height:2.6rem;border-radius:.7rem;display:grid;place-items:center;font-weight:900;color:#000;
background:radial-gradient(circle at 35% 30%,#ffd27a,var(--amb) 45%,#b86b00);box-shadow:0 0 18px #ffb02066}
.brand{font-weight:800;font-size:1.45rem;letter-spacing:.05em;line-height:1.1}
.brand small{display:block;font-weight:500;font-size:.55em;color:var(--dim);letter-spacing:.14em;text-transform:uppercase}
nav{margin-left:auto;display:flex;flex-wrap:wrap;gap:.5rem}
nav a{color:var(--txt);text-decoration:none;padding:.45rem 1rem;border:1px solid var(--line);border-radius:2rem;background:#ffffff08}
nav a:hover,nav a.cur{border-color:var(--amb);color:var(--amb);box-shadow:0 0 12px #ffb02033}
.badge{padding:.35rem .9rem;border-radius:2rem;font-size:.85rem;border:1px solid var(--line);background:#0007;color:var(--dim)}
.badge.ok{color:var(--ok);border-color:#35d05a66}.badge.no{color:var(--bad);border-color:#ff4d4d66}
main{padding:1.6rem 2.5vw 2rem;display:grid;gap:1.4rem;grid-template-columns:repeat(12,minmax(0,1fr))}
.card{grid-column:span 12;position:relative;padding:1.3rem 1.5rem;border-radius:1.1rem;border:1px solid var(--line);
background:linear-gradient(180deg,var(--p1),var(--p2));box-shadow:inset 0 1px 0 #ffffff12,0 12px 32px #0007}
.card::after{content:"";position:absolute;inset:.35rem;border-radius:.8rem;border:1px solid #ffffff06;pointer-events:none}
.card h3{margin:0 0 1rem;font-size:.78rem;letter-spacing:.2em;text-transform:uppercase;color:var(--dim);
display:flex;align-items:center;gap:.6rem}
.card h3::before{content:"";width:.55rem;height:.55rem;border-radius:50%;background:var(--amb);box-shadow:0 0 10px var(--amb)}
.card h3 .r{margin-left:auto;letter-spacing:.05em;text-transform:none}
@media(min-width:1000px){.half{grid-column:span 6}.third{grid-column:span 4}.two{grid-column:span 8}}
@media(max-width:999px){.seg{font-size:clamp(2rem,8.5vw,6rem)}.chan{font-size:clamp(1.6rem,6vw,4rem)}}
.display{display:flex;align-items:baseline;gap:1.2rem;padding:1.1rem 1.4rem;border-radius:.7rem;overflow:hidden;
background:linear-gradient(#060606,#0b0b0b);border:2px solid #000;box-shadow:inset 0 0 0 1px #2b2b2b,inset 0 8px 24px #000}
.chan{font:900 clamp(1.8rem,3.4vw,4.4rem)/1 ui-monospace,Consolas,monospace;color:var(--amb);text-shadow:0 0 14px #ffb02099}
.seg{position:relative;z-index:0;white-space:pre;font:700 clamp(2.1rem,4.8vw,6.6rem)/1 ui-monospace,"Cascadia Mono",Consolas,monospace;
color:var(--red);text-shadow:0 0 6px var(--red),0 0 24px #ff3b2f99}
.seg::before{content:attr(data-ghost);position:absolute;left:0;top:0;z-index:-1;color:#ff3b2f14;text-shadow:none}
.seg.off{color:#4a1713;text-shadow:none}
.unit{color:var(--dim);font-size:clamp(1rem,1.5vw,2rem);margin-left:auto}
.row{display:flex;flex-wrap:wrap;align-items:center;gap:.8rem 1rem;margin-top:1rem}
.lamps{display:grid;grid-template-columns:repeat(auto-fit,minmax(9rem,1fr));gap:.8rem}
.lamp{display:flex;align-items:center;gap:.7rem;padding:.8rem 1rem;border-radius:.8rem;border:1px solid var(--line);background:#0006}
.lamp b{font-size:1.4rem}
.led{flex:none;width:1.2rem;height:1.2rem;border-radius:50%;background:#3a3f46;box-shadow:inset 0 -2px 4px #000a}
.led.on{background:radial-gradient(circle at 35% 35%,#c8ffd3,#2fd14f 45%,#10661c);box-shadow:0 0 16px var(--ok)}
.led.off{background:radial-gradient(circle at 35% 35%,#ffc0c0,#e33 45%,#6b0000);box-shadow:0 0 16px var(--bad);animation:bl .2s steps(1) infinite alternate}
@keyframes bl{50%{opacity:.25}}
.big{font:800 2.2rem/1 ui-monospace,Consolas,monospace;color:var(--amb);text-shadow:0 0 12px #ffb02066}
button{font:inherit;color:var(--txt);cursor:pointer;padding:.6rem 1.15rem;border-radius:.65rem;border:1px solid #3b434f;
background:linear-gradient(#2b313a,#1d2229);box-shadow:inset 0 1px 0 #ffffff14,0 2px 6px #0006}
button:hover{border-color:var(--amb);color:#fff}
button:active{transform:translateY(1px)}
button.pri{font-weight:700;color:#fff;border-color:#ff7a5c;background:linear-gradient(#ff5b3d,#cf2f1c);box-shadow:0 0 20px #ff3b2f55}
input,select{font:inherit;width:100%;padding:.55rem .75rem;border-radius:.55rem;color:var(--txt);background:#0a0c0f;border:1px solid #343c47}
input:focus,select:focus{outline:none;border-color:var(--amb);box-shadow:0 0 0 3px #ffb02030}
select{width:auto}
label.f{display:block;margin-bottom:.35rem;font-size:.78rem;color:var(--dim);letter-spacing:.03em}
.grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(12rem,1fr));gap:1rem 1.3rem}
.sw{display:inline-flex;align-items:center;gap:.6rem;cursor:pointer;user-select:none}
.sw input{display:none}
.sw span{width:3.1rem;height:1.7rem;border-radius:1rem;background:#2a2f37;border:1px solid #3b434f;position:relative;transition:.2s}
.sw span::after{content:"";position:absolute;top:.17rem;left:.2rem;width:1.25rem;height:1.25rem;border-radius:50%;background:#9aa3af;transition:.2s}
.sw input:checked+span{background:#1d5a2a;border-color:var(--ok);box-shadow:0 0 12px #35d05a55}
.sw input:checked+span::after{left:1.6rem;background:#d9ffe1}
table.plan{border-collapse:collapse;width:100%;font-family:ui-monospace,Consolas,monospace}
.plan td{padding:.55rem .7rem;border-bottom:1px solid var(--line)}
.plan td:first-child{color:var(--amb);font-weight:700}.plan td:nth-child(2){text-align:right}
.plan td:last-child{color:var(--dim);font-size:.85em}
.msg{min-height:1.5em;font-weight:700}.good{color:var(--ok)}.bad{color:var(--bad)}
.dim{color:var(--dim);font-size:.88em}.mono{font-family:ui-monospace,Consolas,monospace}
.n{display:flex;justify-content:space-between;align-items:center;gap:1rem;padding:.8rem 1rem;margin:.4rem 0;cursor:pointer;
border-radius:.7rem;border:1px solid var(--line);background:#0005}
.n:hover{border-color:var(--amb);background:#ffb0200d}.n span{color:var(--dim);white-space:nowrap}
progress{width:100%;height:1.1rem;accent-color:var(--amb)}
footer{padding:0 2.5vw 2rem;color:var(--dim);font-size:.8rem;text-align:center}
)CSS";

// Common start of every page: doctype, viewport, title and the stylesheet.
#define PAGE_HEAD(TITLE) "<!DOCTYPE html><html lang=tr><head><meta charset=utf-8>" \
  "<meta name=viewport content=\"width=device-width,initial-scale=1\">" \
  "<title>" TITLE "</title><link rel=stylesheet href=/s.css></head><body>"

const char PAGE[] = PAGE_HEAD("TA-GPS GPSDO") R"HTML(
<header><div class=logo>G</div><div class=brand>TA-GPS GPSDO<small>OH2UDS / TA7W · Leo Bodnar GPS Reference Clock</small></div>
<span id=conn class=badge>Bağlanıyor…</span>
<nav><a class=cur href=/>Panel</a><a href=/wifi>Wi-Fi</a><a href=/update>Firmware</a></nav></header>
<main>

<section class="card half"><h3>Çıkış A <span class=r>OUT1</span></h3>
<div class=display><span class=chan>A</span><span id=cur1 class=seg data-ghost="888.888888">   -      </span><span class=unit>MHz</span></div>
<div class=row><label class=sw><input type=checkbox id=out1><span></span>Açık</label>
<button onclick="ident(1)">Port Led Blink</button></div></section>

<section class="card half"><h3>Çıkış B <span class=r>OUT2</span></h3>
<div class=display><span class=chan>b</span><span id=cur2 class=seg data-ghost="888.888888">   -      </span><span class=unit>MHz</span></div>
<div class=row><label class=sw><input type=checkbox id=out2><span></span>Açık</label>
<button onclick="ident(2)">Port Led Blink</button></div></section>

<section class="card third"><h3>Durum</h3>
<div class=lamps>
<div class=lamp><span id=sat class=led></span>GPS kilidi</div>
<div class=lamp><span id=pll class=led></span>PLL kilidi</div>
<div class=lamp>Kayıp sayacı&nbsp;<b id=loss class=big>-</b></div>
</div>
<div class=row><label class=f style="margin:0">Çıkış akımı</label>
<select id=level><option value=0>8 mA</option><option value=1>16 mA</option>
<option value=2>24 mA</option><option value=3>32 mA</option></select>
<button onclick="ident(0)">Stop Blink</button></div></section>

<section class="card two"><h3>Frekans planlayıcı</h3>
<div class=grid>
<div><label class=f>GPS referansı fin (Hz)</label><input id=fin type=number min=10000 max=16000000></div>
<div><label class=f>OUT1 hedef (Hz)</label><input id=f1 type=number></div>
<div><label class=f>OUT2 hedef (Hz)</label><input id=f2 type=number></div>
</div>
<div class=row><button onclick="find()">Hesapla (Calculate)</button><span class=dim>PLL bölücülerini hesaplar, cihaza yazmaz.</span></div></section>

<section class=card><h3>PLL ayarları</h3>
<div class=grid>
<div><label class=f>N3 (N31) giriş bölücü</label><input id=n3 type=number min=1></div>
<div><label class=f>N2_HS (4..11)</label><input id=n2_hs type=number min=4 max=11></div>
<div><label class=f>N2_LS (çift)</label><input id=n2_ls type=number min=2></div>
<div><label class=f>N1_HS (4..11)</label><input id=n1_hs type=number min=4 max=11></div>
<div><label class=f>NC1_LS (1 ya da çift)</label><input id=nc1_ls type=number min=1></div>
<div><label class=f>NC2_LS (1 ya da çift)</label><input id=nc2_ls type=number min=1></div>
<div><label class=f>BW (BWSEL 0..15)</label><input id=bw type=number min=0 max=15></div>
<div><label class=f>SKEW</label><input id=skew type=number min=0></div>
</div>
<table class=plan style="margin-top:1.2rem">
<tr><td>F3</td><td id=pf3>-</td><td>10 kHz – 2 MHz</td></tr>
<tr><td>Fosc</td><td id=pfosc>-</td><td>4.85 – 5.67 GHz</td></tr>
<tr><td>OUT1</td><td id=pout1>-</td><td>450 Hz – 808 MHz</td></tr>
<tr><td>OUT2</td><td id=pout2>-</td><td>450 Hz – 808 MHz</td></tr></table>
<p class=msg id=msg></p>
<div class=row><button class=pri onclick="apply()">Uygula (cihaza yaz)</button>
<button onclick="load()">Cihazdan oku</button></div></section>

</main>
<footer>Pico firmware <span id=fw class=mono>-</span> · <a href=/update>Firmware güncelle</a></footer>

<script>
const F=['fin','n3','n2_hs','n2_ls','n1_hs','nc1_ls','nc2_ls','bw','skew'];
const $=id=>document.getElementById(id);
let dev=null,loaded=false;
function fmt(s){if(s==null)return'-';let[a,b]=String(s).split('.');
 a=a.replace(/\B(?=(\d{3})+(?!\d))/g,' ');return b&&+b?a+'.'+b:a}
function seg(e,hz,on){e.textContent=hz==null?'   -      ':(hz/1e6).toFixed(6).padStart(10,' ');
 e.className='seg'+(on?'':' off')}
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
function badge(t,c){const b=$('conn');b.textContent=t;b.className='badge '+c}
async function poll(){try{const d=await (await fetch('/api/status')).json();dev=d;
 if(d.connected)badge('GPSDO bağlı','ok');else badge('GPSDO bağlı değil (USB)','no');
 setLed($('sat'),d.have_status?d.sat:null);setLed($('pll'),d.have_status?d.pll:null);
 $('loss').textContent=d.have_status?d.loss:'-';$('fw').textContent=d.fw;
 if(d.have_cfg){seg($('cur1'),d.plan.fout1,d.cfg.out1);seg($('cur2'),d.plan.fout2,d.cfg.out2);
  if(!loaded){loaded=true;load()}}}
 catch(e){badge('Cihaza ulaşılamıyor','no')}}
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
 msg(r.ok?(b?'OUT'+b+' LED\'i yanıp sönüyor.':'Blink durdu.'):'Hata: '+r.error,r.ok)}
poll();setInterval(poll,1000);
</script></body></html>
)HTML";

const char UPDATE_PAGE[] = PAGE_HEAD("TA-GPS firmware") R"HTML(
<header><div class=logo>G</div><div class=brand>TA-GPS GPSDO<small>Firmware güncelleme</small></div>
<nav><a href=/>Panel</a><a href=/wifi>Wi-Fi</a><a class=cur href=/update>Firmware</a></nav></header>
<main><section class=card><h3>Firmware güncelle <span class=r>şu an: <span id=fw class=mono>-</span></span></h3>
<p>Derlenmiş <b>firmware.bin</b> dosyasını seç
(<code>.pio/build/picow/firmware.bin</code>; <code>.bin.gz</code> de olur, UF2 olmaz).</p>
<div class=row><input type=file id=file accept=".bin,.gz" style="max-width:32rem">
<button class=pri onclick="up()">Yükle ve yeniden başlat</button></div>
<div class=row><progress id=prog max=100 value=0></progress></div>
<p class=msg id=msg></p>
<p class=dim>Yükleme bitince cihaz yeniden başlar, yeni firmware'i yerine kopyalar
(birkaç saniye) ve açılış gösterisiyle açılır. Bu sırada gücü kesme.</p></section></main>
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

void css() {
  srv().sendHeader("Cache-Control", "no-cache");
  srv().send(200, "text/css; charset=utf-8", CSS);
}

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
  srv().on("/s.css", HTTP_GET, css);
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
