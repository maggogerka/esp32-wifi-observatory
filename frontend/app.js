(function () {
  const state = {
    system: null,
    scan: { access_points: [] },
    channels: { channels: [] },
    events: { events: [] },
    config: null,
    selectedBssid: null,
    history: null,
    sortKey: 'rssi',
    sortDir: -1,
    lastRefreshMs: 0
  };

  const $ = (selector) => document.querySelector(selector);
  const $$ = (selector) => Array.from(document.querySelectorAll(selector));
  const charts = window.ObservatoryCharts || {
    drawChannels() {},
    drawSpectrum() {},
    drawHistory() {}
  };

  window.addEventListener('error', (event) => {
    const target = $('#last-update');
    if (target) {
      target.textContent = `UI error: ${event.message}`;
    }
  });

  function formatBytes(value) {
    if (value == null) return '-';
    if (value < 1024) return `${value} B`;
    if (value < 1024 * 1024) return `${Math.round(value / 1024)} KB`;
    return `${(value / 1024 / 1024).toFixed(1)} MB`;
  }

  function formatMs(value) {
    if (!value) return '-';
    const seconds = Math.floor(value / 1000);
    const minutes = Math.floor(seconds / 60);
    const rest = seconds % 60;
    return `${minutes}:${String(rest).padStart(2, '0')}`;
  }

  function signalClass(rssi) {
    if (rssi >= -59) return 'signal-good';
    if (rssi >= -74) return 'signal-fair';
    return 'signal-weak';
  }

  async function api(path, options) {
    const response = await fetch(path, Object.assign({ cache: 'no-store' }, options || {}));
    const json = await response.json();
    if (!response.ok) {
      const message = json && json.error ? json.error.message : response.statusText;
      throw new Error(message);
    }
    return json;
  }

  async function refreshData() {
    try {
      const [system, scan, channels, events, config] = await Promise.all([
        api('/api/v1/system'),
        api('/api/v1/scan/latest'),
        api('/api/v1/channels'),
        api('/api/v1/events'),
        api('/api/v1/config')
      ]);
      state.system = system;
      state.scan = scan;
      state.channels = channels;
      state.events = events;
      state.config = config;
      state.lastRefreshMs = Date.now();
      renderAll();
      if (state.selectedBssid) {
        loadHistory(state.selectedBssid);
      }
    } catch (error) {
      setBadge($('#scanner-state'), 'error', 'API error');
      $('#last-update').textContent = error.message;
    }
  }

  async function loadHistory(bssid) {
    try {
      state.history = await api(`/api/v1/history?bssid=${encodeURIComponent(bssid)}&limit=60`);
      renderDetail();
    } catch (error) {
      state.history = null;
      renderDetail();
    }
  }

  function setBadge(element, tone, text) {
    element.className = `badge ${tone}`;
    element.textContent = text;
  }

  function renderCards() {
    const aps = state.scan.access_points || [];
    const uniqueSsids = new Set(aps.map((ap) => ap.ssid).filter((ssid) => ssid && ssid !== '<hidden>'));
    const strongest = aps.reduce((best, ap) => (!best || ap.rssi > best.rssi ? ap : best), null);

    $('#metric-aps').textContent = aps.length;
    $('#metric-ssids').textContent = uniqueSsids.size;
    $('#metric-strongest').textContent = strongest ? `${strongest.rssi} dBm` : '-';
    $('#metric-channel').textContent = state.channels.recommended_channel || '-';
    $('#metric-events').textContent = (state.events.events || []).length;
    $('#metric-heap').textContent = state.system ? formatBytes(state.system.runtime.free_heap) : '-';

    if (state.system) {
      $('#device-name').textContent = state.system.device.name;
      const scannerState = state.system.scanner.state === 'scanning' ? 'Scanning' : 'Idle';
      setBadge($('#scanner-state'), scannerState === 'Scanning' ? 'warn' : 'good', scannerState);
    }
    $('#last-update').textContent = state.lastRefreshMs ? `Updated ${new Date(state.lastRefreshMs).toLocaleTimeString()}` : 'Waiting for data';
  }

  function fillChannelFilter() {
    const select = $('#filter-channel');
    if (select.children.length > 1) return;
    for (let channel = 1; channel <= 13; channel++) {
      const option = document.createElement('option');
      option.value = String(channel);
      option.textContent = `Channel ${channel}`;
      select.appendChild(option);
    }
  }

  function filteredAps() {
    const text = $('#filter-text').value.trim().toLowerCase();
    const channel = $('#filter-channel').value;
    const security = $('#filter-security').value;
    const minRssi = Number($('#filter-rssi').value);
    const showHidden = $('#filter-hidden').checked;

    return (state.scan.access_points || []).filter((ap) => {
      const searchable = `${ap.ssid} ${ap.bssid}`.toLowerCase();
      if (text && !searchable.includes(text)) return false;
      if (channel && String(ap.channel) !== channel) return false;
      if (security && ap.auth !== security) return false;
      if (ap.rssi < minRssi) return false;
      if (!showHidden && ap.ssid === '<hidden>') return false;
      return true;
    }).sort((a, b) => {
      const left = a[state.sortKey];
      const right = b[state.sortKey];
      if (typeof left === 'number' && typeof right === 'number') {
        return (left - right) * state.sortDir;
      }
      return String(left).localeCompare(String(right)) * state.sortDir;
    });
  }

  function renderTable() {
    const tbody = $('#ap-table');
    tbody.textContent = '';
    const aps = filteredAps();
    if (aps.length === 0) {
      const row = document.createElement('tr');
      row.innerHTML = '<td colspan="9" class="empty">No access points</td>';
      tbody.appendChild(row);
      return;
    }

    aps.forEach((ap) => {
      const row = document.createElement('tr');
      if (ap.bssid === state.selectedBssid) row.classList.add('selected');
      row.innerHTML = `
        <td>${escapeHtml(ap.ssid)}</td>
        <td class="mono">${ap.bssid}</td>
        <td class="mono ${signalClass(ap.rssi)}">${ap.rssi}</td>
        <td class="mono">${ap.channel}</td>
        <td>${ap.width}</td>
        <td>${ap.auth}</td>
        <td>${(ap.phy || []).join('/') || 'unknown'}</td>
        <td>${ap.wps ? 'yes' : 'no'}</td>
        <td class="mono">${ap.seen_count}</td>
      `;
      row.addEventListener('click', () => {
        state.selectedBssid = ap.bssid;
        loadHistory(ap.bssid);
        renderTable();
      });
      tbody.appendChild(row);
    });
  }

  function renderChannels() {
    const tbody = $('#channel-table');
    tbody.textContent = '';
    (state.channels.channels || []).forEach((ch) => {
      const row = document.createElement('tr');
      row.innerHTML = `
        <td class="mono">${ch.channel}</td>
        <td class="mono">${ch.ap_count}</td>
        <td class="mono">${ch.strongest_rssi == null ? '-' : `${ch.strongest_rssi} dBm`}</td>
        <td class="mono">${ch.wide_channel_count}</td>
        <td class="mono">${ch.observed_interference}%</td>
        <td class="mono">${ch.stability}%</td>
        <td>${ch.rating}</td>
      `;
      tbody.appendChild(row);
    });

    charts.drawChannels($('#channel-chart'), state.channels.channels || [], state.channels.recommended_channel);
    charts.drawSpectrum($('#spectrum-chart'), state.scan.access_points || []);
  }

  function renderEvents() {
    const list = $('#events-list');
    list.textContent = '';
    const events = (state.events.events || []).slice().reverse();
    if (events.length === 0) {
      list.innerHTML = '<div class="empty">No events</div>';
      return;
    }

    events.forEach((event) => {
      const item = document.createElement('div');
      item.className = `event ${event.severity}`;
      item.innerHTML = `
        <span class="event-time">${formatMs(event.timestamp_ms)}</span>
        <span class="event-type">${event.type}</span>
        <span>${escapeHtml(event.message)}</span>
      `;
      list.appendChild(item);
    });
  }

  function renderSettings() {
    if (!state.config) return;
    $('#setting-interval').value = state.config.scan_interval_ms;
    $('#setting-max-records').value = state.config.max_records;
    $('#setting-scan-mode').value = state.config.scan_mode;
    $('#setting-auto').checked = !!state.config.auto_scan_enabled;
    $('#setting-hidden').checked = !!state.config.show_hidden;
  }

  function renderDevice() {
    const root = $('#device-info');
    root.textContent = '';
    if (!state.system) return;

    const rows = [
      ['Device', state.system.device.name],
      ['Firmware', state.system.device.firmware],
      ['ESP-IDF', state.system.device.idf],
      ['Chip', state.system.device.chip],
      ['Uptime', formatMs(state.system.runtime.uptime_ms)],
      ['Free heap', formatBytes(state.system.runtime.free_heap)],
      ['Min heap', formatBytes(state.system.runtime.minimum_free_heap)],
      ['Free PSRAM', formatBytes(state.system.runtime.free_psram)],
      ['Last scan', state.system.scanner.last_scan_id],
      ['Scan duration', `${state.system.scanner.last_scan_duration_ms} ms`],
      ['Scanner', state.system.scanner.state],
      ['Last error', state.system.scanner.last_error]
    ];

    rows.forEach(([label, value]) => {
      const item = document.createElement('div');
      item.className = 'kv';
      item.innerHTML = `<span>${label}</span><strong>${escapeHtml(String(value))}</strong>`;
      root.appendChild(item);
    });
  }

  function renderDetail() {
    const body = $('#detail-body');
    const ap = (state.scan.access_points || []).find((item) => item.bssid === state.selectedBssid);
    if (!state.selectedBssid || !ap) {
      body.textContent = state.selectedBssid ? 'Selected AP is not visible in the latest scan' : 'Select a BSSID';
      charts.drawHistory($('#history-chart'), []);
      return;
    }

    const history = state.history || {};
    body.innerHTML = `
      <div class="detail-grid">
        <div class="kv"><span>SSID</span><strong>${escapeHtml(ap.ssid)}</strong></div>
        <div class="kv"><span>BSSID</span><strong class="mono">${ap.bssid}</strong></div>
        <div class="kv"><span>RSSI</span><strong class="${signalClass(ap.rssi)}">${ap.rssi} dBm</strong></div>
        <div class="kv"><span>Channel</span><strong>${ap.channel} ${ap.width}</strong></div>
        <div class="kv"><span>Security</span><strong>${ap.auth}</strong></div>
        <div class="kv"><span>PHY</span><strong>${(ap.phy || []).join('/') || 'unknown'}</strong></div>
        <div class="kv"><span>Seen</span><strong>${ap.seen_count}</strong></div>
        <div class="kv"><span>Stability</span><strong>${history.stability == null ? '-' : `${history.stability}%`}</strong></div>
        <div class="kv"><span>Average</span><strong>${history.average_rssi == null ? '-' : `${history.average_rssi} dBm`}</strong></div>
        <div class="kv"><span>Min</span><strong>${history.min_rssi == null ? '-' : `${history.min_rssi} dBm`}</strong></div>
        <div class="kv"><span>Max</span><strong>${history.max_rssi == null ? '-' : `${history.max_rssi} dBm`}</strong></div>
        <div class="kv"><span>WPS</span><strong>${ap.wps ? 'yes' : 'no'}</strong></div>
      </div>
    `;
    charts.drawHistory($('#history-chart'), history.samples || []);
  }

  function renderAll() {
    fillChannelFilter();
    renderCards();
    renderTable();
    renderChannels();
    renderEvents();
    renderSettings();
    renderDevice();
    renderDetail();
  }

  function escapeHtml(value) {
    return String(value)
      .replace(/&/g, '&amp;')
      .replace(/</g, '&lt;')
      .replace(/>/g, '&gt;')
      .replace(/"/g, '&quot;')
      .replace(/'/g, '&#39;');
  }

  function connectWebSocket() {
    const protocol = location.protocol === 'https:' ? 'wss:' : 'ws:';
    const socket = new WebSocket(`${protocol}//${location.host}/ws`);

    socket.addEventListener('open', () => setBadge($('#ws-state'), 'good', 'WS connected'));
    socket.addEventListener('message', (event) => {
      try {
        const message = JSON.parse(event.data);
        if (message.type === 'scan_complete') refreshData();
      } catch (_) {
      }
    });
    socket.addEventListener('close', () => {
      setBadge($('#ws-state'), 'warn', 'WS disconnected');
      setTimeout(connectWebSocket, 3000);
    });
    socket.addEventListener('error', () => setBadge($('#ws-state'), 'error', 'WS error'));
  }

  function wireUi() {
    $$('.nav-link').forEach((button) => {
      button.addEventListener('click', () => {
        $$('.nav-link').forEach((item) => item.classList.remove('active'));
        $$('.view').forEach((item) => item.classList.remove('active'));
        button.classList.add('active');
        $(`#${button.dataset.view}`).classList.add('active');
        renderAll();
      });
    });

    ['#filter-text', '#filter-channel', '#filter-security', '#filter-rssi', '#filter-hidden'].forEach((selector) => {
      $(selector).addEventListener('input', renderTable);
      $(selector).addEventListener('change', renderTable);
    });

    $$('th[data-sort]').forEach((th) => {
      th.addEventListener('click', () => {
        const key = th.dataset.sort;
        if (state.sortKey === key) {
          state.sortDir *= -1;
        } else {
          state.sortKey = key;
          state.sortDir = key === 'rssi' ? -1 : 1;
        }
        renderTable();
      });
    });

    $('#scan-now').addEventListener('click', async () => {
      try {
        await api('/api/v1/scan', { method: 'POST' });
        setBadge($('#scanner-state'), 'warn', 'Scanning');
        setTimeout(refreshData, 800);
      } catch (error) {
        setBadge($('#scanner-state'), 'warn', 'Busy');
      }
    });

    $('#settings-form').addEventListener('submit', async (event) => {
      event.preventDefault();
      const payload = {
        scan_interval_ms: Number($('#setting-interval').value),
        max_records: Number($('#setting-max-records').value),
        scan_mode: $('#setting-scan-mode').value,
        auto_scan_enabled: $('#setting-auto').checked,
        show_hidden: $('#setting-hidden').checked
      };
      try {
        state.config = await api('/api/v1/config', {
          method: 'PUT',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(payload)
        });
        renderSettings();
      } catch (error) {
        alert(error.message);
      }
    });
  }

  wireUi();
  connectWebSocket();
  refreshData();
  setInterval(refreshData, 5000);
})();
