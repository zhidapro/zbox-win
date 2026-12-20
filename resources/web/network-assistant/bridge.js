'use strict';

// The renderer submits catalog IDs. Only the native service knows how to
// reach a provider, and a cancelled batch cannot publish late replies.
(() => {
  const api = window.toolbox;
  const request = data => api.assistant.request(data);
  const emit = event => window.networkEvent(event);
  const batches = new Map();
  let context, preferences, sequence = 0;

  function configuration() {
    const {autoCheck, hideIP, timeout} = preferences;
    const seconds = Number(timeout);
    return {
      theme: context.theme, language: context.language, skin: context.skin,
      autoCheck: autoCheck === 'true', hideIP: hideIP === 'true',
      timeout: [3, 5, 10, 15].includes(seconds) ? seconds : 5
    };
  }

  async function ready() {
    let initialized = false;
    const changed = () => { if (initialized) emit({type: 'settings', ...configuration()}); };
    api.onContextChanged(value => { context = value; changed(); });
    api.settings.onChanged(value => { preferences = value; changed(); });
    try {
      const [initial, settings, catalog] = await Promise.all([
        api.getContext(), api.settings.get(), request({action: 'ready'})
      ]);
      context ??= initial;
      preferences ??= settings;
      initialized = true;
      emit({type: 'init', ...configuration(), ...catalog});
    } catch {
      document.getElementById('app').textContent = context?.language === 'en'
        ? 'Could not load network settings or site list. Reopen this light app.'
        : '无法读取网络设置或网站列表，请重新打开轻应用。';
    }
  }

  function localized(result, language) {
    let country = result.country;
    const code = result.countryCode || (!country && !result.city && result.traceRegion);
    if (/^[A-Z]{2}$/.test(code)) {
      try {
        country = new Intl.DisplayNames([language], {type: 'region', fallback: 'none'}).of(code) || country;
      } catch { /* Keep the provider's country name on older WebView2 builds. */ }
    }
    return {...result, location: [country, result.city].filter(Boolean).join(' · ')};
  }

  async function run(page, ids) {
    if (batches.has(page)) return;
    const batch = ++sequence;
    batches.set(page, batch);
    const {timeout, language} = configuration();
    const pending = ids.values();
    const active = () => batches.get(page) === batch;
    async function worker() {
      while (active()) {
        const {value: id, done} = pending.next();
        if (done) return;
        let result;
        try {
          result = localized(await request({action: 'probe', page, batch, id}), language);
        } catch {
          result = {error: 'failed'};
        }
        if (active()) emit({...result, type: 'result', page, id});
      }
    }
    let cancelled = true;
    try {
      await request({action: 'begin', page, batch, ids, timeout});
      await Promise.all(Array.from({length: Math.min(ids.length, 6)}, worker));
      cancelled = false;
    } catch (error) {
      if (active()) throw error;
    } finally {
      await request({action: 'end', page, batch}).catch(() => {});
      if (active()) {
        batches.delete(page);
        emit({type: 'finish', page, cancelled});
      }
    }
  }

  function help() {
    const en = context.language === 'en';
    document.getElementById('help-title').textContent = en ? 'About network checks' : '检测说明';
    document.getElementById('help-text').textContent = en
      ? 'Local IP, subnet mask and gateway come from your Wi-Fi or Ethernet adapter. Internet checks contact third-party services. Public IPs are sent to IP.SB for location lookup.\n\nSplit routing tests the filtered sites and groups the exact IPv4 or IPv6 addresses they report. A proxy can use a different IP version. Times measure HTTPS requests. Hiding affects display and copying only.'
      : '本机 IP、子网掩码和网关从当前 Wi-Fi 或有线网卡读取。公网查询和连通性检测会访问第三方服务，查询归属地时会将公网 IP 发给 IP.SB。\n\n网站分流只检测筛选出的网站，按网站返回的完整 IPv4 或 IPv6 地址分组。代理可能使用不同的出口协议。响应时间为 HTTPS 请求耗时。隐藏信息仅影响显示和复制。';
    document.getElementById('help-close').textContent = en ? 'OK' : '知道了';
    document.getElementById('help').showModal();
  }

  window.networkBridge = ({action, page, ids, text}) => {
    switch (action) {
      case 'ready': return ready();
      case 'help': return help();
      case 'copy':
        return api.clipboard.writeText(text).then(
          () => emit({type: 'copied', success: true}),
          () => emit({type: 'copied', success: false}));
      case 'run': return run(page, ids).catch(() => window.showFeedback(
        context.language === 'en' ? 'Could not start the check' : '无法启动检测', true));
      case 'cancel': {
        const batch = batches.get(page);
        if (!batch) return;
        batches.delete(page);
        emit({type: 'finish', page, cancelled: true});
        return request({action: 'end', page, batch}).catch(() => {});
      }
    }
  };
})();
