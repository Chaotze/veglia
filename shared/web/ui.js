/* ui.js — Veglia 三端共享前端工具（主题、格式化、API、WebSocket、卡片隐藏、spark 图）
   依赖 echarts（由页面在 ui.js 之前加载）。 */
(function () {
  const $ = id => document.getElementById(id);
  const esc = s => String(s ?? '').replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));

  // ---------- 主题：自动 / 亮 / 暗 ----------
  const mql = window.matchMedia ? window.matchMedia('(prefers-color-scheme: dark)') : null;
  const prefNow = () => document.documentElement.dataset.themePref || 'auto';
  const effTheme = () => prefNow() === 'auto' ? (mql && mql.matches ? 'dark' : 'light') : prefNow();
  function syncTheme() {
    document.documentElement.dataset.theme = effTheme();
    for (const b of document.querySelectorAll('#themeSeg button')) b.classList.toggle('on', b.dataset.pref === prefNow());
  }
  function setPref(p) {
    document.documentElement.dataset.themePref = p;
    try { localStorage.setItem('veglia-theme', p); } catch (e) {}
    syncTheme();
    window.dispatchEvent(new CustomEvent('veglia-theme-change'));
  }
  function initTheme() {
    for (const b of document.querySelectorAll('#themeSeg button')) b.addEventListener('click', () => setPref(b.dataset.pref));
    if (mql) {
      const onSys = () => {
        if (prefNow() === 'auto') {
          syncTheme();
          window.dispatchEvent(new CustomEvent('veglia-theme-change'));
        }
      };
      mql.addEventListener ? mql.addEventListener('change', onSys) : mql.addListener(onSys);
    }
    syncTheme();
  }

  // ---------- 图表配色（三端字段并集） ----------
  function chartColors() {
    const dark = effTheme() === 'dark';
    return {
      dark,
      accent: dark ? '#4589ff' : '#0f62fe',
      line: dark ? '#4589ff' : '#0f62fe',
      area: dark ? 'rgba(69,137,255,.18)' : 'rgba(15,98,254,.10)',
      areaTop: dark ? 'rgba(69,137,255,.20)' : 'rgba(15,98,254,.12)',
      violet: dark ? '#be95ff' : '#8a3ffc',
      history: dark ? '#a8a8a8' : '#525252',
      band: dark ? 'rgba(69,137,255,.16)' : 'rgba(15,98,254,.10)',
      text3: '#8d8d8d',
      grid: dark ? '#393939' : '#e0e0e0',
      axis: '#8d8d8d',
      tipBg: dark ? '#262626' : '#ffffff',
      tipBorder: dark ? '#525252' : '#e0e0e0',
      tipText: dark ? '#f4f4f4' : '#161616',
      handle: dark ? '#525252' : '#8d8d8d',
    };
  }

  // ---------- 格式化 ----------
  const fmtUptime = s => s < 60 ? `${s.toFixed(0)}s` : s < 3600 ? `${Math.floor(s / 60)}m${String(Math.floor(s % 60)).padStart(2, '0')}s` : `${Math.floor(s / 3600)}h${String(Math.floor(s % 3600 / 60)).padStart(2, '0')}m`;
  const fmtTs = t => new Date(t * 1000).toTimeString().slice(0, 8);
  const fmtVal = (v, dec) => {
    if (typeof v === 'boolean') return v ? 'ON' : 'OFF';
    if (dec === undefined) dec = 2;
    if (Math.abs(v) >= 1e6) return v.toExponential(2);
    return dec === 0 ? Math.round(v).toString() : Number(v).toFixed(Math.min(dec ?? 2, 6));
  };
  const fmtValFull = (v, dec = 2) => Number(v).toFixed(Math.min(dec, 6));
  const seriesShortName = series => { const p = String(series || '').split('/'); return p[2] || series; };

  // ---------- API：api('GET', '/api/x', body) 或 api('/api/x') ----------
  const api = async (a, b, c) => {
    let method = 'GET', path = a, body;
    if (b !== undefined || !String(a).startsWith('/')) { method = a; path = b; body = c; }
    const r = await fetch(path, { method, headers: { 'Content-Type': 'application/json' }, body: body ? JSON.stringify(body) : undefined });
    const j = await r.json();
    if (!r.ok) throw new Error(j.error || r.statusText);
    return j;
  };

  // ---------- WebSocket（自动重连） ----------
  function connectWS(onMessage) {
    let ws;
    const open = () => {
      ws = new WebSocket((location.protocol === 'https:' ? 'wss://' : 'ws://') + location.host + '/ws');
      ws.onmessage = e => { try { onMessage(JSON.parse(e.data)); } catch (err) { console.error(err); } };
      ws.onclose = () => setTimeout(open, 1500);
      ws.onerror = () => ws.close();
    };
    open();
    return () => ws;
  }

  // ---------- 卡片隐藏 ----------
  const XICON = '<svg viewBox="0 0 32 32" fill="none" stroke="currentColor" stroke-width="3" stroke-linecap="round"><path d="M8 8l16 16M24 8L8 24"/></svg>';
  const TILE_X = '<button class="tile-x" title="隐藏此卡片（不影响数据）" aria-label="隐藏"><svg viewBox="0 0 32 32" fill="none" stroke="currentColor" stroke-width="3" stroke-linecap="round"><path d="M8 8l16 16M24 8L8 24"/></svg></button>';
  function loadHidden(key) {
    try { return new Set(JSON.parse(localStorage.getItem(key) || '[]')); } catch (e) { return new Set(); }
  }
  function saveHidden(key, set) {
    try { localStorage.setItem(key, JSON.stringify([...set])); } catch (e) {}
  }
  // opts: {gridId, noteId?, hidden, cards, noun, label(id), onRestore(id)}
  function renderHiddenNote(opts) {
    const grid = $(opts.gridId);
    const noteId = opts.noteId || 'hiddenNote';
    let note = document.getElementById(noteId);
    const ids = [...opts.hidden].filter(id => opts.cards.has(id));
    if (!ids.length) { if (note) note.remove(); return; }
    if (!note) { note = document.createElement('div'); note.id = noteId; note.className = 'hidden-note'; grid.appendChild(note); }
    note.innerHTML = `已隐藏 ${ids.length} 个${opts.noun || '指标'}：` + ids.map(id => `<button class="chip-restore" data-id="${esc(id)}">${esc(opts.label ? opts.label(id) : id)} ${XICON}</button>`).join(' ');
    note.querySelectorAll('.chip-restore').forEach(b => b.addEventListener('click', () => opts.onRestore(b.dataset.id)));
  }

  // ---------- spark 折线图 ----------
  // meta 可选：{dec, unit}；无 meta 时按 2 位小数且不显示单位
  function sparkOption(meta) {
    const C = chartColors();
    meta = meta || {};
    return {
      animation: false, grid: { left: 2, right: 2, top: 4, bottom: 2 },
      tooltip: {
        trigger: 'axis', backgroundColor: C.tipBg, borderColor: C.tipBorder, borderWidth: 1,
        textStyle: { color: C.tipText, fontSize: 12 }, extraCssText: 'border-radius:0',
        formatter: p => {
          const val = p[0].value[1];
          const unit = meta.unit ? ' ' + esc(meta.unit) : '';
          return `${fmtTs(p[0].value[0])}<br/><b>${fmtVal(val, meta.dec)}</b>${unit}`;
        }
      },
      xAxis: { type: 'time', show: false, min: 'dataMin', max: 'dataMax' },
      yAxis: { type: 'value', scale: true, show: false },
      series: [{
        type: 'line', showSymbol: false, smooth: 0.25, lineStyle: { width: 1.5, color: C.accent },
        areaStyle: { color: new echarts.graphic.LinearGradient(0, 0, 0, 1, [{ offset: 0, color: C.area }, { offset: 1, color: 'rgba(0,0,0,0)' }]) },
        data: []
      }]
    };
  }

  // ---------- 图表刷新节流 ----------
  function chartFlusher(cards) {
    let t = 0;
    const flush = () => { t = 0; for (const c of cards.values()) c.chart && c.chart.setOption({ series: [{ data: c.data }] }); };
    return () => { if (!t) t = setTimeout(flush, 220); };
  }

  // ---------- 简单事件流（发布端） ----------
  function feedEvent(ulId, text, kind = '') {
    const ul = $(ulId);
    if (!ul) return;
    const li = document.createElement('li');
    li.className = kind;
    li.innerHTML = `<time>${new Date().toTimeString().slice(0, 8)}</time><b>${kind === 'err' ? '错误' : kind === 'ok' ? '完成' : '信息'}</b><span>${esc(text)}</span>`;
    ul.prepend(li);
    while (ul.children.length > 30) ul.lastChild.remove();
  }

  window.VegliaUI = {
    $, esc, initTheme, prefNow, effTheme, syncTheme, setPref, chartColors,
    fmtUptime, fmtTs, fmtVal, fmtValFull, seriesShortName, api, connectWS,
    XICON, TILE_X, loadHidden, saveHidden, renderHiddenNote, sparkOption, chartFlusher, feedEvent,
  };
})();
