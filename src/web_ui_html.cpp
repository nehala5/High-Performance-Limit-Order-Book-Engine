#include "web_ui_html.h"

namespace web_ui {

const char* index_html = R"WEBUI(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Limit Order Book &mdash; Live Dashboard</title>
<style>
  :root{
    --bg:#080b11; --panel:#0d1320; --panel2:#121929; --panel-hover:#162035;
    --border:#1b2537; --border-highlight:rgba(56,189,248,0.25);
    --text:#f1f5f9; --muted:#8292a6; --green:#00e699; --green-glow:rgba(0,230,153,0.25);
    --red:#ff3366; --red-glow:rgba(255,51,102,0.25);
    --accent:#38bdf8; --accent-glow:rgba(56,189,248,0.3);
    --amber:#fbbf24; --input:#06090f;
    --card-shadow: 0 4px 20px -2px rgba(0,0,0,0.5), inset 0 1px 0 rgba(255,255,255,0.04);
  }
  :root[data-theme="light"]{
    --bg:#f6f8fa; --panel:#ffffff; --panel2:#f0f3f7; --panel-hover:#e8edf3;
    --border:#d0d7de; --border-highlight:rgba(9,105,218,0.25);
    --text:#1f2328; --muted:#656d76; --green:#1f883d; --green-glow:rgba(31,136,61,0.2);
    --red:#cf222e; --red-glow:rgba(207,34,46,0.2);
    --accent:#0969da; --accent-glow:rgba(9,105,218,0.25);
    --amber:#bf8700; --input:#ffffff;
    --card-shadow: 0 2px 10px rgba(0,0,0,0.06);
  }
  *{box-sizing:border-box}
  body{margin:0;background:var(--bg);
    background-image:
      radial-gradient(at 0% 0%, rgba(56, 189, 248, 0.05) 0px, transparent 50%),
      radial-gradient(at 100% 0%, rgba(0, 230, 153, 0.04) 0px, transparent 50%),
      radial-gradient(at 50% 100%, rgba(15, 23, 42, 0.8) 0px, transparent 50%);
    background-attachment: fixed;
    color:var(--text);
    font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,"Liberation Mono",monospace;
    font-size:13px;line-height:1.45;-webkit-font-smoothing:antialiased}
  header{display:flex;align-items:center;gap:16px;padding:12px 20px;
    background:rgba(13, 19, 32, 0.85);backdrop-filter:blur(14px);-webkit-backdrop-filter:blur(14px);
    border-bottom:1px solid var(--border);position:sticky;top:0;z-index:20;
    box-shadow:0 4px 18px rgba(0,0,0,0.25)}
  header h1{font-size:15px;margin:0;letter-spacing:.6px;font-weight:700;
    background:linear-gradient(135deg, #ffffff 0%, #cbd5e1 100%);
    -webkit-background-clip:text;-webkit-text-fill-color:transparent}
  :root[data-theme="light"] header h1{-webkit-text-fill-color:var(--text)}
  header h1 span{color:var(--accent);-webkit-text-fill-color:var(--accent)}
  .spacer{flex:1}
  .pill{display:inline-flex;align-items:center;gap:6px;padding:4px 12px;border-radius:20px;
    background:rgba(255,255,255,0.03);border:1px solid var(--border);font-size:12px;color:var(--muted);
    box-shadow:inset 0 1px 0 rgba(255,255,255,0.03)}
  .dot{width:8px;height:8px;border-radius:50%;background:var(--red)}
  .dot.on{background:var(--green);box-shadow:0 0 10px var(--green), 0 0 20px var(--green-glow)}
  main{display:grid;grid-template-columns:minmax(280px,1fr) minmax(300px,1.1fr) minmax(280px,1fr);
    gap:14px;padding:14px;align-items:start}
  @media (max-width:1080px){main{grid-template-columns:1fr 1fr}}
  @media (max-width:720px){main{grid-template-columns:1fr}}
  .panel{background:var(--panel);border:1px solid var(--border);border-radius:12px;overflow:hidden;
    box-shadow:var(--card-shadow);transition:border-color 0.2s, box-shadow 0.2s}
  .panel:hover{border-color:var(--border-highlight)}
  .panel > h2{margin:0;padding:10px 14px;font-size:11px;letter-spacing:1px;text-transform:uppercase;
    color:var(--muted);background:var(--panel2);border-bottom:1px solid var(--border);font-weight:700;
    display:flex;align-items:center;justify-content:space-between}
  .panel .body{padding:12px 14px}
  .wide{grid-column:1/-1}
  table{width:100%;border-collapse:collapse}
  th,td{padding:5px 7px;text-align:right;white-space:nowrap;font-variant-numeric:tabular-nums}
  th{color:var(--muted);font-weight:600;font-size:11px;text-transform:uppercase;letter-spacing:.6px;
    border-bottom:1px solid var(--border);position:sticky;top:0;background:var(--panel)}
  td:first-child,th:first-child{text-align:left}
  tbody tr:hover{background:rgba(255,255,255,.04)}
  .green{color:var(--green)} .red{color:var(--red)} .muted{color:var(--muted)}
  .amber{color:var(--amber)} .accent{color:var(--accent)}

  .ladder{position:relative}
  .lrow{display:grid;grid-template-columns:1fr 64px 34px;align-items:center;height:21px;
    position:relative;padding:0 8px;border-radius:4px;transition:background 0.1s}
  .lrow:hover{background:rgba(255,255,255,.05)}
  .lrow .px{font-weight:700;letter-spacing:.2px}
  .lrow .qty{text-align:right;color:var(--text);font-weight:500}
  .lrow .cnt{text-align:right;color:var(--muted);font-size:11px}
  .bar{position:absolute;top:1px;bottom:1px;right:0;border-radius:3px;transition:width 0.2s ease-out}
  .bar.bid{background:linear-gradient(90deg, transparent, rgba(0,230,153,0.22))}
  .bar.ask{background:linear-gradient(90deg, transparent, rgba(255,51,102,0.22))}
  .midrow{display:flex;justify-content:space-between;align-items:center;padding:7px 12px;margin:5px 0;
    background:rgba(56,189,248,0.06);border-top:1px solid rgba(56,189,248,0.25);
    border-bottom:1px solid rgba(56,189,248,0.25);border-radius:6px;font-size:12px}
  .midrow b{font-size:14px;color:var(--accent)}

  .form-row{display:flex;gap:8px;margin-bottom:8px;align-items:center}
  .form-row label{width:68px;color:var(--muted);font-size:12px;font-weight:500}
  input,select,textarea,button{font-family:inherit;font-size:13px;color:var(--text)}
  input,select,textarea{background:var(--input);border:1px solid var(--border);border-radius:8px;
    padding:7px 10px;width:100%;transition:all 0.18s ease-in-out;box-shadow:inset 0 1px 2px rgba(0,0,0,0.3)}
  input:focus,select:focus,textarea:focus{outline:none;border-color:var(--accent);
    box-shadow:0 0 0 3px rgba(56,189,248,0.2), inset 0 1px 2px rgba(0,0,0,0.3)}
  button{cursor:pointer;background:var(--panel2);border:1px solid var(--border);border-radius:8px;
    padding:8px 14px;transition:all 0.18s cubic-bezier(0.4,0,0.2,1);font-weight:600;
    box-shadow:0 1px 3px rgba(0,0,0,0.2)}
  button:hover{border-color:var(--accent);color:var(--text);transform:translateY(-1px);
    box-shadow:0 4px 10px rgba(0,0,0,0.3)}
  button:active{transform:translateY(0)}
  button.buy{background:rgba(0,230,153,0.14);border-color:rgba(0,230,153,0.45);color:var(--green)}
  button.buy:hover{background:rgba(0,230,153,0.22);border-color:var(--green);box-shadow:0 0 14px var(--green-glow)}
  button.sell{background:rgba(255,51,102,0.14);border-color:rgba(255,51,102,0.45);color:var(--red)}
  button.sell:hover{background:rgba(255,51,102,0.22);border-color:var(--red);box-shadow:0 0 14px var(--red-glow)}
  button.primary{background:linear-gradient(135deg, #38bdf8 0%, #2563eb 100%);
    border-color:transparent;color:#04101f;font-weight:700;box-shadow:0 3px 12px var(--accent-glow)}
  button.primary:hover{box-shadow:0 5px 18px rgba(56,189,248,0.55);filter:brightness(1.08)}
  .seg{display:flex;background:rgba(0,0,0,0.35);border:1px solid var(--border);border-radius:8px;
    padding:2px;gap:2px;width:100%}
  .seg button{flex:1;border:0;border-radius:6px;background:transparent;padding:6px;
    color:var(--muted);font-weight:600;box-shadow:none}
  .seg button.active{background:var(--panel2);color:var(--text);box-shadow:0 1px 4px rgba(0,0,0,0.3)}
  .seg button.active.buy{background:rgba(0,230,153,.22);color:var(--green);box-shadow:0 0 8px var(--green-glow)}
  .seg button.active.sell{background:rgba(255,51,102,.22);color:var(--red);box-shadow:0 0 8px var(--red-glow)}
  .btns{display:flex;gap:8px}
  .btns button{flex:1}

  .kv{display:grid;grid-template-columns:1fr auto;gap:4px 12px}
  .kv .k{color:var(--muted)}
  .kv .v{text-align:right;font-variant-numeric:tabular-nums;font-weight:500}
  h3.sec{margin:12px 0 6px;font-size:11px;letter-spacing:.8px;text-transform:uppercase;color:var(--muted);
    border-bottom:1px solid var(--border);padding-bottom:4px;font-weight:700}

  .tabs{display:flex;gap:4px;flex-wrap:wrap;padding:10px 14px 0}
  .tabs button{background:transparent;border:1px solid transparent;border-bottom:0;
    border-radius:8px 8px 0 0;color:var(--muted);padding:7px 14px;font-weight:600}
  .tabs button.active{background:var(--panel2);border-color:var(--border);color:var(--text);
    box-shadow:inset 0 2px 0 var(--accent)}
  .tabbody{max-height:340px;overflow:auto;padding:0 14px 14px}
  .scroll{max-height:190px;overflow:auto}
  pre{margin:0;white-space:pre-wrap;word-break:break-word;font-size:12px}

  .log{margin-top:9px;max-height:120px;overflow:auto;background:var(--input);border:1px solid var(--border);
    border-radius:8px;padding:8px 10px;font-size:12px;box-shadow:inset 0 1px 3px rgba(0,0,0,0.3)}
  .log div{padding:2px 0}
  .tag{display:inline-block;padding:2px 8px;border-radius:6px;font-size:11px;font-weight:600;
    letter-spacing:.3px;background:var(--panel2);border:1px solid var(--border);color:var(--muted)}
  .tag.green{color:var(--green);background:rgba(0,230,153,.12);border-color:rgba(0,230,153,.35);
    box-shadow:0 0 8px var(--green-glow)}
  .tag.red{color:var(--red);background:rgba(255,51,102,.12);border-color:rgba(255,51,102,.35);
    box-shadow:0 0 8px var(--red-glow)}
  .tag.amber{color:var(--amber);background:rgba(251,191,36,.1);border-color:rgba(251,191,36,.3)}
  .alert{border:1px solid rgba(255,51,102,.45);background:rgba(255,51,102,.08);border-radius:10px;
    padding:10px 12px;margin-bottom:8px;box-shadow:0 0 12px rgba(255,51,102,0.1)}
  .alert .head{display:flex;justify-content:space-between;align-items:center;margin-bottom:5px}
  .alert .score{font-size:18px;font-weight:700;color:var(--red)}
  .sig{display:grid;grid-template-columns:130px 60px 1fr;gap:6px;padding:2px 0;font-size:12px}
  .sig .w{color:var(--amber);text-align:right;font-weight:600}
  canvas{width:100%;height:150px;display:block;background:var(--input);border:1px solid var(--border);
    border-radius:8px;box-shadow:inset 0 1px 3px rgba(0,0,0,0.3)}
  .empty{color:var(--muted);padding:14px 4px;text-align:center}

  .mm-wrap{display:grid;grid-template-columns:minmax(240px,1fr) minmax(290px,1.15fr) minmax(260px,1fr);
    gap:16px;align-items:start}
  @media (max-width:1080px){.mm-wrap{grid-template-columns:1fr 1fr}}
  @media (max-width:720px){.mm-wrap{grid-template-columns:1fr}}
  .mm-col{min-width:0}
  .mm-col h3.sec:first-child{margin-top:0}
  #mmStatus{margin-left:8px;text-transform:uppercase}
  #mmChart{height:120px}
  .cfg-grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:7px 10px}
  .cfg-grid label{display:flex;flex-direction:column;gap:3px;color:var(--muted);font-size:11px}
  .cfg-grid input,.cfg-grid select{padding:5px 8px;font-size:12px}
  .cfg-grid label.check{flex-direction:row;align-items:center;gap:6px;padding-top:14px}
  .cfg-grid label.check input{width:auto}
  .mm-decisions{max-height:176px}
  .mm-dec{display:grid;grid-template-columns:58px 42px 1fr;gap:6px;padding:3px 0;
    border-bottom:1px solid var(--border);font-size:12px}
  .mm-dec:last-child{border-bottom:0}
  .mm-dec .t{color:var(--muted);text-align:right}
  .mm-dec .a{font-weight:600}
  .mm-dec .d{color:var(--muted);overflow:hidden;text-overflow:ellipsis}
  .watchlist{display:flex;flex-direction:column;gap:6px}
  .watch-item{display:grid;grid-template-columns:70px 90px 70px 70px 70px 1fr;gap:8px;align-items:center;
    padding:8px 12px;background:var(--panel2);border:1px solid var(--border);border-radius:10px;
    cursor:pointer;transition:all 0.16s ease}
  .watch-item:hover{border-color:var(--accent);transform:translateX(2px);box-shadow:0 2px 10px rgba(0,0,0,0.3)}
  .watch-item.active{border-color:var(--accent);border-left:3px solid var(--accent);
    background:linear-gradient(90deg, rgba(56,189,248,0.1) 0%, var(--panel2) 100%);
    box-shadow:0 0 14px var(--accent-glow)}
  .w-sym{font-weight:700}
  .w-price{font-variant-numeric:tabular-nums;text-align:right;font-weight:600}
  .w-chg.up{color:var(--green)} .w-chg.down{color:var(--red)} .w-chg.neut{color:var(--muted)}
  .w-vol{color:var(--muted);text-align:right;font-size:12px}
  .spark{height:22px;width:100%}
  .history-panel{margin-top:10px;background:var(--panel2);border:1px solid var(--border);border-radius:10px;overflow:hidden}
  .history-head{display:flex;align-items:center;gap:12px;padding:8px 12px;border-bottom:1px solid var(--border);background:var(--panel)}
  .history-head h3{margin:0;font-size:12px;text-transform:uppercase;letter-spacing:.7px;color:var(--muted)}
  .hist-grid{display:grid;grid-template-columns:repeat(6,1fr);gap:8px;padding:10px 12px}
  .hist-card{background:var(--panel);border:1px solid var(--border);border-radius:8px;padding:8px 10px}
  .hist-card .k{color:var(--muted);font-size:11px}
  .hist-card .v{font-size:14px;font-weight:700;margin-top:2px;font-variant-numeric:tabular-nums}
  .hist-chart{padding:8px 12px 12px}
  .hist-canvas{height:200px}
  ::-webkit-scrollbar{width:6px;height:6px}
  ::-webkit-scrollbar-track{background:transparent}
  ::-webkit-scrollbar-thumb{background:var(--border);border-radius:4px}
  ::-webkit-scrollbar-thumb:hover{background:var(--muted)}
</style>
</head>
<body>
<header>
  <h1>Market Watch <span>&#9679;</span> Live Order Book</h1>
  <span class="pill"><span class="dot" id="conn"></span><span id="connTxt">connecting</span></span>
  <span class="spacer"></span>
  <span class="pill">Active Stock: <b id="hdSymbol">&mdash;</b> <span id="hdName" class="accent" style="margin-left:4px;font-weight:600">Apple Inc.</span></span>
  <span class="pill">seq <b id="hdSeq">0</b></span>
  <button id="themeBtn" title="Toggle theme">Light/Dark</button>
  <label class="pill" style="cursor:pointer"><input type="checkbox" id="live" checked
    style="width:auto;margin-right:6px"> live</label>
  <button id="refreshBtn">Refresh</button>
</header>

<main>
  <!-- Watchlist -->
  <section class="panel wide">
    <h2>Companies &amp; Live Prices (simulated real-time)</h2>
    <div class="body">
      <div class="watchlist" id="watchlist"></div>
      <div class="history-panel" id="historyPanel">
        <div class="history-head">
          <h3>5-Year History</h3>
          <span class="pill">Symbol <b id="histSym">-</b></span>
          <span class="pill">Period <b>5 Years</b></span>
        </div>
        <div class="hist-grid">
          <div class="hist-card"><div class="k">5Y High</div><div class="v green" id="histHigh">-</div></div>
          <div class="hist-card"><div class="k">5Y Low</div><div class="v red" id="histLow">-</div></div>
          <div class="hist-card"><div class="k">5Y Open</div><div class="v" id="histOpen">-</div></div>
          <div class="hist-card"><div class="k">5Y Close (Recent)</div><div class="v" id="histClose">-</div></div>
          <div class="hist-card"><div class="k">50-Day MA</div><div class="v amber" id="histMA50">-</div></div>
          <div class="hist-card"><div class="k">200-Day MA</div><div class="v accent" id="histMA200">-</div></div>
        </div>
        <div class="hist-chart">
          <canvas id="histChart" class="hist-canvas"></canvas>
        </div>
      </div>
    </div>
  </section>

  <!-- Depth ladder & Cumulative Depth Mountain Chart -->
  <section class="panel">
    <h2>Order Book Depth &amp; Mountain Chart &mdash; <span id="depthSymbolBadge" class="accent">AAPL (Apple Inc.)</span></h2>
    <div class="body">
      <div style="margin-bottom:10px">
        <canvas id="depthMountainChart" style="height:120px"></canvas>
      </div>
      <div class="ladder" id="ladder"></div>
    </div>
  </section>

  <!-- Order ticket + controls -->
  <section class="panel">
    <h2>Order Ticket &amp; Controls &mdash; <span id="ticketHeaderStock" class="accent">AAPL (Apple Inc.)</span></h2>
    <div class="body">
      <div class="form-row" style="background:rgba(77,159,255,0.08);padding:6px 8px;border-radius:6px;border:1px solid rgba(77,159,255,0.25);margin-bottom:10px">
        <label style="font-weight:700;color:var(--accent);width:85px">Select Share</label>
        <select id="ticketStockSelect" style="font-weight:600;background:var(--panel2)"></select>
      </div>
      <div class="form-row">
        <label>Side</label>
        <div class="seg" id="sideSeg">
          <button class="buy active" data-side="BUY">BUY</button>
          <button class="sell" data-side="SELL">SELL</button>
        </div>
      </div>
      <div class="form-row">
        <label>Type</label>
        <div class="seg" id="typeSeg">
          <button class="active" data-type="LIMIT">LIMIT</button>
          <button data-type="MARKET">MARKET</button>
        </div>
      </div>
      <div class="form-row"><label>Price ($)</label><input type="number" id="inPrice" step="0.01" value="175.40"></div>
      <div class="form-row"><label>Shares</label><input type="number" id="inQty" step="1" value="10"></div>
      <div class="form-row"><label>Order id</label><input type="number" id="inId" step="1" placeholder="auto"></div>
      <div class="btns"><button class="primary" id="placeBtn">Place BUY Order for AAPL</button></div>

      <h3 class="sec">Manage</h3>
      <div class="form-row"><label>Order id</label><input type="number" id="mId" step="1" placeholder="id"></div>
      <div class="form-row"><label>New qty</label><input type="number" id="mQty" step="1" placeholder="qty"></div>
      <div class="form-row"><label>New price</label><input type="number" id="mPrice" step="0.01" placeholder="optional"></div>
      <div class="btns">
        <button id="modifyBtn">Modify</button>
        <button class="sell" id="cancelBtn">Cancel</button>
      </div>
      <div class="log" id="log"></div>
    </div>
  </section>

  <!-- Session stats -->
  <section class="panel">
    <h2>Market Snapshot &mdash; <span id="snapSymbolBadge" class="accent">AAPL</span></h2>
    <div class="body">
      <div class="kv" id="stats"></div>
      <h3 class="sec">5-Year Range &amp; Levels</h3>
      <div class="kv" id="yr5"></div>
      <h3 class="sec">Session</h3>
      <div class="kv" id="session"></div>
      <h3 class="sec">Feed</h3>
      <textarea id="feedText" rows="5" placeholder="ADD BUY LIMIT 100.00 25&#10;CANCEL 5&#10;MODIFY 3 50 100.50"></textarea>
      <div class="btns" style="margin-top:8px">
        <button id="feedBtn">Apply Feed</button>
        <button id="demoBtn">Load Demo</button>
      </div>
      <div class="btns" style="margin-top:8px">
        <button id="replayBtn">Verify Replay</button>
        <button id="resetBtn">Reset</button>
      </div>
      <h3 class="sec">Stress-Test Scenarios</h3>
      <div class="btns" style="display:flex;flex-direction:column;gap:6px">
        <button id="scenarioFlashCrash" class="sell" style="font-weight:600">⚡ Flash Crash &amp; Liquidity Drain</button>
        <button id="scenarioLayering" class="buy" style="font-weight:600">🛡️ Layering / Spoof Attack</button>
      </div>
    </div>
  </section>

  <!-- Adaptive market maker -->
  <section class="panel wide">
    <h2>Adaptive Market Maker &mdash; <span id="mmStockBadge" class="accent">AAPL (Apple Inc.)</span> <span class="tag" id="mmStatus">stopped</span></h2>
    <div class="body mm-wrap">
      <div class="mm-col">
        <div class="kv" id="mmStats"></div>
        <h3 class="sec">Equity curve</h3>
        <canvas id="mmChart"></canvas>
        <div class="muted" id="mmHint" style="margin-top:6px;font-size:11px">
          Quotes need a two-sided book. Load the demo, then start the agent.
        </div>
      </div>

      <div class="mm-col">
        <h3 class="sec" style="margin-top:0">Controls</h3>
        <div class="btns">
          <button class="buy" id="mmStart">Start</button>
          <button class="sell" id="mmStop">Stop</button>
          <button id="mmStep">Step</button>
          <button id="mmReset">Reset</button>
        </div>

        <h3 class="sec">Configuration</h3>
        <div class="cfg-grid" id="mmCfg">
          <label>Base size<input type="number" id="mmBase" step="1" min="1"></label>
          <label>Max quote<input type="number" id="mmMaxQty" step="1" min="1"></label>
          <label>Max inventory<input type="number" id="mmMaxInv" step="1" min="1"></label>
          <label>Gamma<input type="number" id="mmGamma" step="0.01" min="0"></label>
          <label>Min spread (t)<input type="number" id="mmMinSpr" step="0.1" min="0"></label>
          <label>Max spread (t)<input type="number" id="mmMaxSpr" step="0.1" min="0"></label>
          <label>Requote (ms)<input type="number" id="mmRequoteMs" step="50" min="50"></label>
          <label>Spoof score<input type="number" id="mmSpoofTh" step="1" min="0" max="100"></label>
          <label>Spoof action<select id="mmSpoofResp">
            <option value="PAUSE">Pause</option>
            <option value="WIDEN">Widen</option>
            <option value="REDUCE_SIZE">Reduce size</option>
          </select></label>
          <label>Max loss<input type="number" id="mmMaxLoss" step="10" min="0"></label>
          <label>Max drawdown<input type="number" id="mmMaxDD" step="10" min="0"></label>
          <label>Thin depth<input type="number" id="mmThin" step="1" min="0"></label>
          <label class="check"><input type="checkbox" id="mmFlatten"> Flatten on kill</label>
        </div>
        <div class="btns" style="margin-top:9px">
          <button class="primary" id="mmApply">Apply config</button>
        </div>
        <div class="log" id="mmLog"></div>
      </div>

      <div class="mm-col">
        <h3 class="sec" style="margin-top:0">Decisions</h3>
        <div class="log mm-decisions" id="mmDecisions">
          <div class="muted">no decisions yet</div>
        </div>
      </div>
    </div>
  </section>

  <!-- Execution Risk & Liquidity Advisor -->
  <section class="panel wide">
    <h2>Execution Safety &amp; Liquidity Advisor &mdash; <span id="advisorStockBadge" class="accent">AAPL (Apple Inc.)</span> <span class="tag" id="advisorRegimeTag">Analyzing...</span></h2>
    <div class="body mm-wrap">
      <div class="mm-col">
        <h3 class="sec" style="margin-top:0">Market Liquidity Assessment</h3>
        <div style="font-size:11px;color:var(--muted);margin-bottom:6px">Target Asset: <b id="advTargetStock" class="accent">AAPL &middot; Apple Inc.</b></div>
        <div id="advisorSummary" style="font-size:13px;font-weight:600;margin-bottom:6px">Loading liquidity assessment...</div>
        <div id="advisorGuidance" style="font-size:12px;color:var(--muted);margin-bottom:12px;line-height:1.4"></div>
        <div class="kv" id="advisorMetrics"></div>
      </div>
      <div class="mm-col">
        <h3 class="sec" style="margin-top:0">Pre-Trade Slippage Simulator</h3>
        <div style="font-size:11px;color:var(--muted);margin-bottom:6px">Simulating Order for: <b id="simTargetStock" class="accent">AAPL &middot; Apple Inc.</b></div>
        <div style="display:flex;gap:6px;align-items:center;margin-bottom:10px;flex-wrap:wrap">
          <select id="simSide" style="padding:5px 8px;font-size:12px;background:var(--input);border:1px solid var(--border);color:var(--text);border-radius:4px">
            <option value="BUY">BUY</option>
            <option value="SELL">SELL</option>
          </select>
          <input type="number" id="simQty" value="500" step="50" min="1" placeholder="Quantity" style="padding:5px 8px;width:90px;font-size:12px;background:var(--input);border:1px solid var(--border);color:var(--text);border-radius:4px">
          <button class="primary" id="simBtn" style="padding:5px 10px">Simulate Execution</button>
        </div>
        <div id="simResult" style="padding:10px;background:var(--panel2);border:1px solid var(--border);border-radius:8px;font-size:12px">
          <div style="color:var(--muted)">Enter order quantity and click <b>Simulate Execution</b> to evaluate expected slippage for this share.</div>
        </div>
      </div>
      <div class="mm-col">
        <h3 class="sec" style="margin-top:0">Smart Order Slicer (TWAP / Iceberg)</h3>
        <div style="font-size:11px;color:var(--muted);margin-bottom:6px">Execution Asset: <b id="slicerTargetStock" class="accent">AAPL &middot; Apple Inc.</b></div>
        <div style="display:flex;flex-direction:column;gap:6px;margin-bottom:8px">
          <div style="display:flex;gap:6px">
            <select id="slicerStrat" style="flex:1;padding:5px 6px;font-size:12px;background:var(--input);border:1px solid var(--border);color:var(--text);border-radius:4px">
              <option value="ICEBERG">Iceberg (Hidden Size)</option>
              <option value="TWAP">TWAP (Time Sliced)</option>
              <option value="ADAPTIVE">Adaptive (Depth Guard)</option>
            </select>
            <select id="slicerSide" style="width:70px;padding:5px 6px;font-size:12px;background:var(--input);border:1px solid var(--border);color:var(--text);border-radius:4px">
              <option value="BUY">BUY</option>
              <option value="SELL">SELL</option>
            </select>
          </div>
          <div style="display:flex;gap:6px">
            <input type="number" id="slicerTotalQty" value="1500" step="100" placeholder="Total Qty" style="flex:1;padding:5px 6px;font-size:12px;background:var(--input);border:1px solid var(--border);color:var(--text);border-radius:4px">
            <input type="number" id="slicerSliceQty" value="100" step="10" placeholder="Slice Qty" style="flex:1;padding:5px 6px;font-size:12px;background:var(--input);border:1px solid var(--border);color:var(--text);border-radius:4px">
          </div>
          <button class="primary" id="slicerLaunchBtn" style="padding:6px">Launch Algorithmic Slicer</button>
        </div>
        <div id="slicerOrders" style="max-height:160px;overflow-y:auto;font-size:12px">
          <div class="muted">no active parent sliced orders</div>
        </div>
      </div>
    </div>
  </section>

  <!-- Tabbed data -->
  <section class="panel wide">
    <div class="tabs" id="tabs">
      <button class="active" data-tab="trades">Trades</button>
      <button data-tab="orders">Orders</button>
      <button data-tab="events">Events</button>
      <button data-tab="analytics">Analytics</button>
      <button data-tab="micro">Microstructure</button>
      <button data-tab="anomaly">Anomaly</button>
    </div>
    <div class="tabbody" id="tabbody"></div>
  </section>
</main>

<script>
const API = "";
let S = null, MM = null;
let side = "BUY", type = "LIMIT", tab = "trades";
let tickBusy = false, mmBusy = false, mmConfigLoaded = false;
let currentSymbol = "AAPL";
const WATCH = [
  {sym:"AAPL", name:"Apple Inc.", base:175.42},
  {sym:"AXP", name:"American Express", base:228.16},
  {sym:"NDIA", name:"NDIA ETF", base:45.82},
  {sym:"MSFT", name:"Microsoft", base:417.93},
  {sym:"TSLA", name:"Tesla", base:248.42},
  {sym:"AMZN", name:"Amazon", base:186.22},
  {sym:"JPM", name:"JPMorgan Chase", base:198.74},
  {sym:"GOOGL", name:"Alphabet", base:174.86}
];
let watchState = WATCH.map(w => ({
  sym:w.sym, name:w.name, price: 0, prev:0, chg:0, chgPct:0, vol:0, hist:[], year5:{high:0,low:0,open:0,close:0}, range:[], ma50:[], ma200:[]
}));

const $ = id => document.getElementById(id);
const fmt = (n, d = 2) => (n === null || n === undefined || Number.isNaN(n)) ? "\u2014"
  : Number(n).toLocaleString(undefined, {minimumFractionDigits:d, maximumFractionDigits:d});
const esc = s => String(s ?? "").replace(/[&<>]/g, c => ({"&":"&amp;","<":"&lt;",">":"&gt;"}[c]));

function getStockInfo(sym) {
  return WATCH.find(w => w.sym === sym) || {sym: sym, name: sym, base: 100.00};
}

function updateStockLabels(sym) {
  const stock = getStockInfo(sym);
  const fullName = stock.sym + " (" + stock.name + ")";
  const labelText = stock.sym + " \u00B7 " + stock.name;
  if ($("hdSymbol")) $("hdSymbol").textContent = stock.sym;
  if ($("hdName")) $("hdName").textContent = stock.name;
  if ($("ticketHeaderStock")) $("ticketHeaderStock").textContent = fullName;
  if ($("ticketStockSelect") && $("ticketStockSelect").value !== sym) {
    $("ticketStockSelect").value = sym;
  }
  if ($("placeBtn")) {
    $("placeBtn").textContent = "Place " + side + " Order for " + stock.sym;
  }
  if ($("advisorStockBadge")) $("advisorStockBadge").textContent = fullName;
  if ($("advTargetStock")) $("advTargetStock").textContent = labelText;
  if ($("simTargetStock")) $("simTargetStock").textContent = labelText;
  if ($("slicerTargetStock")) $("slicerTargetStock").textContent = labelText;
  if ($("depthSymbolBadge")) $("depthSymbolBadge").textContent = fullName;
  if ($("snapSymbolBadge")) $("snapSymbolBadge").textContent = stock.sym;
  if ($("mmStockBadge")) $("mmStockBadge").textContent = fullName;
}

function populateStockSelector() {
  const sel = $("ticketStockSelect");
  if (!sel) return;
  sel.innerHTML = WATCH.map(w =>
    `<option value="${esc(w.sym)}">${esc(w.sym)} &mdash; ${esc(w.name)} ($${w.base.toFixed(2)})</option>`
  ).join("");
  sel.value = currentSymbol;
  sel.onchange = () => selectStock(sel.value, true);
}

async function selectStock(sym, seedDepth = true) {
  currentSymbol = sym;
  const stock = getStockInfo(sym);
  updateStockLabels(sym);

  const box = $("watchlist");
  if (box) {
    box.querySelectorAll('.watch-item').forEach(x => {
      if (x.getAttribute('data-sym') === sym) x.classList.add('active');
      else x.classList.remove('active');
    });
  }

  const w = watchState.find(x => x.sym === sym);
  const baseP = (w && w.price) ? w.price : stock.base;
  if ($("inPrice")) $("inPrice").value = baseP.toFixed(2);

  try {
    await post("/api/reset", {symbol: sym, tick: 0.01});
    if (seedDepth) {
      const p = Math.round(baseP * 100) / 100;
      const qtys = [25, 50, 100, 200, 350, 500, 800, 1200, 1800, 2500];
      const lines = [];
      for (let i = 0; i < 10; ++i) {
        const askP = (p + 0.02 * (i + 1)).toFixed(2);
        const bidP = (p - 0.02 * (i + 1)).toFixed(2);
        lines.push(`ADD SELL LIMIT ${askP} ${qtys[i]} ${201 + i}`);
        lines.push(`ADD BUY LIMIT ${bidP} ${qtys[i]} ${101 + i}`);
      }
      await post("/api/feed", {text: lines.join("\n")});
    }
    await tick();
  } catch (e) {
    console.error("Stock switch error:", e);
  }

  if (w && w.year5 && $("historyPanel")) {
    $("histSym").textContent = w.sym + ' - ' + w.name;
    $("histHigh").textContent = '$' + fmt(w.year5.high);
    $("histLow").textContent = '$' + fmt(w.year5.low);
    $("histOpen").textContent = '$' + fmt(w.year5.open);
    $("histClose").textContent = '$' + fmt(w.year5.close);
    $("histMA50").textContent = '$' + fmt(w.year5.ma50);
    $("histMA200").textContent = '$' + fmt(w.year5.ma200);
    drawHistory(w);
    $("historyPanel").style.display = 'block';
  }
}

function initTheme(){
  const t = localStorage.getItem('ob_theme') || 'dark';
  document.documentElement.setAttribute('data-theme', t === 'light' ? 'light' : 'dark');
}
initTheme();
$("themeBtn").onclick = () => {
  const cur = document.documentElement.getAttribute('data-theme') || 'dark';
  const next = cur === 'light' ? 'dark' : 'light';
  document.documentElement.setAttribute('data-theme', next);
  localStorage.setItem('ob_theme', next);
};

function genHistory5(base){
  const days=1260;
  let price = base * (0.7 + Math.random()*0.2);
  const hist=[];
  for(let i=days;i>=0;i--){
    const trend = (base - price)/(days||1)*0.01;
    price = Math.max(base*0.4, price * (1 + trend + (Math.random()-0.5)*0.025));
    hist.push(price);
  }
  let high=-Infinity, low=Infinity;
  for(let v of hist){ if(v>high) high=v; if(v<low) low=v; }
  const ma50 = hist.slice(-50).reduce((a,b)=>a+b,0)/50;
  const ma200 = hist.slice(-200).reduce((a,b)=>a+b,0)/200;
  return {series:hist, high, low, open:hist[0], close:hist[hist.length-1], ma50, ma200};
}
function seedWatch(){
  watchState = WATCH.map((w,i)=>{
    const h5 = genHistory5(w.base);
    const p = h5.close * (1 + (Math.random()-0.5)*0.003);
    const prev = h5.close;
    return {sym:w.sym, name:w.name, price:p, prev, chg:p-prev, chgPct:prev?(p-prev)/prev*100:0, vol: Math.floor(2e6 + Math.random()*12e6), hist:Array.from({length:40},(_,j)=> p + (Math.random()-0.5)*1.2 - (j-20)*0.005), year5:{high:h5.high,low:h5.low,open:h5.open,close:h5.close,ma50:h5.ma50,ma200:h5.ma200}, range:h5.series};
  });
  renderWatch();
}
setInterval(()=>{
  watchState = watchState.map(w=>{
    const drift = (Math.random()-0.5)*0.8;
    const price = Math.max(1, w.price + drift*0.01);
    const chg = price - w.prev;
    const chgPct = w.prev ? (chg/w.prev)*100 : 0;
    const vol = w.vol + Math.floor((Math.random()-0.5)*20000);
    const hist = [...w.hist.slice(1), price];
    return {...w, price, chg, chgPct, vol, hist};
  });
  renderWatch();
}, 1500);
seedWatch();

async function api(path, opts) {
  const r = await fetch(API + path, opts);
  if (!r.ok) {
    let detail = "";
    try { const j = await r.json(); detail = j.error || ""; } catch (_) {}
    throw new Error(path + " -> " + r.status + (detail ? ": " + detail : ""));
  }
  return r.json();
}
const post = (path, body) => api(path, {
  method: "POST", headers: {"Content-Type": "application/json"}, body: JSON.stringify(body)
});

function log(html, cls) {
  const box = $("log");
  const d = document.createElement("div");
  if (cls) d.className = cls;
  d.innerHTML = html;
  box.prepend(d);
  while (box.childElementCount > 40) box.removeChild(box.lastChild);
}

/* ---- rendering ---- */
function renderState(st) {
  S = st;
  currentSymbol = st.symbol || currentSymbol;
  updateStockLabels(currentSymbol);
  $("hdSeq").textContent = st.seq;
  renderLadder(st);
  renderWatch();
  const w = watchState.find(x=>x.sym===currentSymbol);
  if(w && w.year5){
    const y = w.year5;
    $("yr5").innerHTML = [
      ["5Y High", y.high, "green"],
      ["5Y Low", y.low, "red"],
      ["5Y Open", y.open],
      ["5Y Close", y.close],
      ["50-Day MA", y.ma50, "amber"],
      ["200-Day MA", y.ma200, "accent"]
    ].map(([k,v,c])=>`<div class="k">${k}</div><div class="v ${c||""}">$${fmt(v)}</div>`).join('');
    if($("historyPanel")){
      $("histSym").textContent = w.sym + ' - ' + w.name;
      $("histHigh").textContent = '$' + fmt(y.high);
      $("histLow").textContent = '$' + fmt(y.low);
      $("histOpen").textContent = '$' + fmt(y.open);
      $("histClose").textContent = '$' + fmt(y.close);
      $("histMA50").textContent = '$' + fmt(y.ma50);
      $("histMA200").textContent = '$' + fmt(y.ma200);
      drawHistory(w);
      $("historyPanel").style.display = 'block';
    }
  } else if($("yr5")) {
    $("yr5").innerHTML = '<div class="k">Range</div><div class="v muted">-</div>';
    if($("historyPanel")) $("historyPanel").style.display = 'none';
  }

  const rows = [
    ["Best bid", st.best_bid, "green"],
    ["Best ask", st.best_ask, "red"],
    ["Mid", st.mid, "accent"],
    ["Spread", st.spread, "amber"],
    ["Bid levels", st.bid_levels],
    ["Ask levels", st.ask_levels],
    ["Total orders", st.total_orders],
    ["Traded volume", st.total_volume],
    ["Notional", st.total_notional],
  ];
  $("stats").innerHTML = rows.map(([k, v, c]) =>
    `<div class="k">${k}</div><div class="v ${c||""}">${
      typeof v === "number" && (k === "Traded volume" || k.includes("orders") ||
        k.includes("levels")) ? v.toLocaleString() : fmt(v)}</div>`).join("")
    + `<div class="k">Invariants</div><div class="v ${st.valid?"green":"red"}">${
        st.valid ? "OK" : "VIOLATED"}</div>`;

  const s = (S.symbol ? null : null);
  $("session").innerHTML = `
    <div class="k">Tick size</div><div class="v">${st.tick}</div>
    <div class="k">Sequence</div><div class="v">${st.seq}</div>
    <div class="k">Engine</div><div class="v mute muted">C++17 price-time</div>`;
}

function drawHistory(w){
  const cv = $("histChart");
  if(!cv || !w || !w.range) return;
  const dpr = window.devicePixelRatio||1;
  const W = cv.clientWidth, H = cv.clientHeight||200;
  cv.width = W*dpr; cv.height = H*dpr;
  const g = cv.getContext('2d');
  g.scale(dpr,dpr);
  g.clearRect(0,0,W,H);
  const data = w.range;
  const step = Math.max(1, Math.floor(data.length/200));
  const pts = [];
  for(let i=0;i<data.length;i+=step) pts.push(data[i]);
  if(pts.length<2) return;
  let lo = Math.min(...pts), hi = Math.max(...pts);
  const pad = (hi-lo)*0.08||1; lo-=pad; hi+=pad;
  const X = i=> 40 + i*(W-60)/(pts.length-1);
  const Y = v=> H-30 - (v-lo)/(hi-lo)*(H-60);
  const cs = getComputedStyle(document.documentElement);
  g.strokeStyle = cs.getPropertyValue('--gridLine')||'#24344f'; g.lineWidth=1;
  for(let k=0;k<=4;k++){ const v=lo+(hi-lo)*k/4; const yy=Y(v); g.beginPath(); g.moveTo(40,yy); g.lineTo(W-10,yy); g.stroke(); g.fillStyle=cs.getPropertyValue('--muted')||'#7d8798'; g.font='10px monospace'; g.fillText('$'+v.toFixed(0),4,yy+3); }
  g.strokeStyle = cs.getPropertyValue('--accent')||'#4d9fff'; g.lineWidth=1.8; g.beginPath();
  pts.forEach((v,i)=>{ const x=X(i),y=Y(v); if(i===0) g.moveTo(x,y); else g.lineTo(x,y); });
  g.stroke();
  g.fillStyle = cs.getPropertyValue('--muted')||'#7d8798'; g.font='10px monospace';
  g.fillText('5Y Range', 40, 16);
}
function renderWatch(){
  const box = $("watchlist");
  if(!box) return;
  box.innerHTML = watchState.map(w=>{
    const up = w.chg >= 0;
    const cls = up ? 'up' : 'down';
    const sign = up ? '+' : '';
    const minv = Math.min(...w.hist), maxv = Math.max(...w.hist);
    const pts = w.hist.map((v,i)=>{
      const x = (i/(w.hist.length-1))*68;
      const y = maxv===minv ? 11 : 22 - ((v-minv)/(maxv-minv))*18;
      return `${x},${y}`;
    }).join(' ');
    const spark = `<svg class="spark" viewBox="0 0 70 22"><polyline points="${pts}" fill="none" stroke="${up?'var(--green)':'var(--red)'}" stroke-width="1.5"/></svg>`;
    const active = w.sym === currentSymbol ? ' active' : '';
    return `<div class="watch-item${active}" data-sym="${esc(w.sym)}">
      <div class="w-sym">${esc(w.sym)}<div class="muted" style="font-size:11px;font-weight:400">${esc(w.name)}</div></div>
      <div class="w-price">$${fmt(w.price)}</div>
      <div class="w-chg ${cls}">${sign}${fmt(w.chg,2)}</div>
      <div class="w-chg ${cls}">${sign}${fmt(w.chgPct,2)}%</div>
      <div class="w-vol">${(w.vol/1e6).toFixed(2)}M</div>
      <div>${spark}</div>
    </div>`;
  }).join('');
  box.querySelectorAll('.watch-item').forEach(el=>{
    el.onclick = ()=>{
      const sym = el.getAttribute('data-sym');
      selectStock(sym, true);
    };
  });
  const w0 = watchState.find(x=>x.sym===currentSymbol) || watchState[0];
  if(w0 && w0.year5 && $("historyPanel")){
    $("histSym").textContent = w0.sym + ' - ' + w0.name;
    $("histHigh").textContent = '$' + fmt(w0.year5.high);
    $("histLow").textContent = '$' + fmt(w0.year5.low);
    $("histOpen").textContent = '$' + fmt(w0.year5.open);
    $("histClose").textContent = '$' + fmt(w0.year5.close);
    $("histMA50").textContent = '$' + fmt(w0.year5.ma50);
    $("histMA200").textContent = '$' + fmt(w0.year5.ma200);
    drawHistory(w0);
    $("historyPanel").style.display = 'block';
  }
}

function drawDepthMountainChart(st) {
  const cv = $("depthMountainChart");
  if (!cv) return;
  const dpr = window.devicePixelRatio || 1;
  const w = cv.clientWidth, h = cv.clientHeight;
  cv.width = w * dpr; cv.height = h * dpr;
  const g = cv.getContext("2d");
  g.scale(dpr, dpr);
  g.clearRect(0, 0, w, h);

  if (!st.bids.length && !st.asks.length) {
    g.fillStyle = "#7d8798"; g.font = "11px monospace";
    g.fillText("depth chart builds as orders rest", 12, h / 2);
    return;
  }

  let cumBid = 0;
  const bidPts = [];
  for (const b of st.bids) {
    cumBid += b.qty;
    bidPts.push({price: b.price, cum: cumBid});
  }

  let cumAsk = 0;
  const askPts = [];
  for (const a of st.asks) {
    cumAsk += a.qty;
    askPts.push({price: a.price, cum: cumAsk});
  }

  const maxCum = Math.max(1, cumBid, cumAsk);
  const midX = w / 2;

  if (bidPts.length) {
    g.beginPath();
    g.moveTo(midX, h - 16);
    bidPts.forEach((p, i) => {
      const x = midX - ((i + 1) / bidPts.length) * (midX - 10);
      const y = h - 16 - (p.cum / maxCum) * (h - 32);
      g.lineTo(x, y);
    });
    const lastX = midX - (midX - 10);
    g.lineTo(lastX, h - 16);
    g.closePath();
    const gradB = g.createLinearGradient(0, 0, 0, h);
    gradB.addColorStop(0, "rgba(38,194,129,0.4)");
    gradB.addColorStop(1, "rgba(38,194,129,0.05)");
    g.fillStyle = gradB;
    g.fill();
    g.strokeStyle = "#26c281";
    g.lineWidth = 1.5;
    g.stroke();
  }

  if (askPts.length) {
    g.beginPath();
    g.moveTo(midX, h - 16);
    askPts.forEach((p, i) => {
      const x = midX + ((i + 1) / askPts.length) * (midX - 10);
      const y = h - 16 - (p.cum / maxCum) * (h - 32);
      g.lineTo(x, y);
    });
    const lastX = midX + (midX - 10);
    g.lineTo(lastX, h - 16);
    g.closePath();
    const gradA = g.createLinearGradient(0, 0, 0, h);
    gradA.addColorStop(0, "rgba(255,92,108,0.4)");
    gradA.addColorStop(1, "rgba(255,92,108,0.05)");
    g.fillStyle = gradA;
    g.fill();
    g.strokeStyle = "#ff5c6c";
    g.lineWidth = 1.5;
    g.stroke();
  }

  g.fillStyle = "#7d8798"; g.font = "10px monospace";
  g.fillText(currentSymbol + " Bids (" + cumBid.toLocaleString() + ")", 10, 12);
  g.fillText(currentSymbol + " Asks (" + cumAsk.toLocaleString() + ")", w - 140, 12);
  g.fillStyle = "#4d9fff";
  g.fillText(currentSymbol + " Mid " + (st.mid ? "$" + fmt(st.mid) : "--"), midX - 35, h - 4);
}

function renderLadder(st) {
  drawDepthMountainChart(st);
  const maxQ = Math.max(1, ...st.bids.map(l => l.qty), ...st.asks.map(l => l.qty));
  const askRows = [...st.asks].reverse();   // best ask nearest the mid
  let html = "";
  for (const l of askRows) {
    const w = (l.qty / maxQ * 100);
    html += `<div class="lrow"><span class="px red">${fmt(l.price)}</span>
      <span class="qty">${l.qty.toLocaleString()}</span>
      <span class="cnt">${l.count}</span>
      <span class="bar ask" style="width:${w}%;left:auto;right:0"></span></div>`;
  }
  html += `<div class="midrow"><span class="muted">spread <b class="amber">${fmt(st.spread)}</b></span>
    <span class="muted"><b class="accent">${esc(currentSymbol)}</b> mid <b class="accent">$${fmt(st.mid)}</b></span></div>`;
  for (const l of st.bids) {
    const w = (l.qty / maxQ * 100);
    html += `<div class="lrow"><span class="px green">${fmt(l.price)}</span>
      <span class="qty">${l.qty.toLocaleString()}</span>
      <span class="cnt">${l.count}</span>
      <span class="bar bid" style="width:${w}%;left:auto;right:0"></span></div>`;
  }
  $("ladder").innerHTML = html || `<div class="empty">book is empty</div>`;
}

function mmLog(html) {
  const box = $("mmLog");
  const d = document.createElement("div");
  d.innerHTML = html;
  box.prepend(d);
  while (box.childElementCount > 24) box.removeChild(box.lastChild);
}

function syncMMConfig(c) {
  const active = document.activeElement;
  if (mmConfigLoaded && active && active.closest && active.closest("#mmCfg")) return;
  $("mmBase").value = c.base_size;
  $("mmMaxQty").value = c.max_quote_size;
  $("mmMaxInv").value = c.max_inventory;
  $("mmGamma").value = c.gamma;
  $("mmMinSpr").value = c.min_spread_ticks;
  $("mmMaxSpr").value = c.max_spread_ticks;
  $("mmRequoteMs").value = Math.round(c.requote_interval_us / 1000);
  $("mmSpoofTh").value = c.spoof_threshold;
  $("mmSpoofResp").value = c.spoof_response;
  $("mmMaxLoss").value = c.max_loss;
  $("mmMaxDD").value = c.max_drawdown;
  $("mmThin").value = c.thin_depth_threshold;
  $("mmFlatten").checked = !!c.flatten_on_kill;
  mmConfigLoaded = true;
}

const pct = v => (v === null || v === undefined) ? "\u2014" : fmt(Number(v) * 100, 1) + "%";
const pnlClass = v => Number(v) > 0 ? "green" : Number(v) < 0 ? "red" : "";

function renderMM(m) {
  if (!m) return;
  MM = m;
  const killed = !!m.killed, running = !!m.running;
  const label = killed ? "killed" : running ? (m.has_bid || m.has_ask ? "quoting" : "starting") : "stopped";
  const status = $("mmStatus");
  status.textContent = label;
  status.className = "tag " + (killed ? "red" : running ? "green" : "amber");

  $("mmStart").disabled = running || killed;
  $("mmStop").disabled = !running;
  $("mmStep").disabled = !running || killed;
  $("mmReset").disabled = false;

  const rows = [
    ["Bid", m.bid, "green"], ["Ask", m.ask, "red"],
    ["Spread", m.spread, "amber"], ["Mid", m.mid, "accent"],
    ["Sigma", m.sigma, ""],
    ["Inventory", m.inventory, m.inventory > 0 ? "green" : m.inventory < 0 ? "red" : ""],
    ["Equity", m.equity, pnlClass(m.equity)],
    ["Realized PnL", m.realized_pnl, pnlClass(m.realized_pnl)],
    ["Unrealized PnL", m.unrealized_pnl, pnlClass(m.unrealized_pnl)],
    ["Spread capture", m.spread_capture_pnl, pnlClass(m.spread_capture_pnl)],
    ["Inventory PnL", m.inventory_pnl, pnlClass(m.inventory_pnl)],
    ["Fills", m.fill_count, ""], ["Filled qty", m.filled_qty, ""],
    ["Fill rate", pct(m.fill_rate), ""], ["Quote uptime", pct(m.quote_uptime), ""],
    ["Order / trade", fmt(m.order_to_trade_ratio, 2), ""],
    ["Risk blocks", m.risk_blocks, m.risk_blocks ? "amber" : ""],
    ["Spoof decisions", m.spoof_decisions, m.spoof_decisions ? "amber" : ""],
    ["Max drawdown", m.max_drawdown, m.max_drawdown ? "red" : ""],
    ["Peak equity", m.peak_equity, ""],
  ];
  $("mmStats").innerHTML = rows.map(([k, v, c]) => {
    let text = fmt(v);
    if (k === "Inventory" || k === "Fills" || k === "Filled qty" ||
        k === "Risk blocks" || k === "Spoof decisions") text = Number(v).toLocaleString();
    return `<div class="k">${k}</div><div class="v ${c || ""}">${text}</div>`;
  }).join("");

  const hint = killed
    ? "Kill switch tripped. Reset the agent to clear it."
    : !running
      ? "Stopped. Start the agent to post a two-sided quote."
      : (!m.has_bid && !m.has_ask)
        ? "Waiting for a two-sided book. Load the demo, then start again."
        : "Quotes are live. Use market orders to trade against them.";
  $("mmHint").textContent = hint;

  syncMMConfig(m.config);
  drawMMChart(m.inventory_history || []);

  const ds = (m.decisions || []).slice().reverse();
  $("mmDecisions").innerHTML = ds.length
    ? ds.map(d => {
        const cls = d.action === "kill" || d.action === "pause" ? "red"
          : d.action === "recover" ? "green" : "amber";
        return `<div class="mm-dec">
          <span class="t">${fmt(Number(d.ts_us) / 1e6, 1)}s</span>
          <span class="a ${cls}">${esc(d.action)}</span>
          <span class="d">${esc(d.side)} ${esc(d.detail)}</span>
        </div>`;
      }).join("")
    : `<div class="muted">no decisions yet</div>`;
}

function drawMMChart(history) {
  const cv = $("mmChart");
  if (!cv) return;
  const dpr = window.devicePixelRatio || 1;
  const w = cv.clientWidth, h = cv.clientHeight;
  cv.width = w * dpr; cv.height = h * dpr;
  const g = cv.getContext("2d");
  g.scale(dpr, dpr);
  g.clearRect(0, 0, w, h);

  const pts = history.filter(p => Number.isFinite(Number(p.equity)));
  if (pts.length < 2) {
    g.fillStyle = "#7d8798"; g.font = "12px monospace";
    g.fillText("equity history builds as the agent quotes", 12, h / 2);
    return;
  }
  const vals = pts.map(p => Number(p.equity));
  let lo = Math.min(...vals), hi = Math.max(...vals);
  const pad = (hi - lo) * 0.12 || 1; lo -= pad; hi += pad;
  const X = i => 8 + i * (w - 16) / (pts.length - 1);
  const Y = v => h - 8 - (v - lo) / (hi - lo) * (h - 16);
  g.strokeStyle = "#26c281"; g.lineWidth = 1.6; g.beginPath();
  pts.forEach((p, i) => {
    const x = X(i), y = Y(Number(p.equity));
    if (i === 0) g.moveTo(x, y); else g.lineTo(x, y);
  });
  g.stroke();
  const last = vals[vals.length - 1];
  g.fillStyle = last >= 0 ? "#26c281" : "#ff5c6c";
  g.font = "11px monospace";
  g.fillText("equity " + fmt(last), 12, 14);
}

function table(headers, rows) {
  if (!rows.length) return `<div class="empty">no rows yet</div>`;
  return `<table><thead><tr>${headers.map(h => `<th>${h}</th>`).join("")}</tr></thead>
    <tbody>${rows.map(r => `<tr>${r.map(c => `<td>${c}</td>`).join("")}</tr>`).join("")}</tbody></table>`;
}

async function renderTab() {
  const b = $("tabbody");
  b.innerHTML = `<div class="empty">loading&hellip;</div>`;
  try {
    if (tab === "trades") {
      const {trades} = await api("/api/trades");
      b.innerHTML = table(["id","seq","price","qty","side","aggressor","passive",""],
        trades.slice().reverse().map(t => [
          t.trade_id, t.seq, fmt(t.price), t.qty.toLocaleString(),
          `<span class="${t.side==="BUY"?"green":"red"}">${t.side}</span>`,
          t.aggressor_id, t.passive_id,
          t.from_print ? `<span class="tag">print</span>` : ""
        ]));
    } else if (tab === "orders") {
      const {orders} = await api("/api/orders");
      b.innerHTML = table(["id","side","type","status","price","qty","filled","remaining"],
        orders.map(o => [
          o.id, `<span class="${o.side==="BUY"?"green":"red"}">${o.side}</span>`,
          o.order_type, `<span class="tag">${o.status}</span>`, fmt(o.price),
          o.qty.toLocaleString(), o.filled_qty.toLocaleString(), o.remaining.toLocaleString()
        ]));
    } else if (tab === "events") {
      const {events} = await api("/api/events");
      b.innerHTML = table(["seq","type","id","side","px","qty","filled","leaves","status","note"],
        events.slice().reverse().map(e => [
          e.seq, e.type, e.order_id,
          `<span class="${e.side==="BUY"?"green":"red"}">${e.side}</span>`,
          e.type==="MODIFY"? "&mdash;":fmt(e.price), e.requested_qty.toLocaleString(),
          e.filled_qty.toLocaleString(), e.leaves_qty.toLocaleString(),
          `<span class="tag ${e.applied?"":"red"}">${e.status}</span>`,
          e.reject ? `<span class="red">${esc(e.reject)}</span>` : '<span class="muted">&#10003;</span>'
        ]));
    } else if (tab === "analytics") {
      const {analytics:a} = await api("/api/analytics");
      const kv = [
        ["Lines parsed", a.lines_parsed], ["Malformed", a.lines_malformed],
        ["Ignored", a.lines_ignored],
        ["Adds accepted", a.adds_accepted], ["Adds rejected", a.adds_rejected],
        ["Cancels ok", a.cancel_ok], ["Cancels refused", a.cancel_refused],
        ["Modifies ok", a.modify_ok], ["Modifies refused", a.modify_refused],
        ["Engine trades", a.trades], ["Trade prints", a.trade_prints],
        ["Volume", a.total_volume], ["Notional", fmt(a.total_notional)],
        ["Buy volume", a.buy_volume], ["Sell volume", a.sell_volume],
        ["High", fmt(a.high)], ["Low", fmt(a.low)], ["VWAP", fmt(a.vwap)],
        ["Fill rate", fmt(a.fill_rate*100)+"%"], ["Cancel rate", fmt(a.cancel_rate*100)+"%"],
        ["Largest trade", a.largest_trade],
        ["Snapshots", a.snapshots], ["Mean spread", fmt(a.mean_spread)],
      ];
      b.innerHTML = `<div class="body"><div class="kv">${kv.map(([k,v])=>{
        const num = typeof v === "number";
        return `<div class="k">${k}</div><div class="v">${num? v.toLocaleString(): v}</div>`;
      }).join("")}</div></div>`;
    } else if (tab === "micro") {
      const {microstructure:m} = await api("/api/microstructure");
      const kv = [
        ["Best bid", fmt(m.best_bid)], ["Best ask", fmt(m.best_ask)],
        ["Mid", fmt(m.mid_price)], ["Spread", fmt(m.spread)],
        ["Bid depth", m.bid_depth], ["Ask depth", m.ask_depth],
        ["Depth imbalance", fmt(m.depth_imbalance,3)],
        ["Liquidity imbalance", fmt(m.liquidity_imbalance,3)],
        ["OFI", fmt(m.ofi,1)], ["OFI norm", fmt(m.ofi_normalized,2)],
        ["VPIN", fmt(m.vpin,4)], ["VPIN buckets", m.vpin_buckets],
        ["Realized vol", fmt(m.realized_vol,5)], ["EWMA vol", fmt(m.ewma_vol,5)],
        ["Trade intensity", fmt(m.trade_intensity,3)+"/s"],
        ["Order arrival", fmt(m.order_arrival_rate,3)+"/s"],
        ["Cancel rate", fmt(m.cancel_rate*100)+"%"],
        ["Observations", m.observations], ["Elapsed", fmt(m.elapsed_seconds,1)+"s"],
      ];
      b.innerHTML = `<div class="body">
        <canvas id="chart"></canvas>
        <h3 class="sec">Metrics</h3>
        <div class="kv">${kv.map(([k,v])=>`<div class="k">${k}</div><div class="v">${v}</div>`).join("")}</div>
      </div>`;
      drawChart(m.series || []);
    } else if (tab === "anomaly") {
      const {anomaly:a} = await api("/api/anomaly");
      const counters = [
        ["Orders seen", a.orders_seen], ["Large orders", a.orders_large],
        ["Rapid cancels", a.rapid_cancels], ["Alerts", a.alerts_raised],
        ["Cancel/place", fmt(a.cancel_to_placement_ratio*100)+"%"],
        ["Mean lifetime", fmt(a.mean_order_lifetime_us/1000,1)+"ms"],
      ];
      let html = `<div class="body"><div class="kv">${counters.map(([k,v])=>
        `<div class="k">${k}</div><div class="v">${v}</div>`).join("")}</div>`;
      if (!a.alerts.length) {
        html += `<div class="empty">no alerts &mdash; nothing has tripped the rules</div>`;
      } else {
        html += `<h3 class="sec">Alerts (${a.alerts.length})</h3>`;
        for (const al of a.alerts.slice().reverse()) {
          html += `<div class="alert"><div class="head">
            <span>order <b>#${al.order_id}</b> &middot; seq ${al.seq}
              ${al.pattern?'<span class="tag amber">pattern</span>':''}</span>
            <span class="score">${fmt(al.score,0)}</span></div>
            <div class="muted" style="margin-bottom:6px">${esc(al.summary)}</div>
            ${al.signals.map(s => `<div class="sig">
              <span>${esc(s.name)}</span><span class="w">${fmt(s.weight,1)}</span>
              <span class="muted">${esc(s.detail)}${s.context?' <i>(context)</i>':''}</span>
            </div>`).join("")}
          </div>`;
        }
      }
      html += `</div>`;
      b.innerHTML = html;
    }
  } catch (e) {
    b.innerHTML = `<div class="empty red">${esc(e.message)}</div>`;
  }
}

function drawChart(series) {
  const cv = $("chart");
  if (!cv) return;
  const dpr = window.devicePixelRatio || 1;
  const w = cv.clientWidth, h = cv.clientHeight;
  cv.width = w * dpr; cv.height = h * dpr;
  const g = cv.getContext("2d");
  g.scale(dpr, dpr);
  g.clearRect(0, 0, w, h);

  const pts = series.filter(p => p.mid !== null);
  if (pts.length < 2) {
    g.fillStyle = "#7d8798"; g.font = "12px monospace";
    g.fillText("not enough two-sided observations yet", 12, h/2);
    return;
  }
  const vals = pts.flatMap(p => [p.mid, p.best_bid, p.best_ask]).filter(v => v !== null);
  let lo = Math.min(...vals), hi = Math.max(...vals);
  const pad = (hi - lo) * 0.1 || 1; lo -= pad; hi += pad;
  const X = i => 8 + i * (w - 16) / (pts.length - 1);
  const Y = v => h - 8 - (v - lo) / (hi - lo) * (h - 16);
  const line = (key, color) => {
    g.strokeStyle = color; g.lineWidth = 1.5; g.beginPath();
    let first = true;
    pts.forEach((p, i) => {
      if (p[key] === null) return;
      const x = X(i), y = Y(p[key]);
      if (first) { g.moveTo(x, y); first = false; } else g.lineTo(x, y);
    });
    g.stroke();
  };
  line("best_bid", "#26c281");
  line("best_ask", "#ff5c6c");
  line("mid", "#4d9fff");
  g.fillStyle = "#7d8798"; g.font = "11px monospace";
  g.fillText("mid " + fmt(pts[pts.length-1].mid), 12, 14);
}

/* ---- actions ---- */
async function placeOrder() {
  const body = {
    side, type, qty: Number($("inQty").value),
    price: Number($("inPrice").value), id: Number($("inId").value || 0)
  };
  try {
    const r = await post("/api/order", body);
    reportOutcome(r.outcomes[0]);
    renderState(r.state); refreshTabSoon();
  } catch (e) { log(`<span class="red">${esc(e.message)}</span>`); }
}
async function cancelOrder() {
  const id = Number($("mId").value || 0);
  if (!id) return log(`<span class="red">enter an order id to cancel</span>`);
  try {
    const r = await post("/api/cancel", {id});
    reportOutcome(r.outcomes[0]); renderState(r.state); refreshTabSoon();
  } catch (e) { log(`<span class="red">${esc(e.message)}</span>`); }
}
async function modifyOrder() {
  const id = Number($("mId").value || 0);
  const qty = Number($("mQty").value || 0);
  if (!id) return log(`<span class="red">enter an order id to modify</span>`);
  if (!qty || qty <= 0) return log(`<span class="red">enter a new qty > 0</span>`);
  const body = {id, qty};
  if ($("mPrice").value && $("mPrice").value.trim() !== '') body.price = Number($("mPrice").value);
  try {
    const r = await post("/api/modify", body);
    reportOutcome(r.outcomes[0]); renderState(r.state); refreshTabSoon();
  } catch (e) { log(`<span class="red">${esc(e.message)}</span>`); }
}
function reportOutcome(o) {
  if (!o) return;
  if (o.ignored) return log(`<span class="muted">ignored: ${esc(o.error)}</span>`);
  if (!o.parsed) return log(`<span class="red">malformed: ${esc(o.error)}</span>`);
  const cls = o.applied ? "green" : "red";
  const tail = o.applied ? "" : ` <span class="red">${esc(o.error)}</span>`;
  const filled = o.filled_qty ? ` filled ${o.filled_qty} shares of ${esc(currentSymbol)}${o.avg_price?` @ $${fmt(o.avg_price)}`:""}` : "";
  log(`<span class="${cls}">${o.type} [${esc(currentSymbol)}] #${o.order_id}</span> ${o.status}`
    + `${filled} leaves ${o.leaves_qty}${tail}`);
  if(o.order_id && o.applied && o.type === 'ADD') {
    const mid = $("mId");
    if(mid && !mid.value) mid.value = o.order_id;
  }
}
async function applyFeed() {
  const text = $("feedText").value;
  if (!text.trim()) return;
  try {
    const r = await post("/api/feed", {text});
    let ok = 0, bad = 0;
    for (const o of r.outcomes) { if (o.applied) ok++; else if (o.parsed && !o.ignored) bad++; }
    log(`<span class="accent">feed applied</span> ${ok} accepted, ${bad} refused, `
      + `${r.outcomes.filter(o=>!o.parsed).length} malformed`);
    renderState(r.state); refreshTabSoon();
  } catch (e) { log(`<span class="red">${esc(e.message)}</span>`); }
}
async function resetBook() {
  try {
    const sym = currentSymbol || (S ? S.symbol : "AAPL");
    const r = await post("/api/reset", {symbol: sym, tick: S ? S.tick : 0.01});
    renderState(r.state); $("log").innerHTML = ""; refreshTabSoon();
    log(`<span class="accent">book reset for ${esc(sym)}</span>`);
    await refreshMM();
  } catch (e) { log(`<span class="red">${esc(e.message)}</span>`); }
}
async function verifyReplay() {
  try {
    const r = await post("/api/replay", {});
    const cls = r.identical && r.valid ? "green" : "red";
    log(`<span class="${cls}">replay ${r.identical ? "identical" : "DIVERGED"}</span> `
      + `seq ${r.original_seq}->${r.replayed_seq}, orders ${r.original_orders}->${r.replayed_orders}`
      + `${r.valid ? "" : " <span class='red'>"+esc(r.error)+"</span>"}`);
  } catch (e) { log(`<span class="red">${esc(e.message)}</span>`); }
}
const DEMO = `# sample session
ADD SELL LIMIT 105.00 100 1 ts=1700000000000000000
ADD SELL LIMIT 105.00  50 2 ts=1700000000100000000
ADD SELL LIMIT 106.00 200 3 ts=1700000000200000000
ADD BUY  LIMIT 105.00 120 4 ts=1700000000300000000
CANCEL 2                     ts=1700000000400000000
ADD BUY  LIMIT 104.00  40 5 ts=1700000000500000000
MODIFY 4 130
ADD SELL LIMIT 104.00  60 6 ts=1700000000700000000
ADD BUY  MARKET  25 7        ts=1700000000800000000
ADD SELL LIMIT oops 10 8
ADD BUY  LIMIT 105.00 5 1
ADD SELL LIMIT 105.005 5 9
TRADE 104.00 60 5 6          ts=1700000000900000000`;
async function loadDemo() {
  await resetBook();
  $("feedText").value = DEMO;
  await applyFeed();
}

async function refreshMM() {
  try {
    const r = await api("/api/mm");
    renderMM(r.market_maker);
  } catch (e) {
    mmLog(`<span class="red">${esc(e.message)}</span>`);
  }
}

async function mmAction(path, label) {
  if (mmBusy) return;
  mmBusy = true;
  try {
    const r = await post(path, {});
    renderState(r.state);
    renderMM(r.market_maker);
    mmLog(`<span class="accent">${label}</span>`);
    refreshTabSoon();
  } catch (e) {
    mmLog(`<span class="red">${esc(e.message)}</span>`);
  } finally {
    mmBusy = false;
  }
}

async function applyMMConfig() {
  const body = {
    base_size: Number($("mmBase").value),
    max_quote_size: Number($("mmMaxQty").value),
    max_inventory: Number($("mmMaxInv").value),
    gamma: Number($("mmGamma").value),
    min_spread_ticks: Number($("mmMinSpr").value),
    max_spread_ticks: Number($("mmMaxSpr").value),
    requote_interval_us: Math.round(Number($("mmRequoteMs").value) * 1000),
    spoof_threshold: Number($("mmSpoofTh").value),
    spoof_response: $("mmSpoofResp").value,
    max_loss: Number($("mmMaxLoss").value),
    max_drawdown: Number($("mmMaxDD").value),
    thin_depth_threshold: Number($("mmThin").value),
    flatten_on_kill: $("mmFlatten").checked,
  };
  if (mmBusy) return;
  mmBusy = true;
  try {
    const r = await post("/api/mm/config", body);
    mmConfigLoaded = false;
    renderState(r.state);
    renderMM(r.market_maker);
    mmLog(`<span class="green">configuration applied</span>`);
    refreshTabSoon();
  } catch (e) {
    mmLog(`<span class="red">${esc(e.message)}</span>`);
  } finally {
    mmBusy = false;
  }
}

let tabTimer = null;
function refreshTabSoon() { clearTimeout(tabTimer); tabTimer = setTimeout(renderTab, 60); }

async function refreshAdvisor() {
  try {
    const adv = await api("/api/advisor/regime");
    const sym = adv.symbol || currentSymbol;
    const stock = getStockInfo(sym);
    const tag = $("advisorRegimeTag");
    if (tag) {
      tag.textContent = adv.regime;
      tag.className = "tag " + (adv.regime === "DEEP" ? "green" : (adv.regime === "SHALLOW" || adv.regime === "DEPLETED") ? "red" : "amber");
    }
    if ($("advisorStockBadge")) $("advisorStockBadge").textContent = stock.sym + " (" + stock.name + ")";
    if ($("advTargetStock")) $("advTargetStock").textContent = stock.sym + " \u00B7 " + stock.name;
    if ($("simTargetStock")) $("simTargetStock").textContent = stock.sym + " \u00B7 " + stock.name;
    if ($("slicerTargetStock")) $("slicerTargetStock").textContent = stock.sym + " \u00B7 " + stock.name;
    if ($("advisorSummary")) $("advisorSummary").textContent = `[${stock.sym} - ${stock.name}] ${adv.summary}`;
    if ($("advisorGuidance")) $("advisorGuidance").textContent = adv.guidance;
    if ($("advisorMetrics")) {
      const rows = [
        ["Asset", stock.sym + " (" + stock.name + ")"],
        ["Regime", adv.regime],
        ["Total Bid Depth", Number(adv.total_bid_depth).toLocaleString()],
        ["Total Ask Depth", Number(adv.total_ask_depth).toLocaleString()],
        ["Depth Near Mid", Number(adv.depth_near_mid).toLocaleString()],
        ["Depth Imbalance", (adv.depth_imbalance * 100).toFixed(1) + "%"],
        ["Spread", fmt(adv.spread)],
        ["Bid Void", adv.bid_void_detected ? "YES (Warning)" : "None"],
        ["Ask Void", adv.ask_void_detected ? "YES (Warning)" : "None"]
      ];
      $("advisorMetrics").innerHTML = rows.map(([k,v]) => `<div class="k">${k}</div><div class="v">${v}</div>`).join("");
    }
  } catch (e) {}
}

async function runSimulator() {
  const side = $("simSide").value;
  const qty = Number($("simQty").value || 0);
  if (!qty || qty <= 0) return;
  const box = $("simResult");
  const stock = getStockInfo(currentSymbol);
  box.innerHTML = `<div class="muted">Simulating book walk for ${esc(stock.name)} (${esc(currentSymbol)})...</div>`;
  try {
    const r = await post("/api/advisor/estimate", {side, qty});
    const riskCls = r.risk_level === "LOW" ? "green" : r.risk_level === "MODERATE" ? "amber" : "red";
    box.innerHTML = `
      <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:8px">
        <span>Simulated <b>${esc(r.side)} ${r.requested_qty.toLocaleString()} shares of ${esc(stock.name)} (${esc(currentSymbol)})</b></span>
        <span class="tag ${riskCls}">${esc(r.risk_level)} RISK</span>
      </div>
      <div style="margin-bottom:8px;padding:8px;background:rgba(255,255,255,0.02);border:1px solid var(--border);border-radius:6px;line-height:1.4">
        <b>Advice for ${esc(stock.name)}:</b> ${esc(r.advice)}
      </div>
      <div class="kv" style="grid-template-columns:1fr 1fr;gap:4px">
        <div class="k">Expected VWAP</div><div class="v accent">$${fmt(r.expected_vwap)}</div>
        <div class="k">Touch Price</div><div class="v">$${fmt(r.best_price)}</div>
        <div class="k">Slippage</div><div class="v ${riskCls}">$${fmt(r.slippage_pts)} (${fmt(r.slippage_ticks, 1)} ticks / ${fmt(r.slippage_pct, 2)}%)</div>
        <div class="k">Levels Swept</div><div class="v">${r.levels_swept}</div>
        <div class="k">Worst Fill Price</div><div class="v">$${fmt(r.worst_price)}</div>
        <div class="k">Depth Consumed</div><div class="v">${fmt(r.depth_consumed_pct, 1)}%</div>
      </div>
    `;
  } catch (e) {
    box.innerHTML = `<div class="red">${esc(e.message)}</div>`;
  }
}

async function refreshSlicer() {
  try {
    const {orders} = await api("/api/slicer/orders");
    const box = $("slicerOrders");
    if (!orders || !orders.length) {
      box.innerHTML = `<div class="muted">no active parent sliced orders</div>`;
      return;
    }
    box.innerHTML = orders.map(o => {
      const pct = o.total_qty ? Math.round((o.filled_qty / o.total_qty) * 100) : 0;
      const statusCls = o.status === "COMPLETED" ? "green" : o.status === "ACTIVE" ? "accent" : "amber";
      const sym = o.symbol || currentSymbol;
      const st = getStockInfo(sym);
      return `
        <div style="padding:6px;background:var(--panel);border:1px solid var(--border);border-radius:6px;margin-bottom:5px">
          <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:3px">
            <span><b>#${o.id} ${esc(o.strategy)}</b> (${esc(o.side)} <b>${esc(sym)}</b> &middot; ${esc(st.name)})</span>
            <span class="tag ${statusCls}">${esc(o.status)}</span>
          </div>
          <div style="background:var(--track);border-radius:3px;height:6px;overflow:hidden;margin-bottom:4px">
            <div style="background:var(--green);width:${pct}%;height:100%"></div>
          </div>
          <div style="display:flex;justify-content:space-between;color:var(--muted);font-size:11px">
            <span>Filled: ${o.filled_qty.toLocaleString()} / ${o.total_qty.toLocaleString()} ${esc(sym)} (${pct}%)</span>
            <span>VWAP: $${fmt(o.avg_fill_price || o.benchmark_touch_price)}</span>
          </div>
        </div>
      `;
    }).join("");
  } catch (e) {}
}

async function launchSlicer() {
  const strategy = $("slicerStrat").value;
  const side = $("slicerSide").value;
  const total_qty = Number($("slicerTotalQty").value || 0);
  const slice_qty = Number($("slicerSliceQty").value || 0);
  if (!total_qty || total_qty <= 0) return;
  try {
    await post("/api/slicer/submit", {strategy, side, total_qty, slice_qty, limit_price: 0.0});
    await post("/api/slicer/tick", {});
    await tick();
    await refreshSlicer();
  } catch (e) {
    alert("Slicer launch error: " + e.message);
  }
}

async function triggerFlashCrash() {
  try {
    await post("/api/scenario/flash-crash", {});
    await tick();
  } catch (e) {
    alert("Flash crash error: " + e.message);
  }
}

async function triggerLayeringAttack() {
  try {
    await post("/api/scenario/layering-attack", {});
    await tick();
  } catch (e) {
    alert("Layering attack error: " + e.message);
  }
}

async function tick() {
  if (tickBusy) return;
  tickBusy = true;
  try {
    const st = await api("/api/state");
    $("conn").classList.add("on"); $("connTxt").textContent = "connected";
    renderState(st);
    if (MM && MM.running && !MM.killed) {
      const r = await post("/api/mm/tick", {});
      renderState(r.state);
      renderMM(r.market_maker);
    } else {
      const r = await api("/api/mm");
      renderMM(r.market_maker);
    }
    renderTab();
    await refreshAdvisor();
    await post("/api/slicer/tick", {});
    await refreshSlicer();
  } catch (e) {
    $("conn").classList.remove("on"); $("connTxt").textContent = "offline";
  } finally {
    tickBusy = false;
  }
}

/* ---- wiring ---- */
$("sideSeg").addEventListener("click", e => {
  const b = e.target.closest("button"); if (!b) return;
  side = b.dataset.side;
  [...$("sideSeg").children].forEach(x => x.classList.remove("active","buy","sell"));
  b.classList.add("active", side.toLowerCase());
  if ($("placeBtn")) {
    const stock = getStockInfo(currentSymbol);
    $("placeBtn").textContent = "Place " + side + " Order for " + stock.sym;
    if (side === "SELL") {
      $("placeBtn").classList.remove("primary");
      $("placeBtn").classList.add("sell");
    } else {
      $("placeBtn").classList.remove("sell");
      $("placeBtn").classList.add("primary");
    }
  }
});
$("typeSeg").addEventListener("click", e => {
  const b = e.target.closest("button"); if (!b) return;
  type = b.dataset.type;
  [...$("typeSeg").children].forEach(x => x.classList.remove("active"));
  b.classList.add("active");
  $("inPrice").disabled = (type === "MARKET");
});
$("tabs").addEventListener("click", e => {
  const b = e.target.closest("button"); if (!b) return;
  tab = b.dataset.tab;
  [...$("tabs").children].forEach(x => x.classList.remove("active"));
  b.classList.add("active");
  renderTab();
});
$("placeBtn").onclick = placeOrder;
$("cancelBtn").onclick = cancelOrder;
$("modifyBtn").onclick = modifyOrder;
$("feedBtn").onclick = applyFeed;
$("demoBtn").onclick = loadDemo;
$("resetBtn").onclick = resetBook;
$("replayBtn").onclick = verifyReplay;
$("refreshBtn").onclick = tick;
$("simBtn").onclick = runSimulator;
$("slicerLaunchBtn").onclick = launchSlicer;
$("scenarioFlashCrash").onclick = triggerFlashCrash;
$("scenarioLayering").onclick = triggerLayeringAttack;
$("mmStart").onclick = () => mmAction("/api/mm/start", "market maker started");
$("mmStop").onclick = () => mmAction("/api/mm/stop", "market maker stopped");
$("mmStep").onclick = () => mmAction("/api/mm/tick", "quote refresh");
$("mmReset").onclick = () => mmAction("/api/mm/reset", "market maker reset");
$("mmApply").onclick = applyMMConfig;

setInterval(() => { if ($("live").checked) tick(); }, 2000);
populateStockSelector();
selectStock("AAPL", true);
</script>
</body>
</html>
)WEBUI";

}  // namespace web_ui
