#pragma once

#include <pgmspace.h>

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="pt-BR">
<head>
<meta charset="UTF-8" />
<meta name="viewport" content="width=device-width,initial-scale=1.0" />
<title>PetGate BLE — Âncora 1</title>
<style>
  :root{--bg:#0f172a;--card:#1e293b;--border:#334155;--fg:#f8fafc;--muted:#94a3b8;--pri:#3b82f6;--ok:#22c55e;--warn:#f59e0b;--err:#ef4444;}
  *{box-sizing:border-box}
  body{margin:0;font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;background:var(--bg);color:var(--fg);font-size:14px}
  code,.mono{font-family:ui-monospace,Consolas,monospace}
  .wrap{max-width:1040px;margin:0 auto;padding:14px}
  .card{background:var(--card);border:1px solid var(--border);border-radius:12px;padding:14px;margin-bottom:14px}
  .sub{background:var(--bg);border:1px solid var(--border);border-radius:10px;padding:12px}
  .row{display:flex;flex-wrap:wrap;gap:10px;align-items:center;justify-content:space-between}
  .grid2{display:grid;grid-template-columns:1fr 1fr;gap:12px}
  .grid3{display:grid;grid-template-columns:repeat(3,1fr);gap:12px}
  @media(max-width:760px){.grid2,.grid3{grid-template-columns:1fr}}
  .tabs{display:flex;gap:6px;overflow-x:auto;padding-bottom:6px;margin-bottom:12px}
  .tab{padding:8px 13px;border-radius:8px;border:1px solid var(--border);background:transparent;color:var(--muted);cursor:pointer;white-space:nowrap;font-size:13px}
  .tab.active{background:var(--pri);border-color:var(--pri);color:#fff;font-weight:600}
  .btn{padding:8px 13px;border-radius:8px;border:1px solid var(--border);background:var(--bg);color:var(--fg);cursor:pointer;font-size:12px}
  .btn:hover{border-color:var(--pri)}
  .btn-pri{background:var(--pri);border-color:var(--pri);color:#fff;font-weight:600}
  .btn-ok{border-color:var(--ok);color:var(--ok)}
  .btn-err{border-color:var(--err);color:var(--err)}
  .btn-warn{border-color:var(--warn);color:var(--warn)}
  .badge{display:inline-flex;align-items:center;gap:6px;font-size:12px;padding:3px 9px;border-radius:999px;border:1px solid var(--border);background:var(--bg)}
  .dot{width:8px;height:8px;border-radius:50%;display:inline-block}
  .muted{color:var(--muted)}
  .hide{display:none!important}
  label.fld{display:block;font-size:12px;margin-bottom:10px}
  label.fld span{display:block;color:var(--muted);margin-bottom:4px}
  input[type=text],input[type=password],input[type=number],select{width:100%;padding:8px 10px;border-radius:8px;border:1px solid var(--border);background:var(--card);color:var(--fg);font-size:13px}
  input[type=range]{width:100%;accent-color:var(--pri)}
  .bar{height:10px;border-radius:99px;background:var(--card);border:1px solid var(--border);overflow:hidden;margin:6px 0}
  .bar>div{height:100%;transition:width .2s}
  .logbox{height:300px;overflow-y:auto;background:var(--bg);border:1px solid var(--border);border-radius:8px;padding:10px;font-size:12px;line-height:1.5}
  .toast{position:fixed;bottom:16px;right:16px;background:var(--pri);color:#fff;padding:10px 14px;border-radius:8px;font-size:12px;font-weight:600;z-index:99;box-shadow:0 6px 20px rgba(0,0,0,.4)}
  h2{margin:0 0 10px;font-size:15px}
  .chk{display:flex;align-items:center;justify-content:space-between;padding:9px 10px;border-radius:8px;background:var(--card);border:1px solid var(--border);margin-bottom:8px;font-size:12px}
</style>
</head>
<body>
<div class="wrap">
  <div class="card row">
    <div>
      <div style="font-size:16px;font-weight:700">PetGate BLE — Âncora 1 (COM19)</div>
      <div class="muted" style="font-size:12px">Pet: <strong id="hPet" style="color:var(--fg)">-</strong> • Coleira: <span id="hCollar" class="mono">-</span> • IP: <span id="hIp" class="mono">-</span></div>
    </div>
    <div class="row" style="gap:6px">
      <span class="badge"><span id="dWifi" class="dot" style="background:var(--warn)"></span><span id="tWifi">Wi-Fi</span></span>
      <span class="badge"><span id="dA2" class="dot" style="background:var(--err)"></span><span id="tA2">A2 BLE: Offline</span></span>
      <span class="badge mono" id="tLink">Link A2: --</span>
    </div>
  </div>

  <div class="tabs">
    <button class="tab active" data-t="dash">Painel</button>
    <button class="tab" data-t="rssi">Parametrização RSSI</button>
    <button class="tab" data-t="collar">Coleira (C3)</button>
    <button class="tab" data-t="net">Rede (Wi-Fi)</button>
    <button class="tab" data-t="alerts">Alertas (WhatsApp / Telegram)</button>
    <button class="tab" data-t="debug">Debug / Log</button>
  </div>

  <!-- TAB 1: PAINEL -->
  <div id="p-dash">
    <div id="fsmBox" class="card row" style="border-width:2px;border-color:var(--ok)">
      <div>
        <div class="muted" style="font-size:11px;font-weight:700;text-transform:uppercase">Estado Atual da FSM • Trajetória: <span id="fsmTraj" class="mono" style="color:var(--fg)">--</span></div>
        <div id="fsmLbl" style="font-size:20px;font-weight:700;color:var(--ok)">CARREGANDO...</div>
        <div id="fsmSub" class="muted" style="font-size:12px">Aguardando leitura BLE das âncoras...</div>
      </div>
      <div class="row" style="gap:6px">
        <button class="btn btn-ok" onclick="setFsm('DENTRO_QUINTAL')">Forçar Dentro</button>
        <button class="btn btn-err" onclick="setFsm('FORA_FUGIU')">Forçar Fora</button>
      </div>
    </div>

    <div class="grid2">
      <div class="card">
        <div class="row">
          <strong>Âncora 1 — Quintal (COM19)</strong>
          <span id="bA1" class="badge">FRACA</span>
        </div>
        <div class="row mono" style="margin-top:6px">
          <span id="vA1" style="font-size:24px;font-weight:700">-- dBm</span>
          <span id="vA1r" class="muted" style="font-size:12px">bruto: --</span>
        </div>
        <div class="bar"><div id="barA1" style="width:0%;background:var(--ok)"></div></div>
        <div class="row muted mono" style="font-size:11px">
          <span>Fraco ≤ <span id="tA1w">-65</span></span>
          <span id="ageA1">sem sinal</span>
          <span>Forte ≥ <span id="tA1s">-56</span></span>
        </div>
      </div>

      <div class="card">
        <div class="row">
          <strong>Âncora 2 — Portão (COM15)</strong>
          <span id="bA2" class="badge">OFFLINE</span>
        </div>
        <div class="row mono" style="margin-top:6px">
          <span id="vA2" style="font-size:24px;font-weight:700">-- dBm</span>
          <span id="vA2r" class="muted" style="font-size:12px">bruto: --</span>
        </div>
        <div class="bar"><div id="barA2" style="width:0%;background:var(--pri)"></div></div>
        <div class="row muted mono" style="font-size:11px">
          <span>Fraco ≤ <span id="tA2w">-65</span></span>
          <span id="ageA2">offline</span>
          <span>Forte ≥ <span id="tA2s">-56</span></span>
        </div>
      </div>
    </div>

    <div class="card">
      <div class="row" style="margin-bottom:8px">
        <strong>Gráfico RSSI em Tempo Real (EMA)</strong>
        <span style="font-size:12px" class="muted"><span style="color:var(--ok)">■ Âncora 1</span> &nbsp; <span style="color:var(--pri)">■ Âncora 2</span></span>
      </div>
      <canvas id="chart" style="width:100%;height:130px;display:block;background:var(--bg);border:1px solid var(--border);border-radius:8px"></canvas>
    </div>

    <div class="card">
      <h2>Últimos Eventos</h2>
      <div id="evList" style="font-size:12px" class="muted">Nenhum evento ainda.</div>
    </div>
  </div>

  <!-- TAB 2: RSSI -->
  <div id="p-rssi" class="hide">
    <div class="card">
      <div class="row" style="margin-bottom:12px">
        <div>
          <h2 style="margin:0">Presets de Distância</h2>
          <div class="muted" style="font-size:12px">Troque rapidamente entre teste de bancada (1 m) e quintal final (6 m)</div>
        </div>
        <div class="row" style="gap:6px">
          <button class="btn btn-warn" onclick="applyPreset('bench')">Preset Teste (1 m)</button>
          <button class="btn btn-ok" onclick="applyPreset('yard')">Preset Quintal (6 m)</button>
        </div>
      </div>
      <div class="grid2">
        <div class="sub">
          <div class="row" style="margin-bottom:8px"><strong>Âncora 1 (Quintal)</strong><span class="mono muted" style="font-size:12px">Histerese: <span id="hA1">9</span> dB</span></div>
          <label class="fld"><span>Limiar FORTE: <strong id="lA1s" class="mono">-56 dBm</strong></span><input id="inA1s" type="range" min="-85" max="-35" value="-56" oninput="syncRssi()" /></label>
          <label class="fld"><span>Limiar FRACO: <strong id="lA1w" class="mono">-65 dBm</strong></span><input id="inA1w" type="range" min="-95" max="-45" value="-65" oninput="syncRssi()" /></label>
        </div>
        <div class="sub">
          <div class="row" style="margin-bottom:8px"><strong>Âncora 2 (Portão)</strong><span class="mono muted" style="font-size:12px">Histerese: <span id="hA2">9</span> dB</span></div>
          <label class="fld"><span>Limiar FORTE: <strong id="lA2s" class="mono">-56 dBm</strong></span><input id="inA2s" type="range" min="-85" max="-35" value="-56" oninput="syncRssi()" /></label>
          <label class="fld"><span>Limiar FRACO: <strong id="lA2w" class="mono">-65 dBm</strong></span><input id="inA2w" type="range" min="-95" max="-45" value="-65" oninput="syncRssi()" /></label>
        </div>
      </div>
      <div class="grid3" style="margin-top:12px">
        <div class="sub"><label class="fld"><span>Filtro EMA (α): <strong id="lEma" class="mono">0.40</strong></span><input id="inEma" type="range" min="10" max="80" value="40" oninput="syncRssi()" /></label></div>
        <div class="sub"><label class="fld"><span>Confirmação Fuga: <strong id="lConf" class="mono">1.5 s</strong></span><input id="inConf" type="range" min="5" max="60" value="15" oninput="syncRssi()" /></label></div>
        <div class="sub"><label class="fld"><span>Timeout Perda BLE: <strong id="lLoss" class="mono">4.0 s</strong></span><input id="inLoss" type="range" min="15" max="100" value="40" oninput="syncRssi()" /></label></div>
      </div>
      <div class="row" style="margin-top:12px;padding-top:12px;border-top:1px solid var(--border)">
        <div class="row" style="gap:6px">
          <button class="btn" onclick="calCapture('a1')">Capturar Perto A1</button>
          <button class="btn" onclick="calCapture('a2')">Capturar Perto A2</button>
        </div>
        <button class="btn btn-pri" onclick="saveRssi()">Salvar Parametrização RSSI</button>
      </div>
    </div>
  </div>

  <!-- TAB 3: COLEIRA -->
  <div id="p-collar" class="hide">
    <div class="grid2">
      <div class="card">
        <h2>Identificação da Coleira (ESP32-C3)</h2>
        <label class="fld"><span>Nome da Coleira (sincronizado via BLE com Âncora 2)</span><input id="inCName" type="text" value="Coleira-Pet" class="mono" /></label>
        <label class="fld"><span>Nome do Pet (usado nos alertas)</span><input id="inPet" type="text" value="Dog" /></label>
        <label class="chk"><span>Filtrar apenas pelo nome da coleira (Hash FNV-1a)</span><input id="inFHash" type="checkbox" /></label>
        <div class="muted" style="font-size:12px;margin-bottom:10px">Dica: No ESP32-C3 (COM10), você pode alterar o nome e a potência TX via Serial (ex.: <code>NAME=Thor</code>, <code>TX=-6</code>).</div>
        <button class="btn btn-pri" onclick="saveCollar()">Salvar e Sincronizar com Âncora 2</button>
      </div>
      <div class="card">
        <h2>Coleiras BLE Detectadas (Protocolo 0xC01E)</h2>
        <div id="bleList" class="muted" style="font-size:12px">Aguardando beacons da coleira...</div>
      </div>
    </div>
  </div>

  <!-- TAB 4: REDE -->
  <div id="p-net" class="hide">
    <div class="card">
      <h2>Configuração de Rede Wi-Fi (Âncora 1)</h2>
      <div class="grid2">
        <label class="fld"><span>SSID da Rede Wi-Fi (2.4 GHz)</span><input id="inSsid" type="text" placeholder="Nome do seu Wi-Fi" /></label>
        <label class="fld"><span>Senha Wi-Fi</span><input id="inPass" type="password" placeholder="Deixe vazio para manter atual" /></label>
      </div>
      <label class="fld"><span>Hostname mDNS (acesse por http://&lt;host&gt;.local)</span><input id="inMdns" type="text" value="coleira" class="mono" /></label>
      <div class="sub muted" style="font-size:12px;margin-bottom:12px">
        Fallback AP automático: se o Wi-Fi não conectar, a Âncora 1 abre a rede <strong>Coleira-Ancora1</strong> (senha <code>12345678</code>) em <code>http://192.168.4.1</code>.
      </div>
      <button class="btn btn-pri" onclick="saveNet()">Salvar Wi-Fi e Conectar</button>
    </div>
  </div>

  <!-- TAB 5: ALERTAS WHATSAPP / TELEGRAM -->
  <div id="p-alerts" class="hide">
    <div class="grid2">
      <div class="card">
        <h2>Telegram Bot</h2>
        <label class="chk"><span>Ativar alertas via Telegram</span><input id="inTgEn" type="checkbox" /></label>
        <label class="fld"><span>Bot Token (obtido no @BotFather)</span><input id="inTgTok" type="password" placeholder="123456789:ABCdef..." class="mono" /></label>
        <label class="fld"><span>Chat ID (obtido no @userinfobot ou grupo)</span><input id="inTgChat" type="text" placeholder="Ex: 987654321 ou -100..." class="mono" /></label>
        <button class="btn btn-ok" onclick="testAlert('telegram')">Testar Telegram</button>
      </div>

      <div class="card">
        <h2>WhatsApp</h2>
        <label class="chk"><span>Ativar alertas via WhatsApp</span><input id="inWaEn" type="checkbox" /></label>
        <label class="fld"><span>Provedor WhatsApp</span>
          <select id="inWaMode" onchange="toggleWaFields()">
            <option value="callmebot">CallMeBot (Gratuito / Simples)</option>
            <option value="webhook">Webhook Customizado (Evolution API / Z-API / n8n)</option>
          </select>
        </label>
        <label class="fld"><span>Telefone com DDI + DDD (somente números)</span><input id="inWaPhone" type="text" placeholder="Ex: 5511999998888" class="mono" /></label>
        <label class="fld"><span>API Key (CallMeBot ou Header apikey/Bearer)</span><input id="inWaKey" type="password" placeholder="Sua API Key" class="mono" /></label>
        <div id="waHookWrap" class="hide">
          <label class="fld"><span>URL do Webhook (POST JSON)</span><input id="inWaUrl" type="text" placeholder="https://seu-servidor/webhook" class="mono" /></label>
        </div>
        <div class="sub muted" style="font-size:11px;margin-bottom:10px">
          CallMeBot: salve <code>+34 644 71 81 99</code> e envie <code>I allow callmebot to send me messages</code> no WhatsApp para receber sua API Key gratuita.
        </div>
        <button class="btn btn-ok" onclick="testAlert('whatsapp')">Testar WhatsApp</button>
      </div>
    </div>

    <div class="card">
      <h2>Eventos para Notificar</h2>
      <div class="grid3">
        <label class="chk"><span>Cachorro FUGIU</span><input id="inNEsc" type="checkbox" checked /></label>
        <label class="chk"><span>Cachorro ENTROU</span><input id="inNRet" type="checkbox" checked /></label>
        <label class="chk"><span>Âncora 2 OFFLINE</span><input id="inNA2" type="checkbox" checked /></label>
      </div>
      <div style="text-align:right;margin-top:8px">
        <button class="btn btn-pri" onclick="saveAlerts()">Salvar Configurações de Alertas</button>
      </div>
    </div>
  </div>

  <!-- TAB 6: DEBUG -->
  <div id="p-debug" class="hide">
    <div class="card">
      <div class="row" style="margin-bottom:10px">
        <div class="row" style="gap:6px">
          <select id="logFilt" style="width:auto" onchange="renderLogs()">
            <option value="ALL">Todos</option>
            <option value="FSM">FSM</option>
            <option value="BLE">BLE / RSSI</option>
            <option value="ALERT">Alertas</option>
            <option value="SYS">Sistema</option>
          </select>
          <button id="btnPause" class="btn" onclick="togglePause()">Pausar</button>
        </div>
        <div class="row" style="gap:6px">
          <button class="btn" onclick="exportCsv()">Exportar CSV</button>
          <button class="btn btn-err" onclick="clearLogs()">Limpar</button>
        </div>
      </div>
      <div id="logBox" class="logbox mono"></div>
    </div>
  </div>
</div>
<div id="toast" class="toast hide"></div>

<script>
const $=id=>document.getElementById(id);
let histA1=[],histA2=[],logs=[],lastLogSeq=0,paused=false,live={a1:-100,a2:-100,a1s:-56,a1w:-65};

function toast(m){const t=$('toast');t.textContent=m;t.classList.remove('hide');clearTimeout(t._i);t._i=setTimeout(()=>t.classList.add('hide'),2600);}

document.querySelectorAll('.tab').forEach(b=>b.onclick=()=>{
  document.querySelectorAll('.tab').forEach(x=>x.classList.toggle('active',x===b));
  ['dash','rssi','collar','net','alerts','debug'].forEach(k=>$('p-'+k).classList.toggle('hide',k!==b.dataset.t));
  if(b.dataset.t==='dash') drawChart();
});

function syncRssi(){
  let a1s=+$('inA1s').value,a1w=+$('inA1w').value;
  if(a1w>=a1s-3){a1w=a1s-3;$('inA1w').value=a1w;}
  let a2s=+$('inA2s').value,a2w=+$('inA2w').value;
  if(a2w>=a2s-3){a2w=a2s-3;$('inA2w').value=a2w;}
  $('lA1s').textContent=a1s+' dBm';$('lA1w').textContent=a1w+' dBm';$('hA1').textContent=a1s-a1w;
  $('lA2s').textContent=a2s+' dBm';$('lA2w').textContent=a2w+' dBm';$('hA2').textContent=a2s-a2w;
  $('lEma').textContent=(+$('inEma').value/100).toFixed(2);
  $('lConf').textContent=(+$('inConf').value/10).toFixed(1)+' s';
  $('lLoss').textContent=(+$('inLoss').value/10).toFixed(1)+' s';
}

function applyPreset(p){
  if(p==='bench'){
    $('inA1s').value=-56;$('inA1w').value=-65;$('inA2s').value=-56;$('inA2w').value=-65;$('inEma').value=40;$('inConf').value=15;$('inLoss').value=40;
    toast('Preset Teste (1 m) aplicado. Clique em Salvar!');
  }else{
    $('inA1s').value=-68;$('inA1w').value=-80;$('inA2s').value=-66;$('inA2w').value=-78;$('inEma').value=35;$('inConf').value=20;$('inLoss').value=40;
    toast('Preset Quintal (6 m) aplicado. Clique em Salvar!');
  }
  syncRssi();
}

function calCapture(which){
  if(which==='a1'){
    if(live.a1<=-98){toast('Coleira sem sinal na A1!');return;}
    const s=Math.max(-85,Math.min(-35,live.a1-5));
    $('inA1s').value=s;$('inA1w').value=s-10;syncRssi();toast('A1 calibrada com base em '+live.a1+' dBm');
  }else{
    if(live.a2<=-98){toast('Coleira sem sinal na A2!');return;}
    const s=Math.max(-85,Math.min(-35,live.a2-5));
    $('inA2s').value=s;$('inA2w').value=s-10;syncRssi();toast('A2 calibrada com base em '+live.a2+' dBm');
  }
}

function toggleWaFields(){
  $('waHookWrap').classList.toggle('hide',$('inWaMode').value!=='webhook');
}

async function postJson(url,obj){
  const r=await fetch(url,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(obj)});
  return r.json();
}

async function saveRssi(){
  await postJson('/api/config/rssi',{
    a1Strong:+$('inA1s').value,a1Weak:+$('inA1w').value,
    a2Strong:+$('inA2s').value,a2Weak:+$('inA2w').value,
    emaPct:+$('inEma').value,confirmDs:+$('inConf').value,lossDs:+$('inLoss').value
  });
  toast('Parametrização RSSI salva na NVS!');
}

async function saveCollar(){
  await postJson('/api/config/collar',{
    collarName:$('inCName').value.trim(),petName:$('inPet').value.trim(),filterHash:$('inFHash').checked
  });
  toast('Coleira salva e sincronizada via BLE com A2!');
}

async function saveNet(){
  await postJson('/api/config/network',{
    ssid:$('inSsid').value.trim(),pass:$('inPass').value,mdns:$('inMdns').value.trim()
  });
  toast('Wi-Fi salvo! Tentando conectar...');
}

async function saveAlerts(){
  await postJson('/api/config/alerts',{
    tgEnabled:$('inTgEn').checked,tgToken:$('inTgTok').value.trim(),tgChatId:$('inTgChat').value.trim(),
    waEnabled:$('inWaEn').checked,waMode:$('inWaMode').value,waPhone:$('inWaPhone').value.trim(),
    waApiKey:$('inWaKey').value.trim(),waWebhookUrl:$('inWaUrl').value.trim(),
    notifyEscape:$('inNEsc').checked,notifyReturn:$('inNRet').checked,notifyA2Offline:$('inNA2').checked
  });
  toast('Alertas salvos na NVS!');
}

async function testAlert(ch){
  await saveAlerts();
  await postJson('/api/alerts/test',{channel:ch});
  toast('Teste enfileirado! Veja o resultado na aba Debug.');
}

async function setFsm(st){
  await postJson('/api/fsm/set',{state:st});
  toast('Estado alterado para '+st);
}

function pct(r){return Math.max(0,Math.min(100,((r+100)/60)*100));}

function drawChart(){
  const c=$('chart'),rect=c.getBoundingClientRect();
  if(!rect.width) return;
  const dpr=window.devicePixelRatio||1;
  c.width=Math.round(rect.width*dpr);c.height=Math.round(rect.height*dpr);
  const ctx=c.getContext('2d');ctx.setTransform(dpr,0,0,dpr,0,0);
  const w=rect.width,h=rect.height;
  ctx.clearRect(0,0,w,h);
  const yOf=v=>h-((Math.max(-100,Math.min(-35,v))+100)/65)*(h-14)-7;
  ctx.save();ctx.setLineDash([4,4]);ctx.strokeStyle='#334155';
  [live.a1s,live.a1w].forEach(t=>{const y=yOf(t);ctx.beginPath();ctx.moveTo(0,y);ctx.lineTo(w,y);ctx.stroke();});
  ctx.restore();
  [[histA1,'#22c55e'],[histA2,'#3b82f6']].forEach(([arr,col])=>{
    if(arr.length<2)return;
    ctx.strokeStyle=col;ctx.lineWidth=2;ctx.beginPath();
    arr.forEach((v,i)=>{const x=(i/(59))*w,y=yOf(v);i?ctx.lineTo(x,y):ctx.moveTo(x,y);});
    ctx.stroke();
  });
}

function renderLogs(){
  const f=$('logFilt').value,box=$('logBox');
  const col=c=>c==='ALERT'?'#ef4444':c==='FSM'?'#f59e0b':c==='SYS'?'#3b82f6':'#94a3b8';
  box.innerHTML=logs.filter(l=>f==='ALL'||l.c===f).map(l=>`<div><span class="muted">[${l.t}]</span> <strong style="color:${col(l.c)}">[${l.c}]</strong> ${l.m}</div>`).join('');
  box.scrollTop=box.scrollHeight;
}
function togglePause(){paused=!paused;$('btnPause').textContent=paused?'Retomar':'Pausar';if(!paused)renderLogs();}
function clearLogs(){logs=[];renderLogs();}
function exportCsv(){
  const rows=['tempo_ms,categoria,mensagem',...logs.map(l=>`${l.t},${l.c},"${String(l.m).replace(/"/g,'""')}"`)];
  const u=URL.createObjectURL(new Blob([rows.join('\n')],{type:'text/csv'}));
  const a=document.createElement('a');a.href=u;a.download='petgate_debug.csv';a.click();URL.revokeObjectURL(u);
}

async function loadConfig(){
  try{
    const c=await (await fetch('/api/config')).json();
    $('inA1s').value=c.a1Strong;$('inA1w').value=c.a1Weak;
    $('inA2s').value=c.a2Strong;$('inA2w').value=c.a2Weak;
    $('inEma').value=c.emaPct;$('inConf').value=c.confirmDs;$('inLoss').value=c.lossDs;
    syncRssi();
    $('inCName').value=c.collarName;$('inPet').value=c.petName;$('inFHash').checked=c.filterHash;
    $('inSsid').value=c.ssid;$('inMdns').value=c.mdns;
    $('inTgEn').checked=c.tgEnabled;$('inTgTok').value=c.tgToken;$('inTgChat').value=c.tgChatId;
    $('inWaEn').checked=c.waEnabled;$('inWaMode').value=c.waMode;$('inWaPhone').value=c.waPhone;
    $('inWaKey').value=c.waApiKey;$('inWaUrl').value=c.waWebhookUrl;toggleWaFields();
    $('inNEsc').checked=c.notifyEscape;$('inNRet').checked=c.notifyReturn;$('inNA2').checked=c.notifyA2Offline;
  }catch(e){}
}

async function pollStatus(){
  try{
    const d=await (await fetch('/api/status')).json();
    live={a1:d.a1.filt,a2:d.a2.filt,a1s:d.thr.a1s,a1w:d.thr.a1w};
    $('hPet').textContent=d.pet;$('hCollar').textContent=d.collar;$('hIp').textContent=d.ip;
    $('dWifi').style.background=d.wifiOk?'var(--ok)':'var(--warn)';
    $('tWifi').textContent=d.wifiOk?('Wi-Fi '+d.wifiRssi+' dBm'):'Modo AP';
    $('dA2').style.background=d.a2.online?'var(--ok)':'var(--err)';
    $('tA2').textContent=d.a2.online?'A2 BLE: Online':'A2 BLE: OFFLINE';
    $('tLink').textContent='Link A2: '+(d.a2.online?(d.a2.linkRssi+' dBm'):'--');

    $('vA1').textContent=(d.a1.seen?d.a1.filt:'--')+' dBm';
    $('vA1r').textContent='bruto: '+(d.a1.seen?d.a1.raw:'--')+' dBm';
    $('barA1').style.width=(d.a1.seen?pct(d.a1.filt):0)+'%';
    $('bA1').textContent=d.a1.level;$('bA1').style.color=d.a1.level==='FORTE'?'var(--ok)':'var(--muted)';
    $('ageA1').textContent=d.a1.seen?(d.a1.ageMs+' ms'):'sem sinal';
    $('tA1s').textContent=d.thr.a1s;$('tA1w').textContent=d.thr.a1w;

    $('vA2').textContent=(d.a2.online&&d.a2.seen?d.a2.filt:'--')+' dBm';
    $('vA2r').textContent=d.a2.online?('bruto: '+(d.a2.seen?d.a2.raw:'--')+' dBm'):'offline';
    $('barA2').style.width=(d.a2.online&&d.a2.seen?pct(d.a2.filt):0)+'%';
    $('bA2').textContent=d.a2.online?d.a2.level:'OFFLINE';
    $('bA2').style.color=!d.a2.online?'var(--err)':(d.a2.level==='FORTE'?'var(--pri)':'var(--muted)');
    $('ageA2').textContent=d.a2.online?(d.a2.seen?(d.a2.ageMs+' ms'):'sem coleira'):'offline';
    $('tA2s').textContent=d.thr.a2s;$('tA2w').textContent=d.thr.a2w;

    const fb=$('fsmBox'),fl=$('fsmLbl'),fs=$('fsmSub');
    $('fsmTraj').textContent=d.traj||'--';
    if(!d.a2.online){fb.style.borderColor='var(--warn)';fl.style.color='var(--warn)';fl.textContent='ÂNCORA 2 OFFLINE';fs.textContent='Aguardando sinal BLE da Âncora 2 (COM15).';}
    else if(d.fsm==='DENTRO_QUINTAL'){
      fb.style.borderColor='var(--ok)';fl.style.color='var(--ok)';
      fl.textContent=(!d.a1.seen&&!d.a2.seen)?'DENTRO DE CASA (SEM SINAL)':'DENTRO DO QUINTAL';
      fs.textContent=(!d.a1.seen&&!d.a2.seen)?(d.pet+' passou por A1 e entrou em casa (última âncora: '+d.lastZone+').'):(d.pet+' seguro na área interna.');
    }
    else if(d.fsm==='SAINDO_PORTAO'){fb.style.borderColor='var(--warn)';fl.style.color='var(--warn)';fl.textContent='NO PORTÃO (SAINDO: A1 → A2)';fs.textContent='Direção A1 → A2 detectada. Se sumir agora, sinaliza fuga.';}
    else if(d.fsm==='FORA_FUGIU'){fb.style.borderColor='var(--err)';fl.style.color='var(--err)';fl.textContent='ALERTA: CACHORRO FUGIU!';fs.textContent=d.pet+' fez A1 → A2 e saiu pelo portão!';}
    else{fb.style.borderColor='var(--pri)';fl.style.color='var(--pri)';fl.textContent='NO PORTÃO (ENTRANDO: A2 → A1)';fs.textContent=d.pet+' detectado na Âncora 2 retornando...';}

    histA1.push(d.a1.seen?d.a1.filt:-100);histA2.push(d.a2.online&&d.a2.seen?d.a2.filt:-100);
    if(histA1.length>60){histA1.shift();histA2.shift();}
    if(!$('p-dash').classList.contains('hide')) drawChart();

    if(d.events&&d.events.length){
      $('evList').innerHTML=d.events.map(e=>`<div class="row" style="padding:5px 0;border-bottom:1px solid var(--border)"><span>${e.m}</span><span class="mono muted">${e.t}</span></div>`).join('');
    }
    if(d.nearby&&d.nearby.length){
      $('bleList').innerHTML=d.nearby.map(n=>`<div class="sub row" style="margin-bottom:6px"><div><strong class="mono">${n.name||'(sem nome)'}</strong> <span class="muted mono">[0x${n.hash}]</span><div class="muted mono" style="font-size:11px">${n.mac} • RSSI: ${n.rssi} dBm • TX: ${n.tx} dBm</div></div><button class="btn" onclick="$('inCName').value='${n.name}';toast('Nome preenchido!')">Usar</button></div>`).join('');
    }
  }catch(e){}
}

async function pollLogs(){
  try{
    const d=await (await fetch('/api/logs?since='+lastLogSeq)).json();
    if(d.items&&d.items.length){
      d.items.forEach(it=>{logs.push(it);lastLogSeq=it.id;});
      if(logs.length>150) logs=logs.slice(-150);
      if(!paused) renderLogs();
    }
  }catch(e){}
}

loadConfig();
pollStatus();
pollLogs();
setInterval(pollStatus, 450);
setInterval(pollLogs, 900);
</script>
</body>
</html>
)rawliteral";
