(function () {
  function setupCanvas(canvas) {
    const ratio = window.devicePixelRatio || 1;
    const rect = canvas.getBoundingClientRect();
    const width = Math.max(320, Math.floor(rect.width));
    const height = Math.max(220, Math.floor(canvas.clientHeight || canvas.height / ratio));

    canvas.width = width * ratio;
    canvas.height = height * ratio;
    const ctx = canvas.getContext('2d');
    ctx.setTransform(ratio, 0, 0, ratio, 0, 0);
    return { ctx, width, height };
  }

  function clear(ctx, width, height) {
    ctx.clearRect(0, 0, width, height);
    ctx.fillStyle = '#0c0f12';
    ctx.fillRect(0, 0, width, height);
  }

  function drawGrid(ctx, width, height, left, top, right, bottom) {
    ctx.strokeStyle = '#273038';
    ctx.lineWidth = 1;
    ctx.font = '12px Consolas, monospace';
    ctx.fillStyle = '#93a3ad';

    for (let i = 0; i <= 4; i++) {
      const y = top + ((height - top - bottom) * i) / 4;
      ctx.beginPath();
      ctx.moveTo(left, y);
      ctx.lineTo(width - right, y);
      ctx.stroke();
    }
  }

  function rssiToY(rssi, top, plotHeight) {
    const clamped = Math.max(-95, Math.min(-30, rssi));
    return top + ((-30 - clamped) / 65) * plotHeight;
  }

  function hashText(text) {
    let hash = 0;
    for (let i = 0; i < String(text).length; i++) {
      hash = ((hash << 5) - hash + String(text).charCodeAt(i)) | 0;
    }
    return Math.abs(hash);
  }

  function colorForAp(ap) {
    const hue = hashText(ap.ssid && ap.ssid !== '<hidden>' ? ap.ssid : ap.bssid) % 360;
    if (ap.rssi >= -59) return `hsl(${hue}, 78%, 62%)`;
    if (ap.rssi >= -74) return `hsl(${hue}, 78%, 52%)`;
    return `hsl(${hue}, 70%, 42%)`;
  }

  function formatTime(ms) {
    if (!ms) return '';
    const date = new Date(ms);
    return date.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit', second: '2-digit' });
  }

  window.ObservatoryCharts = {
    drawChannels(canvas, channels, recommended) {
      const { ctx, width, height } = setupCanvas(canvas);
      clear(ctx, width, height);
      const left = 42;
      const right = 18;
      const top = 24;
      const bottom = 34;
      const plotW = width - left - right;
      const plotH = height - top - bottom;
      drawGrid(ctx, width, height, left, top, right, bottom);

      ctx.font = '12px Consolas, monospace';
      ctx.fillStyle = '#93a3ad';
      ctx.fillText('100', 8, top + 4);
      ctx.fillText('50', 14, top + plotH / 2 + 4);
      ctx.fillText('0', 20, top + plotH + 4);

      const barGap = 5;
      const barW = Math.max(10, (plotW - barGap * 12) / 13);
      channels.forEach((ch, index) => {
        const x = left + index * (barW + barGap);
        const score = Math.max(0, Math.min(100, ch.observed_interference || 0));
        const barH = (score / 100) * plotH;
        const y = top + plotH - barH;
        const isRecommended = ch.channel === recommended;
        ctx.fillStyle = isRecommended ? '#5bd68a' : score >= 65 ? '#ff6b6b' : score >= 35 ? '#ffd166' : '#4fc3f7';
        ctx.fillRect(x, y, barW, barH);
        ctx.fillStyle = '#93a3ad';
        ctx.fillText(String(ch.channel), x + barW / 2 - 4, height - 12);
      });
    },

    drawSpectrum(canvas, aps, selectedBssid) {
      const { ctx, width, height } = setupCanvas(canvas);
      clear(ctx, width, height);
      canvas.__observatorySpectrumHits = [];
      const left = 42;
      const right = 18;
      const top = 24;
      const bottom = 34;
      const plotW = width - left - right;
      const plotH = height - top - bottom;
      drawGrid(ctx, width, height, left, top, right, bottom);

      ctx.font = '12px Consolas, monospace';
      ctx.fillStyle = '#93a3ad';
      ctx.fillText('-30', 8, top + 4);
      ctx.fillText('-60', 8, top + plotH / 2 + 4);
      ctx.fillText('-95', 8, top + plotH + 4);

      for (let ch = 1; ch <= 13; ch++) {
        const x = left + ((ch - 1) / 12) * plotW;
        ctx.fillStyle = '#93a3ad';
        ctx.fillText(String(ch), x - 4, height - 12);
      }

      aps.forEach((ap, index) => {
        const center = left + ((ap.channel - 1) / 12) * plotW;
        const y = rssiToY(ap.rssi, top, plotH);
        const widthChannels = ap.width === 'HT20' ? 2.1 : 4.2;
        const radius = (widthChannels / 12) * plotW;
        const selected = ap.bssid === selectedBssid;
        ctx.strokeStyle = selected ? '#eef4f8' : colorForAp(ap);
        ctx.lineWidth = selected ? 4 : 2;
        ctx.beginPath();
        ctx.moveTo(center - radius, top + plotH);
        ctx.quadraticCurveTo(center, y, center + radius, top + plotH);
        ctx.stroke();

        canvas.__observatorySpectrumHits.push({
          ap,
          x: center,
          y,
          radius,
          bottom: top + plotH
        });
      });
    },

    drawHistory(canvas, samples) {
      const { ctx, width, height } = setupCanvas(canvas);
      clear(ctx, width, height);
      const left = 42;
      const right = 18;
      const top = 20;
      const bottom = 28;
      const plotW = width - left - right;
      const plotH = height - top - bottom;
      drawGrid(ctx, width, height, left, top, right, bottom);

      ctx.font = '12px Consolas, monospace';
      ctx.fillStyle = '#93a3ad';
      ctx.fillText('-30', 8, top + 4);
      ctx.fillText('-60', 8, top + plotH / 2 + 4);
      ctx.fillText('-95', 8, top + plotH + 4);

      if (!samples || samples.length === 0) {
        ctx.fillStyle = '#93a3ad';
        ctx.fillText('No RSSI history', left, top + 24);
        return;
      }

      ctx.strokeStyle = '#4fc3f7';
      ctx.lineWidth = 2;
      ctx.beginPath();
      samples.forEach((sample, index) => {
        const x = left + (samples.length === 1 ? plotW : (index / (samples.length - 1)) * plotW);
        const y = rssiToY(sample.rssi, top, plotH);
        if (index === 0) {
          ctx.moveTo(x, y);
        } else {
          ctx.lineTo(x, y);
        }
      });
      ctx.stroke();

      const first = samples[0];
      const last = samples[samples.length - 1];
      ctx.fillStyle = '#93a3ad';
      ctx.fillText(formatTime(first.timestamp_ms), left, height - 8);
      const rightLabel = formatTime(last.timestamp_ms);
      ctx.fillText(rightLabel, Math.max(left, width - right - ctx.measureText(rightLabel).width), height - 8);
    }
  };
})();
