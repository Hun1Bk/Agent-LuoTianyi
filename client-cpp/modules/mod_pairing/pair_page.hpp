#pragma once

namespace agentluo::pairing_detail {
inline constexpr const char* kPairPage =
R"HTML(<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#f3f9fd">
<title>AgentLuo 设备配对与远程控制</title>
<style>
:root{
  --accent:#66ccff;--accent-hover:#47c0ff;--accent-deep:#0f76ab;--accent-ink:#0b2638;
  --accent-soft:#e6f6ff;--accent-tint:#d4efff;
  --bg:#f3f9fd;--surface:#ffffff;--subtle:#f6fbff;--btn-bg:#e8f2f8;--btn-hover:#d9eaf5;
  --ink:#1b2f3c;--ink2:#3c5362;--muted:#5a707e;--border:#d7e5f0;--border2:#bdd0de;
  --ok:#1e874f;--ok-bg:#e6f7ee;--warn:#b86f0e;--warn-bg:#fff4df;--err:#c93838;--err-bg:#fdeaea;
  --r-lg:14px;--r-md:10px;--r-sm:8px;
}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;padding:0;min-height:100%;background:var(--bg);color:var(--ink);
  font-family:"PingFang SC","Microsoft YaHei UI","Noto Sans SC",system-ui,-apple-system,sans-serif;
  font-size:14px;line-height:1.5;-webkit-font-smoothing:antialiased;font-variant-numeric:tabular-nums}
.app{max-width:440px;min-height:100dvh;margin:0 auto;display:flex;flex-direction:column}
.phone-header{
  position:sticky;top:0;z-index:10;background:var(--surface);
  border-bottom:1px solid var(--border);
  padding:calc(14px + env(safe-area-inset-top)) 18px 14px;
  display:flex;align-items:center;justify-content:space-between;gap:12px;
}
.brand{display:flex;align-items:center;gap:10px;min-width:0}
.brand-mark{
  width:38px;height:38px;border-radius:11px;flex:none;
  background:linear-gradient(135deg,var(--accent) 0%,#8fdcff 55%,var(--accent-deep) 100%);
  color:#fff;display:grid;place-items:center;box-shadow:0 4px 12px rgba(15,118,171,.18);
}
.brand-text{min-width:0}
.brand-title{font-size:17px;font-weight:800;color:var(--ink);line-height:1.25}
.brand-sub{font-size:12px;color:var(--muted);white-space:nowrap;overflow:hidden;text-overflow:ellipsis;margin-top:2px}
.status-chip{
  display:inline-flex;align-items:center;gap:6px;height:28px;padding:0 11px;border-radius:999px;
  font-size:12px;font-weight:700;flex:none;border:1px solid transparent;transition:all .18s ease;
}
.status-chip.sm{height:24px;padding:0 9px;font-size:11.5px}
.status-chip .dot{width:7px;height:7px;border-radius:50%;background:currentColor}
.status-chip.waiting{background:var(--warn-bg);color:var(--warn)}
.status-chip.online{background:var(--ok-bg);color:var(--ok)}
.status-chip.error{background:var(--err-bg);color:var(--err)}
.status-chip.muted{background:var(--subtle);color:var(--muted);border-color:var(--border)}
.phone-body{
  flex:1;padding:18px 16px calc(24px + env(safe-area-inset-bottom));
  display:flex;flex-direction:column;gap:14px;
}
.m-card{
  background:var(--surface);border:1px solid var(--border);border-radius:var(--r-lg);
  padding:16px;box-shadow:0 2px 10px rgba(18,52,77,.05);
}
.card-head{display:flex;align-items:center;justify-content:space-between;gap:8px;flex-wrap:wrap}
.card-title{font-size:15px;font-weight:800;color:var(--ink);display:flex;align-items:center;gap:7px}
.step-tag{
  display:inline-flex;align-items:center;justify-content:center;
  padding:1px 7px;border-radius:999px;font-size:11px;font-weight:800;
  background:var(--accent-soft);color:var(--accent-deep);
}
.card-desc{font-size:12.5px;color:var(--muted);margin-top:4px;line-height:1.55}
.code-digits{
  display:grid;grid-template-columns:repeat(6,1fr);gap:8px;margin:14px 0;
}
.code-digits input{
  width:100%;height:52px;padding:0;border-radius:var(--r-md);
  border:1.5px solid var(--border2);background:var(--subtle);
  text-align:center;font-size:23px;font-weight:800;color:var(--accent-deep);
  font-family:ui-monospace,SFMono-Regular,Consolas,"Liberation Mono",monospace;
  outline:none;transition:border-color .15s,box-shadow .15s,background-color .15s;
  -webkit-appearance:none;appearance:none;
}
.code-digits input:focus{
  border-color:var(--accent-deep);background:#fff;
  box-shadow:0 0 0 3px rgba(102,204,255,.32);
}
.code-digits input.filled{border-color:var(--accent);background:#fff}
.code-digits input.invalid{border-color:var(--err);background:var(--err-bg)}
.form-group{margin-top:11px}
.form-group label{display:block;font-size:12.5px;font-weight:700;color:var(--ink2);margin-bottom:5px}
.form-input{
  width:100%;height:42px;padding:0 12px;border-radius:var(--r-sm);
  border:1.5px solid var(--border2);background:var(--subtle);color:var(--ink);
  font:inherit;font-size:14px;outline:none;transition:border-color .15s,box-shadow .15s,background-color .15s;
}
.form-input:focus{border-color:var(--accent-deep);background:#fff;box-shadow:0 0 0 3px rgba(102,204,255,.28)}
.ui-btn{
  width:100%;height:46px;border-radius:var(--r-md);border:1px solid var(--border);
  background:var(--btn-bg);color:var(--ink);font:inherit;font-size:15px;font-weight:700;
  display:inline-flex;align-items:center;justify-content:center;gap:8px;
  cursor:pointer;transition:background-color .15s,transform .1s,opacity .15s;
}
.ui-btn:hover{background:var(--btn-hover)}
.ui-btn:active{transform:scale(.985)}
.ui-btn:disabled{opacity:.6;cursor:not-allowed;transform:none}
.ui-btn.primary{background:var(--accent);border-color:var(--accent);color:var(--accent-ink)}
.ui-btn.primary:hover{background:var(--accent-hover);border-color:var(--accent-hover)}
.ui-btn.sm{height:38px;font-size:13.5px;border-radius:var(--r-sm)}
.ui-btn.ghost{background:transparent;border-color:var(--border);color:var(--ink2)}
.ui-btn.ghost:hover{background:var(--subtle)}
.btn-row{display:grid;grid-template-columns:1fr 1fr;gap:10px;margin-top:12px}
.mode-grid{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-top:10px}
.tile-btn{
  border:1.5px solid var(--border);background:var(--subtle);color:var(--ink);
  border-radius:var(--r-md);padding:10px 10px;text-align:left;cursor:pointer;
  font:inherit;transition:all .15s ease;display:flex;flex-direction:column;gap:2px;
}
.tile-btn:hover{border-color:var(--border2);background:#fff}
.tile-btn:active{transform:scale(.985)}
.tile-btn:disabled{opacity:.6;cursor:not-allowed}
.tile-btn.active{border-color:var(--accent);background:var(--accent-soft);color:var(--accent-deep)}
.tile-name{font-size:13.5px;font-weight:800;line-height:1.25}
.tile-sub{font-size:11.5px;color:var(--muted);font-weight:500}
.tile-btn.active .tile-sub{color:var(--accent-deep);opacity:.85}
.section-lbl{font-size:12.5px;font-weight:700;color:var(--ink2);margin-top:12px}
.alert{
  display:none;padding:10px 12px;border-radius:var(--r-sm);font-size:13px;font-weight:600;
  line-height:1.5;margin-top:10px;margin-bottom:10px;border:1px solid transparent;
}
.alert.show{display:flex;align-items:flex-start;gap:8px}
.alert.err{background:var(--err-bg);color:var(--err);border-color:rgba(201,56,56,.2)}
.alert.ok{background:var(--ok-bg);color:var(--ok);border-color:rgba(30,135,79,.2)}
.alert.info{background:var(--accent-soft);color:var(--accent-deep);border-color:var(--accent-tint)}
.success-banner{
  display:flex;align-items:center;gap:12px;padding:12px 14px;border-radius:var(--r-md);
  background:var(--ok-bg);border:1px solid rgba(30,135,79,.18);margin-bottom:14px;
}
.success-icon{
  width:34px;height:34px;border-radius:50%;background:var(--ok);color:#fff;
  display:grid;place-items:center;flex:none;
}
.success-title{font-size:14.5px;font-weight:800;color:var(--ok)}
.success-sub{font-size:12px;color:var(--ink2);margin-top:2px}
.metrics{
  display:grid;grid-template-columns:repeat(3,1fr);gap:8px;text-align:center;margin-top:10px;
}
.metric{
  background:var(--subtle);border:1px solid var(--border);border-radius:var(--r-md);
  padding:11px 6px;
}
.metric-lbl{font-size:11.5px;color:var(--muted);font-weight:600}
.metric-val{font-size:16px;font-weight:800;color:var(--ink);margin-top:3px}
.metric-sub{font-size:11px;color:var(--muted);margin-top:1px}
.metric-val.accent{color:var(--accent-deep)}
.metric-val.ok{color:var(--ok)}
.metric-val.warn{color:var(--warn)}
.metric-val.err{color:var(--err)}
.meta-list{
  margin-top:12px;padding:10px 12px;border-radius:var(--r-sm);
  background:var(--subtle);border:1px solid var(--border);
  display:flex;flex-direction:column;gap:6px;font-size:12.5px;color:var(--ink2);
}
.meta-row{display:flex;justify-content:space-between;gap:10px}
.meta-row b{color:var(--ink);font-weight:700;text-align:right;word-break:break-all}
.empty-module{
  margin-top:10px;padding:12px;border-radius:var(--r-sm);
  background:var(--subtle);border:1px dashed var(--border2);
  color:var(--muted);font-size:12.5px;text-align:center;
}
details.tech{
  margin-top:12px;border:1px solid var(--border);border-radius:var(--r-sm);
  background:var(--subtle);overflow:hidden;
}
details.tech summary{
  padding:9px 12px;font-size:12.5px;font-weight:700;color:var(--muted);
  cursor:pointer;list-style:none;display:flex;align-items:center;justify-content:space-between;
}
details.tech summary::-webkit-details-marker{display:none}
details.tech summary::after{content:"展开";font-size:11.5px;color:var(--accent-deep)}
details.tech[open] summary::after{content:"收起"}
details.tech pre{
  margin:0;padding:10px 12px;border-top:1px solid var(--border);
  background:#fff;color:var(--ink2);font-size:12px;line-height:1.5;
  overflow-x:auto;font-family:ui-monospace,SFMono-Regular,Consolas,monospace;
}
.hidden{display:none!important}
.ico{width:18px;height:18px;stroke:currentColor;fill:none;stroke-width:2;stroke-linecap:round;stroke-linejoin:round;flex:none}
.footer-note{text-align:center;font-size:11.5px;color:var(--muted);margin-top:auto;padding-top:6px}
@media (max-width:360px){
  .code-digits{gap:6px}
  .code-digits input{height:46px;font-size:20px}
  .metrics{grid-template-columns:1fr}
  .mode-grid{grid-template-columns:1fr}
}
</style>
</head>
)HTML"
R"HTML(<body>
<div class="app">
  <header class="phone-header">
    <div class="brand">
      <div class="brand-mark" aria-hidden="true">
        <svg class="ico" viewBox="0 0 24 24"><rect x="3" y="3" width="7" height="7" rx="1.5"/><rect x="14" y="3" width="7" height="7" rx="1.5"/><rect x="3" y="14" width="7" height="7" rx="1.5"/><path d="M14 14h3v3h-3zM19 14h2v2M14 19h2v2M19 19h2v2"/></svg>
      </div>
      <div class="brand-text">
        <div class="brand-title">AgentLuo 远程控制台</div>
        <div class="brand-sub" id="hostLabel">局域网设备</div>
      </div>
    </div>
    <span class="status-chip waiting" id="statusBadge"><span class="dot"></span><span id="statusText">等待配对</span></span>
  </header>

  <main class="phone-body">
    <section class="m-card">
      <div class="card-head">
        <div class="card-title"><span class="step-tag">步骤 1</span><span id="step1Title">核对 6 位配对码</span></div>
      </div>
      <div class="card-desc" id="step1Desc">请输入音箱屏幕上显示的 6 位数字配对码，建立局域网加密会话后即可远程登录与控制设备。</div>

      <form id="pairForm" novalidate>
        <div class="code-digits" id="codeGrid" role="group" aria-label="6 位配对码">
          <input type="text" inputmode="numeric" pattern="[0-9]*" autocomplete="one-time-code" aria-label="第 1 位">
          <input type="text" inputmode="numeric" pattern="[0-9]*" autocomplete="off" aria-label="第 2 位">
          <input type="text" inputmode="numeric" pattern="[0-9]*" autocomplete="off" aria-label="第 3 位">
          <input type="text" inputmode="numeric" pattern="[0-9]*" autocomplete="off" aria-label="第 4 位">
          <input type="text" inputmode="numeric" pattern="[0-9]*" autocomplete="off" aria-label="第 5 位">
          <input type="text" inputmode="numeric" pattern="[0-9]*" autocomplete="off" aria-label="第 6 位">
        </div>

        <div class="alert" id="feedback" role="alert"></div>

        <button class="ui-btn primary" type="submit" id="submitBtn">
          <svg class="ico" viewBox="0 0 24 24"><path d="M20 6 9 17l-5-5"/></svg>
          <span id="submitLabel">确认配对</span>
        </button>
      </form>
    </section>

    <div id="remoteConsole" class="hidden" style="display:flex;flex-direction:column;gap:14px">
      <!-- 卡片 1：远程登录音箱账号 -->
      <section class="m-card" id="authCard">
        <div class="card-head">
          <div class="card-title"><span class="step-tag">步骤 2</span>远程登录音箱账号</div>
          <span class="status-chip sm muted" id="authBadge"><span class="dot"></span><span id="authBadgeText">未登录</span></span>
        </div>
        <div class="card-desc">在手机上输入服务器地址与账号密码，无需外接键盘即可帮带屏音箱完成登录。</div>

        <div id="authEmpty" class="empty-module hidden">当前设备未加载此模块（auth）</div>

        <div id="authBody">
          <div class="alert ok hidden" id="authUserBanner"></div>
          <form id="authForm" novalidate>
            <div class="form-group">
              <label for="authServer">服务器地址</label>
              <input class="form-input" id="authServer" type="url" placeholder="https://example.com" autocomplete="url">
            </div>
            <div class="form-group">
              <label for="authUser">用户名</label>
              <input class="form-input" id="authUser" type="text" placeholder="请输入用户名" autocomplete="username">
            </div>
            <div class="form-group">
              <label for="authPass">密码</label>
              <input class="form-input" id="authPass" type="password" placeholder="请输入密码（不回显不保存）" autocomplete="current-password">
            </div>
            <div class="alert" id="authFeedback" role="alert"></div>
            <button class="ui-btn primary" type="submit" id="authSubmitBtn" style="margin-top:12px">
              <span id="authSubmitLabel">登录音箱</span>
            </button>
          </form>
        </div>
      </section>

      <!-- 卡片 2：音箱显示模式与主题 -->
      <section class="m-card" id="uiCard">
        <div class="card-head">
          <div class="card-title"><span class="step-tag">控制</span>音箱显示模式与主题</div>
          <span class="status-chip sm muted" id="uiBadge"><span id="uiBadgeText">--</span></span>
        </div>
        <div class="card-desc">一键切换音箱界面布局与日夜护眼主题，改动自动持久化至设备。</div>

        <div id="uiEmpty" class="empty-module hidden">当前设备未加载此模块（ui_shell）</div>

        <div id="uiBody">
          <div class="section-lbl">显示模式</div>
          <div class="mode-grid" id="presetGrid">
            <button class="tile-btn" type="button" data-preset="voice">
              <span class="tile-name">音箱远场模式</span>
              <span class="tile-sub">隐藏导航 · 大字字幕</span>
            </button>
            <button class="tile-btn" type="button" data-preset="rail_left">
              <span class="tile-name">触屏左侧栏</span>
              <span class="tile-sub">左侧 Dock 导航</span>
            </button>
            <button class="tile-btn" type="button" data-preset="bottom_dock">
              <span class="tile-name">底部栏模式</span>
              <span class="tile-sub">底部触控 Dock</span>
            </button>
            <button class="tile-btn" type="button" data-preset="zen">
              <span class="tile-name">禅意模式</span>
              <span class="tile-sub">纯净角色舞台</span>
            </button>
          </div>

          <div class="section-lbl">主题配色</div>
          <div class="mode-grid" id="themeGrid">
            <button class="tile-btn" type="button" data-theme="light_tianyi">
              <span class="tile-name">天依晴空</span>
              <span class="tile-sub">日间高可读浅色</span>
            </button>
            <button class="tile-btn" type="button" data-theme="dark_moonlight">
              <span class="tile-name">夜空深蓝</span>
              <span class="tile-sub">夜间护眼深色</span>
            </button>
          </div>
          <div class="alert" id="uiFeedback" role="alert"></div>
        </div>
      </section>

      <!-- 卡片 3：设备健康状态 -->
      <section class="m-card" id="healthCard">
        <div class="card-head">
          <div class="card-title"><span class="step-tag">健康</span>设备运行概览</div>
        </div>

        <div id="healthEmpty" class="empty-module hidden">当前设备未加载此模块（device_health）</div>

        <div id="healthBody">
          <div class="metrics">
            <div class="metric">
              <div class="metric-lbl">SoC 温度</div>
              <div class="metric-val accent" id="hTemp">--</div>
              <div class="metric-sub" id="hTempSub">板载传感器</div>
            </div>
            <div class="metric">
              <div class="metric-lbl">可用内存</div>
              <div class="metric-val ok" id="hMem">--</div>
              <div class="metric-sub" id="hMemSub">总计 --</div>
            </div>
            <div class="metric">
              <div class="metric-lbl">ALSA 音频</div>
              <div class="metric-val" id="hAlsa">--</div>
              <div class="metric-sub" id="hAlsaSub">声卡设备</div>
            </div>
          </div>
          <div class="meta-list hidden" id="hDiskRow">
            <div class="meta-row"><span>磁盘可用空间</span><b id="hDisk">--</b></div>
          </div>
        </div>
      </section>

      <!-- 配对会话状态与技术详情 -->
      <section class="m-card" id="pairedCard" aria-live="polite">
        <div class="success-banner">
          <div class="success-icon" aria-hidden="true">
            <svg class="ico" viewBox="0 0 24 24"><path d="M20 6 9 17l-5-5"/></svg>
          </div>
          <div>
            <div class="success-title">设备配对会话已建立</div>
            <div class="success-sub">原配对码已自动失效轮换，所有远程控制均受 Bearer 令牌保护</div>
          </div>
        </div>

        <div class="metrics">
          <div class="metric">
            <div class="metric-lbl">配对服务</div>
            <div class="metric-val ok" id="mService">运行中</div>
          </div>
          <div class="metric">
            <div class="metric-lbl">会话状态</div>
            <div class="metric-val accent" id="mPaired">已配对</div>
          </div>
          <div class="metric">
            <div class="metric-lbl">剩余有效</div>
            <div class="metric-val" id="mTtl">--</div>
          </div>
        </div>

        <div class="meta-list">
          <div class="meta-row"><span>设备地址</span><b id="metaHost">-</b></div>
          <div class="meta-row"><span>认证方式</span><b id="metaAuth">Bearer 会话令牌</b></div>
          <div class="meta-row"><span>最近同步</span><b id="metaSync">刚刚</b></div>
        </div>

        <div class="btn-row">
          <button class="ui-btn sm" type="button" id="refreshBtn">刷新设备状态</button>
          <button class="ui-btn sm ghost" type="button" id="logoutBtn">退出当前会话</button>
        </div>

        <details class="tech">
          <summary>技术详情（/api/status 原始返回）</summary>
          <pre id="rawJson">{}</pre>
        </details>
      </section>
    </div>

    <div class="footer-note">仅限局域网内安全访问 · 离线本地页面 · AgentLuo Pairing</div>
  </main>
</div>
)HTML"
R"HTML(<script>
(()=>{
  const $ = (id) => document.getElementById(id);
  const inputs = Array.from(document.querySelectorAll('#codeGrid input'));
  const form = $('pairForm');
  const submitBtn = $('submitBtn');
  const submitLabel = $('submitLabel');
  const feedback = $('feedback');
  const statusBadge = $('statusBadge');
  const statusText = $('statusText');
  const step1Desc = $('step1Desc');
  const remoteConsole = $('remoteConsole');

  const mService = $('mService');
  const mPaired = $('mPaired');
  const mTtl = $('mTtl');
  const metaHost = $('metaHost');
  const metaAuth = $('metaAuth');
  const metaSync = $('metaSync');
  const rawJson = $('rawJson');
  const refreshBtn = $('refreshBtn');
  const logoutBtn = $('logoutBtn');

  const authBadge = $('authBadge');
  const authBadgeText = $('authBadgeText');
  const authEmpty = $('authEmpty');
  const authBody = $('authBody');
  const authUserBanner = $('authUserBanner');
  const authForm = $('authForm');
  const authServer = $('authServer');
  const authUser = $('authUser');
  const authPass = $('authPass');
  const authFeedback = $('authFeedback');
  const authSubmitBtn = $('authSubmitBtn');
  const authSubmitLabel = $('authSubmitLabel');

  const uiBadge = $('uiBadge');
  const uiBadgeText = $('uiBadgeText');
  const uiEmpty = $('uiEmpty');
  const uiBody = $('uiBody');
  const uiFeedback = $('uiFeedback');
  const presetBtns = Array.from(document.querySelectorAll('#presetGrid button[data-preset]'));
  const themeBtns = Array.from(document.querySelectorAll('#themeGrid button[data-theme]'));

  const healthEmpty = $('healthEmpty');
  const healthBody = $('healthBody');
  const hTemp = $('hTemp');
  const hMem = $('hMem');
  const hMemSub = $('hMemSub');
  const hAlsa = $('hAlsa');
  const hDiskRow = $('hDiskRow');
  const hDisk = $('hDisk');

  let sessionToken = '';
  let sessionExpiresAt = 0;
  let ttlTimer = null;
  let serverEditedByUser = false;

  const host = window.location.host || '本地设备';
  $('hostLabel').textContent = 'AgentLuo · ' + host;
  metaHost.textContent = host;

  authServer.addEventListener('input', () => { serverEditedByUser = true; });

  function setBadge(kind, text) {
    statusBadge.className = 'status-chip ' + kind;
    statusText.textContent = text;
  }

  function showBoxAlert(el, kind, msg) {
    if (!msg) {
      el.className = 'alert';
      el.textContent = '';
      return;
    }
    el.className = 'alert show ' + kind;
    el.textContent = msg;
  }

  function showAlert(kind, msg) { showBoxAlert(feedback, kind, msg); }

  function formatDuration(sec) {
    const s = Math.max(0, Math.floor(sec));
    if (s <= 0) return '已过期';
    const h = Math.floor(s / 3600);
    const m = Math.floor((s % 3600) / 60);
    const r = s % 60;
    const pad = (n) => String(n).padStart(2, '0');
    return h > 0 ? `${h}h ${pad(m)}m` : `${pad(m)}:${pad(r)}`;
  }

  function formatTime(d) {
    const pad = (n) => String(n).padStart(2, '0');
    return `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
  }

  function formatGiBFromKiB(kib) {
    const gb = (Number(kib) || 0) / (1024 * 1024);
    return gb >= 1 ? gb.toFixed(2) + 'G' : Math.round((Number(kib) || 0) / 1024) + 'M';
  }

  function formatBytes(bytes) {
    const n = Number(bytes) || 0;
    if (n <= 0) return '--';
    const gb = n / (1024 * 1024 * 1024);
    if (gb >= 1) return gb.toFixed(1) + ' GB';
    return Math.round(n / (1024 * 1024)) + ' MB';
  }

  function mapError(raw, status) {
    const msg = String(raw || '').toLowerCase();
    if (status === 429 || msg.includes('rate limit'))
      return '尝试次数过多，已触发安全限流，请等待 1 分钟后再试。';
    if (msg.includes('session limit'))
      return '当前设备已达到最大配对会话数上限，请稍后再试。';
    if (status === 401 || msg.includes('invalid') || msg.includes('expired'))
      return '配对码无效或已过期，请核对设备屏幕上最新的 6 位配对码后重试。';
    if (status === 403 || msg.includes('host') || msg.includes('origin'))
      return '局域网来源校验未通过，请直接通过设备局域网地址访问本页。';
    if (status === 503 || msg.includes('stopped') || msg.includes('unavailable'))
      return '目标设备服务当前不可用，请检查对应模块是否已加载。';
    if (status === 504 || msg.includes('timed out'))
      return '请求超时，请检查设备与服务器之间的网络连通性后重试。';
    return raw ? `请求失败：${raw}` : '请求失败，请检查网络连接后重试。';
  }

  function getCode() { return inputs.map((el) => el.value).join(''); }

  function clearInputs(markInvalid) {
    inputs.forEach((el) => {
      el.value = '';
      el.classList.remove('filled');
      el.classList.toggle('invalid', !!markInvalid);
    });
  }

  function fillCode(raw) {
    const digits = String(raw || '').replace(/\D/g, '').slice(0, 6);
    inputs.forEach((el, idx) => {
      el.value = digits[idx] || '';
      el.classList.toggle('filled', !!el.value);
      el.classList.remove('invalid');
    });
    inputs[Math.min(digits.length, 5)].focus();
    return digits.length;
  }

  inputs.forEach((el, idx) => {
    el.addEventListener('input', () => {
      const digits = el.value.replace(/\D/g, '');
      el.classList.remove('invalid');
      if (digits.length > 1) {
        if (digits.length >= 6) {
          fillCode(digits);
        } else {
          el.value = digits.slice(-1);
          el.classList.add('filled');
          if (idx < 5) inputs[idx + 1].focus();
        }
        showAlert('', '');
        return;
      }
      el.value = digits;
      el.classList.toggle('filled', !!digits);
      showAlert('', '');
      if (digits && idx < 5) inputs[idx + 1].focus();
    });

    el.addEventListener('keydown', (e) => {
      if (e.key === 'Backspace') {
        if (!el.value && idx > 0) {
          inputs[idx - 1].value = '';
          inputs[idx - 1].classList.remove('filled');
          inputs[idx - 1].focus();
          e.preventDefault();
        } else {
          el.classList.remove('filled');
        }
      } else if (e.key === 'ArrowLeft' && idx > 0) {
        inputs[idx - 1].focus();
        e.preventDefault();
      } else if (e.key === 'ArrowRight' && idx < 5) {
        inputs[idx + 1].focus();
        e.preventDefault();
      }
    });

    el.addEventListener('paste', (e) => {
      e.preventDefault();
      const text = (e.clipboardData || window.clipboardData).getData('text');
      if (text) {
        fillCode(text);
        showAlert('', '');
      }
    });

    el.addEventListener('focus', () => el.select());
  });

  function stopTtlTimer() {
    if (ttlTimer) {
      clearInterval(ttlTimer);
      ttlTimer = null;
    }
  }

  function startTtlTimer(expiresInSec) {
    stopTtlTimer();
    sessionExpiresAt = Date.now() + Math.max(0, Number(expiresInSec) || 0) * 1000;
    const tick = () => {
      const left = Math.ceil((sessionExpiresAt - Date.now()) / 1000);
      mTtl.textContent = formatDuration(left);
      if (left <= 0) {
        stopTtlTimer();
        setBadge('error', '会话已过期');
        mPaired.textContent = '已过期';
        mPaired.className = 'metric-val err';
      }
    };
    tick();
    ttlTimer = setInterval(tick, 1000);
  }

  function handleSessionExpired() {
    sessionToken = '';
    stopTtlTimer();
    setBadge('error', '会话已失效');
    mPaired.textContent = '需重新配对';
    mPaired.className = 'metric-val err';
    mTtl.textContent = '已失效';
    submitLabel.textContent = '重新配对';
    showAlert('err', '当前会话已失效或已被设备端撤销，请输入最新 6 位配对码重新配对。');
  }

  function renderAuth(auth) {
    const ok = !!(auth && auth.available);
    authEmpty.classList.toggle('hidden', ok);
    authBody.classList.toggle('hidden', !ok);
    if (!ok) {
      authBadge.className = 'status-chip sm muted';
      authBadgeText.textContent = '未加载';
      return;
    }
    if (auth.server_url && (!serverEditedByUser || !authServer.value.trim())) {
      authServer.value = auth.server_url;
    }
    if (auth.authenticated) {
      authBadge.className = 'status-chip sm online';
      authBadgeText.textContent = '已登录';
      authUserBanner.textContent = `当前音箱已登录账号：${auth.user_id || '已认证用户'}`;
      authUserBanner.className = 'alert show ok';
      authSubmitLabel.textContent = '重新登录 / 切换账号';
    } else {
      authBadge.className = 'status-chip sm waiting';
      authBadgeText.textContent = '未登录';
      authUserBanner.className = 'alert hidden';
      authSubmitLabel.textContent = '登录音箱';
    }
  }

  function renderUi(ui) {
    const ok = !!(ui && ui.available);
    uiEmpty.classList.toggle('hidden', ok);
    uiBody.classList.toggle('hidden', !ok);
    if (!ok) {
      uiBadge.className = 'status-chip sm muted';
      uiBadgeText.textContent = '未加载';
      return;
    }
    const mode = ui.layout_mode || 'rail';
    const dock = ui.dock_position || 'left';
    const theme = ui.theme || 'light_tianyi';
    let inferred = mode === 'voice' ? 'voice' : (dock === 'bottom' ? 'bottom_dock' : 'rail_left');
    presetBtns.forEach((btn) => {
      const active = btn.dataset.preset === inferred;
      btn.classList.toggle('active', active);
    });
    themeBtns.forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.theme === theme);
    });
    const modeLabel = mode === 'voice' ? '远场语音' : (dock === 'bottom' ? '底部栏' : '左侧栏');
    const themeLabel = theme === 'dark_moonlight' ? '深色' : '浅色';
    uiBadge.className = 'status-chip sm online';
    uiBadgeText.textContent = `${modeLabel} · ${themeLabel}`;
  }

  function renderHealth(health) {
    const ok = !!(health && health.available);
    healthEmpty.classList.toggle('hidden', ok);
    healthBody.classList.toggle('hidden', !ok);
    if (!ok) return;

    const hasTemp = health.has_temp !== false && typeof health.soc_temp_celsius === 'number' && health.soc_temp_celsius > -200;
    hTemp.textContent = hasTemp ? health.soc_temp_celsius.toFixed(1) + '℃' : '--';
    hTemp.className = 'metric-val ' + (hasTemp && health.soc_temp_celsius >= 75 ? 'err' : 'accent');

    const hasRam = health.has_ram !== false && Number(health.mem_total_kib) > 0;
    if (hasRam) {
      hMem.textContent = formatGiBFromKiB(health.mem_available_kib);
      hMemSub.textContent = '总计 ' + formatGiBFromKiB(health.mem_total_kib);
    } else {
      hMem.textContent = '--';
      hMemSub.textContent = '总计 --';
    }

    const alsaOk = !!health.alsa_devices_present;
    hAlsa.textContent = alsaOk ? '已就绪' : '未检测';
    hAlsa.className = 'metric-val ' + (alsaOk ? 'ok' : 'warn');

    const hasDisk = health.has_disk !== false && Number(health.disk_available_bytes) > 0;
    hDiskRow.classList.toggle('hidden', !hasDisk);
    if (hasDisk) hDisk.textContent = formatBytes(health.disk_available_bytes);
  }

  async function refreshStatus() {
    if (!sessionToken) return;
    refreshBtn.disabled = true;
    refreshBtn.textContent = '正在同步…';
    try {
      const res = await fetch('/api/status', {
        headers: { Authorization: 'Bearer ' + sessionToken },
        cache: 'no-store'
      });
      const data = await res.json().catch(() => ({}));
      if (!res.ok) {
        if (res.status === 401) {
          handleSessionExpired();
          return;
        }
        showAlert('err', mapError(data.error, res.status));
        return;
      }
      const dev = data.device || {};
      const running = !!dev.running;
      const paired = !!dev.paired;
      mService.textContent = running ? '运行中' : '已停止';
      mService.className = 'metric-val ' + (running ? 'ok' : 'err');
      mPaired.textContent = paired ? '已配对' : '未配对';
      mPaired.className = 'metric-val ' + (paired ? 'accent' : 'err');
      metaSync.textContent = formatTime(new Date());
      rawJson.textContent = JSON.stringify(data, null, 2);
      setBadge(paired ? 'online' : 'waiting', paired ? '已配对' : '未配对');

      renderAuth(data.auth);
      renderUi(data.ui);
      renderHealth(data.health);
    } catch (_) {
      showAlert('err', '无法连接到设备，请确认手机与设备处于同一局域网。');
    } finally {
      refreshBtn.disabled = false;
      refreshBtn.textContent = '刷新设备状态';
    }
  }

  form.addEventListener('submit', async (e) => {
    e.preventDefault();
    const code = getCode();
    if (code.length !== 6) {
      inputs.forEach((el) => el.classList.toggle('invalid', !el.value));
      showAlert('err', '请输入完整的 6 位数字配对码。');
      const firstEmpty = inputs.find((el) => !el.value);
      if (firstEmpty) firstEmpty.focus();
      return;
    }

    const renewing = !!sessionToken;
    submitBtn.disabled = true;
    submitLabel.textContent = renewing ? '正在续期会话…' : '正在验证配对码…';
    showAlert('', '');

    try {
      const payload = renewing ? { code, token: sessionToken } : { code };
      const res = await fetch('/pair', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(payload)
      });
      const data = await res.json().catch(() => ({}));
      clearInputs(!res.ok);

      if (!res.ok) {
        showAlert('err', mapError(data.error, res.status));
        if (!sessionToken) setBadge('waiting', '等待配对');
        inputs[0].focus();
        return;
      }

      sessionToken = data.token || '';
      metaAuth.textContent = (data.token_type || 'Bearer') + ' 会话令牌';
      startTtlTimer(data.expires_in);
      remoteConsole.classList.remove('hidden');
      step1Desc.textContent = '当前会话已生效。如需续期或重新配对，请输入设备刷新后的新 6 位配对码。';
      submitLabel.textContent = '已完成配对（用新码续期）';
      showAlert('ok', renewing ? '会话续期成功，旧令牌已自动吊销。' : '配对验证通过，已解锁远程登录与设备控制。');
      await refreshStatus();
    } catch (_) {
      showAlert('err', '网络请求失败，请确认手机与设备位于同一局域网。');
    } finally {
      submitBtn.disabled = false;
      if (!sessionToken) submitLabel.textContent = '确认配对';
    }
  });

  authForm.addEventListener('submit', async (e) => {
    e.preventDefault();
    if (!sessionToken) {
      showBoxAlert(authFeedback, 'err', '请先完成上方 6 位配对码验证。');
      return;
    }
    const server_url = authServer.value.trim();
    const username = authUser.value.trim();
    const password = authPass.value;
    if (!server_url || !username || !password) {
      showBoxAlert(authFeedback, 'err', '请完整填写服务器地址、用户名和密码。');
      return;
    }
    if (!/^https?:\/\//i.test(server_url)) {
      showBoxAlert(authFeedback, 'err', '服务器地址需以 http:// 或 https:// 开头。');
      return;
    }

    authSubmitBtn.disabled = true;
    authSubmitLabel.textContent = '正在登录音箱…';
    showBoxAlert(authFeedback, '', '');

    try {
      const res = await fetch('/api/auth/login', {
        method: 'POST',
        headers: {
          'Content-Type': 'application/json',
          Authorization: 'Bearer ' + sessionToken
        },
        body: JSON.stringify({ server_url, username, password })
      });
      authPass.value = '';
      const data = await res.json().catch(() => ({}));
      if (!res.ok) {
        if (res.status === 401) {
          handleSessionExpired();
          return;
        }
        showBoxAlert(authFeedback, 'err', mapError(data.error, res.status));
        return;
      }
      showBoxAlert(authFeedback, 'ok', `音箱登录成功（用户：${data.user_id || username}）`);
      await refreshStatus();
    } catch (_) {
      authPass.value = '';
      showBoxAlert(authFeedback, 'err', '无法连接到设备，请检查局域网连接后重试。');
    } finally {
      authSubmitBtn.disabled = false;
      if (authBadgeText.textContent !== '已登录') authSubmitLabel.textContent = '登录音箱';
    }
  });

  async function sendUiControl(body, clickedPreset) {
    if (!sessionToken) {
      showBoxAlert(uiFeedback, 'err', '请先完成配对。');
      return;
    }
    const allBtns = presetBtns.concat(themeBtns);
    allBtns.forEach((b) => { b.disabled = true; });
    showBoxAlert(uiFeedback, '', '');
    try {
      const res = await fetch('/api/ui/control', {
        method: 'POST',
        headers: {
          'Content-Type': 'application/json',
          Authorization: 'Bearer ' + sessionToken
        },
        body: JSON.stringify(body)
      });
      const data = await res.json().catch(() => ({}));
      if (!res.ok) {
        if (res.status === 401) {
          handleSessionExpired();
          return;
        }
        showBoxAlert(uiFeedback, 'err', mapError(data.error, res.status));
        return;
      }
      renderUi({
        available: true,
        layout_mode: data.layout_mode,
        dock_position: data.dock_position,
        navigation: data.navigation,
        theme: data.theme
      });
      if (clickedPreset) {
        presetBtns.forEach((btn) => btn.classList.toggle('active', btn.dataset.preset === clickedPreset));
      }
      showBoxAlert(uiFeedback, 'ok', '已切换并持久化保存至设备。');
    } catch (_) {
      showBoxAlert(uiFeedback, 'err', '控制指令发送失败，请检查局域网连接。');
    } finally {
      allBtns.forEach((b) => { b.disabled = false; });
    }
  }

  presetBtns.forEach((btn) => {
    btn.addEventListener('click', () => sendUiControl({ preset: btn.dataset.preset }, btn.dataset.preset));
  });
  themeBtns.forEach((btn) => {
    btn.addEventListener('click', () => sendUiControl({ theme: btn.dataset.theme }, ''));
  });

  refreshBtn.addEventListener('click', refreshStatus);

  logoutBtn.addEventListener('click', () => {
    sessionToken = '';
    stopTtlTimer();
    remoteConsole.classList.add('hidden');
    clearInputs(false);
    authPass.value = '';
    setBadge('waiting', '等待配对');
    step1Desc.textContent = '请输入音箱屏幕上显示的 6 位数字配对码，建立局域网加密会话后即可远程登录与控制设备。';
    submitLabel.textContent = '确认配对';
    showAlert('info', '已清除本页本地会话令牌，如需再次连接请重新输入配对码。');
    inputs[0].focus();
  });

  const params = new URLSearchParams(window.location.search);
  const prefill = params.get('code');
  if (prefill && fillCode(prefill) === 6) {
    step1Desc.textContent = '已从二维码链接自动填入 6 位配对码，点击下方按钮确认配对。';
    if (window.history && window.history.replaceState) {
      window.history.replaceState({}, '', window.location.pathname);
    }
  } else {
    inputs[0].focus();
  }
})();
</script>
</body>
</html>
)HTML";

} // namespace agentluo::pairing_detail
