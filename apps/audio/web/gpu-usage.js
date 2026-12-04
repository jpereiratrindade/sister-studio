'use strict';
(() => {
  const host = document.getElementById('gpu-usage');
  if (!host) return;
  const history = new Map();
  const status = document.createElement('p');
  status.setAttribute('role', 'status');
  const cards = document.createElement('div');
  host.append(status, cards);
  const value = (raw, scale, unit) => typeof raw === 'number' ? `${(raw / scale).toFixed(1)} ${unit}` : 'indisponível';
  const line = text => { const node = document.createElement('p'); node.textContent = text; return node; };
  async function refresh() {
    try {
      const response = await fetch('/api/gpu/usage', {cache:'no-store'});
      if (!response.ok) throw new Error('Análise de GPU indisponível nesta instância.');
      const data = await response.json();
      if (data.error) throw new Error('Telemetria de GPU indisponível.');
      const now = Date.now();
      cards.replaceChildren();
      for (const device of data.devices) {
        const metrics = device.metrics;
        let samples = history.get(device.card) || [];
        samples = samples.filter(sample => now - sample.time < 300000);
        if (typeof metrics.busy_percent === 'number') samples.push({time:now, busy:metrics.busy_percent});
        history.set(device.card, samples);
        const mean = samples.length ? samples.reduce((sum, sample) => sum + sample.busy, 0) / samples.length : null;
        const peak = samples.length ? Math.max(...samples.map(sample => sample.busy)) : null;
        const row = document.createElement('article');
        row.append(line(`${device.card} · Atividade: ${value(metrics.busy_percent, 1, '%')} · Média: ${value(mean, 1, '%')} · Pico: ${value(peak, 1, '%')}`),
          line(`VRAM: ${value(metrics.vram_used_bytes, 1073741824, 'GiB')} / ${value(metrics.vram_total_bytes, 1073741824, 'GiB')} · Temperatura: ${value(metrics.temperature_millicelsius, 1000, '°C')} · Potência: ${value(metrics.power_microwatts, 1000000, 'W')}`));
        cards.append(row);
      }
      if (!data.devices.length) cards.append(line('Nenhuma GPU com telemetria disponível.'));
      const control = data.control;
      status.textContent = control ?
        `Última política registrada: orçamento cooperativo ${control.target_duty_percent}%. ${control.lease_held === true ? 'Inferência com admissão reservada.' : control.lease_held === false ? 'Sem admissão reservada agora.' : 'Reserva indisponível.'} Última atualização: ${new Date(control.updated_at_unix_ms).toLocaleTimeString('pt-BR')}.` :
        'Controle sem registro de execução nesta instância.';
      status.textContent += ' O orçamento não é um teto do indicador de atividade. Agendamento automático ainda não está disponível.';
    } catch (error) {
      status.textContent = error.message;
      cards.replaceChildren();
      history.clear();
    }
  }
  refresh();
  setInterval(refresh, 5000);
})();
