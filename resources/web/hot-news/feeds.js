// Feed parsing is pure apart from inert HTML parsing. Remote markup, scripts and
// images never become part of the window. Only text and validated URLs leave here.
const NewsFeeds = (() => {
  'use strict';
  const sources = {
    weibo: ['微博热搜', 'Weibo', 'https://s.weibo.com/top/summary?cate=realtimehot'],
    zhihu: ['知乎热榜', 'Zhihu', 'https://www.zhihu.com/hot'],
    baidu: ['百度热搜', 'Baidu', 'https://top.baidu.com/board?tab=realtime'],
    github: ['GitHub 热门仓库', 'GitHub Trending', 'https://github.com/trending?since=daily'],
    ai: ['AIHOT 热点', 'AIHOT', 'https://aihot.news/hot'],
    douyin: ['抖音热榜', 'Douyin', 'https://www.douyin.com/share/billboard'],
    red: ['小红书热搜', 'Xiaohongshu', 'https://www.xiaohongshu.com/explore'],
    kuaishou: ['快手热榜', 'Kuaishou', 'https://www.kuaishou.com/brilliant'],
    x: ['X 热议帖', 'X Hot Posts', 'https://x.com/'],
    sina: ['新浪新闻热榜', 'Sina News', 'https://sinanews.sina.cn/h5/top_news_list.d.html'],
    hn: ['Hacker News', 'Hacker News', 'https://news.ycombinator.com/']
  };
  const ids = Object.keys(sources);
  const home = id => sources[id][2];
  const search = {
    weibo: 'https://s.weibo.com/weibo?q=',
    baidu: 'https://www.baidu.com/s?wd=',
    douyin: 'https://www.douyin.com/search/',
    red: 'https://www.xiaohongshu.com/search_result?keyword='
  };

  function enabled(settings) {
    const order = String(settings.feedOrder || '').split(',');
    return [...new Set([...order, ...ids])].filter(id => {
      if (!ids.includes(id)) return false;
      const flag = settings['feed.' + id];
      return flag === 'true' || (flag !== 'false' && !['sina', 'hn'].includes(id));
    });
  }

  function safe(raw) {
    if (typeof raw !== 'string' || !/^https:\/\/[^/@\\%\s?#]+(?:[/?#]|$)/i.test(raw) ||
        /[\\\x00-\x20\x7f]/.test(raw) || raw.length > 8192) return;
    try {
      const url = new URL(raw);
      if (!url.port && !url.username && !url.password && url.href.length <= 8192 &&
          /\..*[a-z]$/.test(url.hostname) && !/\.(local|localhost)$/.test(url.hostname)) return url;
    } catch {}
  }

  function requireData(condition) {
    if (!condition) throw Error('invalid_data');
  }
  function recent(stamp, now, hours = 1, skew = 10) {
    const age = now - stamp;
    requireData(age >= -skew * 60000 && age <= hours * 3600000);
    return stamp;
  }
  function markup(data) {
    const inert = document.createElement('template');
    inert.innerHTML = data;
    return inert.content;
  }
  const clean = value => typeof value === 'string' ? value.trim() : '';
  const cleanTag = value => ['新', '热'].includes(value) ? value : undefined;
  const tag = code => +code === 1 ? '新' : +code === 3 ? '热' : undefined;
  function heat(n) {
    if (!Number.isSafeInteger(+n) || +n <= 0) return;
    return n < 10000 ? String(+n) : (+((n / 10000).toFixed(1))) + ' 万';
  }
  function formattedHeat(text) {
    const m = /^(\d{1,12}(?:\.\d+)?)\s*([万亿])?(?:热度)?$/.exec(text);
    if (m) return m[1] + (m[2] ? ' ' + m[2] : '');
  }

  // Check cached boards just like new ones. Keep a stable first rank per URL.
  function validate(board) {
    requireData(Array.isArray(board?.items) && Number.isFinite(board.fetched));
    const seen = new Set(), items = [];
    for (const item of board.items) {
      const title = clean(item?.title), link = safe(item?.url);
      if (!link || seen.has(link.href) || !title || [...title].length > 1000 ||
          !['article', 'search', 'topic', 'question', 'video', 'post', 'event', 'repository'].includes(item.kind)) continue;
      seen.add(link.href);
      const valid = {title, url: link.href, kind: item.kind};
      for (const key of ['metric', 'tag', 'summary']) if (clean(item[key])) valid[key] = clean(item[key]);
      if (item.post && typeof item.post.author === 'string' && typeof item.post.handle === 'string' &&
          Number.isFinite(item.post.createdAt) && Number.isSafeInteger(item.post.replyCount)) valid.post = item.post;
      items.push(valid);
    }
    requireData(items.length);
    return {items, source: clean(board.source) || undefined, fetched: board.fetched,
            published: Number.isFinite(board.published) ? board.published : undefined};
  }

  function keyword(id, word, metric, label, topic) {
    const title = clean(word);
    if (!title) return;
    const url = search[id] + encodeURIComponent(topic || title);
    return {title, url, kind: topic ? 'topic' : 'search', metric, tag: cleanTag(label)};
  }
  function ranked(id, title, href, metric, label) {
    const url = safe(href);
    if (!url || url.hostname !== new URL(home(id)).hostname) return;
    const question = id === 'zhihu';
    const pattern = question ? /^\/question\/\d{1,20}$/ : /^\/short-video\/[a-zA-Z0-9]{1,64}$/;
    if (pattern.test(url.pathname))
      return {title, url: url.origin + url.pathname, kind: question ? 'question' : 'video', metric, tag: cleanTag(label)};
  }

  function weibo(data) {
    const root = JSON.parse(data);
    requireData(root.ok === 1);
    return {items: root.data.realtime.filter(row => +row.is_ad !== 1).map(row =>
      keyword('weibo', row.word, heat(row.num), row.label_name,
              /^#.*#$/.test(row.word_scheme) ? row.word_scheme : undefined))};
  }
  function weiboEntry(title, href, n, label) {
    const query = safe(href)?.searchParams.get('q');
    return keyword('weibo', title, heat(n), label, query === '#' + clean(title) + '#' ? query : undefined);
  }
  function weiboSnapshot(data, now) {
    const board = JSON.parse(data).boards.find(row => row.platform === 'weibo');
    requireData(board.ok === true);
    const published = recent(Date.parse(board.fetched_at), now);
    const items = board.items.sort((a, b) => (a.rank ?? Infinity) - (b.rank ?? Infinity))
      .map(row => weiboEntry(row.title, row.url, row.hot, row.tag));
    return {items, published, source: 'solarhell.github.io'};
  }
  function weiboMirror(data) {
    const root = JSON.parse(data);
    requireData(root.code === 200);
    return {items: root.data.map(row => keyword('weibo', row.title, heat(row.hot_value))), source: '60s.viki.moe'};
  }

  // A mirror may show a complete historical list. Only accept a recent sync and
  // build links to the original platform, without tracking or third-party URLs.
  function mirror(id) {
    return (data, now) => {
      const prefix = {weibo: search.weibo, zhihu: 'https://www.zhihu.com/question/',
                      kuaishou: 'https://www.kuaishou.com/short-video/'}[id];
      const selector = 'a[href^="' + prefix + '"]';
      let header;
      for (const node of markup(data).querySelectorAll('p, ol')) {
        if (node.matches('p')) { header = node.textContent.trim(); continue; }
        if (!node.querySelector(selector)) continue;
        const match = /^(?:更新时间|上次更新)\s*[：:·]\s*(\d{4})\/(\d\d?)\/(\d\d?) (\d\d?):(\d\d)$/.exec(header);
        requireData(match);
        const [, y, m, d, h, min] = match.map(Number);
        const published = recent(Date.UTC(y, m - 1, d, h - 8, min), now);
        const items = [...node.querySelectorAll(':scope > li')].map(row => {
          const a = row.querySelector(selector);
          if (!a) return;
          const n = row.querySelectorAll(':scope > span')[1]?.textContent.trim(), href = a.getAttribute('href');
          return id === 'weibo' ? weiboEntry(a.textContent, href, n) : ranked(id, a.textContent, href, heat(n));
        });
        return {items, published, source: 'soso.re'};
      }
      throw Error('invalid_data');
    };
  }

  function zhihu(data) {
    // Preserve 19- and 20-digit question IDs even in older WebView2 releases.
    const json = data.replace(/"id"\s*:\s*(\d{16,20})(?=\s*[,}])|"(?:\\.|[^"\\])*"/g,
      (value, id) => id ? '"id":"' + id + '"' : value);
    const items = JSON.parse(json).data.map(({target, detail_text, card_label}) => {
      const label = card_label?.type === 'new' ? '新' : ['hot', 'boiling'].includes(card_label?.type) ? '热' : undefined;
      if (target?.title_area) return ranked('zhihu', target.title_area.text, target.link?.url,
                                          formattedHeat(target.metrics_area?.text), label);
      if (target?.type === 'question' && /^[1-9]\d{0,19}$/.test(target.id))
        return ranked('zhihu', target.title, 'https://www.zhihu.com/question/' + target.id, formattedHeat(detail_text), label);
    });
    return {items};
  }
  function kuaishou(data) {
    const payload = /window\.__APOLLO_STATE__\s*=\s*([\s\S]*?)<\/script>/.exec(data)[1];
    const suffix = payload.lastIndexOf(';(function()');
    const client = JSON.parse((suffix < 0 ? payload : payload.slice(0, suffix)).replace(/[;\s]+$/, '')).defaultClient;
    const board = client[Object.keys(client).find(key => key.startsWith('$ROOT_QUERY.visionHotRank('))];
    requireData(+board.result === 1);
    const videos = new Set(), topics = new Set();
    const items = board.items.map(ref => {
      const row = client[ref.id];
      if (!row || +row.rank === 0 || !clean(row.name) || topics.has(row.name)) return;
      const video = row.photoIds?.json?.find(v => /^[a-z0-9]{1,64}$/i.test(v) && !videos.has(v));
      if (!video) return;
      videos.add(video); topics.add(row.name);
      return ranked('kuaishou', row.name, 'https://www.kuaishou.com/short-video/' + video,
                    formattedHeat(row.hotValue), row.tagType);
    });
    return {items};
  }
  function baidu(data) {
    const root = JSON.parse(data);
    requireData(root.success === true);
    const board = root.data.cards.find(row => row.typeName === 'realtime');
    return {items: board.content.map(row => keyword('baidu', row.word, heat(row.hotScore), tag(row.hotTag))),
            published: board.updateTime * 1000};
  }
  function douyin(data) {
    const root = JSON.parse(data);
    requireData(root.status_code === 0);
    return {items: root.word_list.map(row => keyword('douyin', row.word, heat(row.hot_value), tag(row.label))),
            published: Date.parse(clean(root.active_time).replace(' ', 'T') + '+08:00')};
  }
  function red(data, now) {
    const doc = markup(data), scores = new Map();
    const graph = JSON.parse(doc.querySelector('script[type="application/ld+json"]').textContent)['@graph'];
    const list = graph.find(row => row['@type'] === 'ItemList');
    const published = recent(Date.parse(list.dateModified), now, 36, 15);
    for (const a of doc.querySelectorAll('a[href^="' + search.red + '"]')) {
      let span = a.nextElementSibling;
      if (span?.textContent.trim() === '新') span = span.nextElementSibling;
      if (span?.matches('span'))
        scores.set(safe(a.getAttribute('href'))?.searchParams.get('keyword'), formattedHeat(span.textContent.trim()));
    }
    const items = list.itemListElement.map(row => keyword('red', row.name, scores.get(clean(row.name))));
    return {items, published, source: 'xtikapi.com'};
  }

  function github(data) {
    const items = [...markup(data).querySelectorAll('.Box-row')].map(row => {
      const path = row.querySelector(':scope > h2 > a')?.getAttribute('href');
      if (!/^\/[A-Za-z0-9](?:[A-Za-z0-9-]{0,37}[A-Za-z0-9])?\/[A-Za-z0-9_.-]{1,100}$/.test(path) ||
          /\/\.{1,2}$/.test(path)) return;
      const summary = row.querySelector(':scope > p')?.textContent.trim().replace(/\s+/g, ' ');
      const daily = row.querySelector('span.float-sm-right')?.textContent.trim();
      const stars = /^(\d{1,3}(?:,\d{3})+|\d+)\s+stars? today$/.exec(daily);
      const metric = stars ? '+' + Number(stars[1].replaceAll(',', '')).toLocaleString('en-US') + ' ★' : undefined;
      return {title: path.slice(1), url: 'https://github.com' + path, kind: 'repository', summary, metric};
    });
    return {items};
  }
  function hn(data) {
    const site = home('hn');
    const items = [...markup(data).querySelectorAll('span.titleline > a[href]')].map(a => {
      const href = a.getAttribute('href'), tr = a.closest('tr');
      let url = safe(href);
      if (/^item\?id=\d+$/.test(href)) url = new URL(href, site);
      if (href.startsWith('http://') && /^\d+$/.test(tr?.id)) url = new URL('item?id=' + tr.id, site);
      if (!url) return;
      const score = /^(\d+)\s/.exec(tr?.nextElementSibling?.querySelector('span.score')?.textContent);
      return {title: a.textContent, url: url.href, kind: url.origin + url.pathname === site + 'item' ? 'post' : 'article',
              metric: score ? score[1] + ' 分' : undefined};
    });
    return {items};
  }
  function ai(data) {
    const items = JSON.parse(data).items.sort((a, b) => a.rank - b.rank).map(({title, links, sourceCount}) => {
      const metric = Number.isInteger(sourceCount) ? sourceCount + ' 个来源' : undefined;
      const original = safe(links?.original);
      if (original) {
        const isPost = original.hostname === 'x.com' && original.pathname.includes('/status/');
        return {title, url: original.href, kind: isPost ? 'post' : 'article', metric};
      }
      for (const key of ['story', 'aihot']) {
        const link = safe(links?.[key]);
        if (link?.hostname === 'aihot.news')
          return {title, url: link.href, kind: key === 'story' ? 'event' : 'article', metric};
      }
    });
    return {items};
  }
  function sina(data, now) {
    const root = JSON.parse(data);
    requireData(root.status === 0);
    const published = recent(root.data.date * 1000, now, 4);
    const items = root.data.hotList.map(({base, info}) => {
      const link = safe(clean(base?.base?.url).replace(/^http:/, 'https:'));
      if (!link || !/\.sina(?:\.com)?\.cn$/.test(link.hostname)) return;
      return {title: info?.title, url: link.href, kind: link.hostname === 'so.sina.cn' ? 'search' : 'article',
              metric: clean(info?.hotValue).replace('万', ' 万'), tag: info?.showTag?.find(Boolean)};
    });
    return {items, published};
  }

  // SoPilot's two pages use React server component records. String references
  // use hexadecimal UTF-8 byte counts and may span chunks or contain newlines.
  function posts(data, now) {
    const chunks = [], rows = [], refs = new Map();
    for (const match of data.matchAll(/<script\b[^>]*>\s*self\.__next_f\.push\((\[1,[^<]*\])\);?\s*<\/script>/g)) {
      const pair = JSON.parse(match[1]);
      requireData(pair.length === 2 && typeof pair[1] === 'string');
      chunks.push(pair[1]);
    }
    const bytes = new TextEncoder().encode(chunks.join('')), decoder = new TextDecoder('utf-8', {fatal: true});
    const part = (start, end) => decoder.decode(bytes.subarray(start, end));
    let pos = 0;
    function field(delimiter) {
      const length = bytes.subarray(pos, pos + 12).indexOf(delimiter);
      requireData(length >= 0);
      const value = part(pos, pos + length);
      pos += length + 1;
      return value;
    }
    while (pos < bytes.length) {
      const key = field(58); // :
      if (bytes[pos] === 84) { // T
        ++pos;
        const hex = field(44); // ,
        const size = parseInt(hex, 16);
        requireData(/^[\da-f]+$/i.test(hex) && size <= bytes.length - pos);
        refs.set('$' + key, part(pos, pos + size));
        pos += size;
        continue;
      }
      const newline = bytes.indexOf(10, pos);
      const record = part(pos, newline < 0 ? bytes.length : newline);
      pos = newline < 0 ? bytes.length : newline + 1;
      if (!record.startsWith('[')) continue;
      let props;
      try { props = JSON.parse(record).at(-1); } catch { continue; }
      if (props?.range !== '24h') continue;
      for (const key of ['risingTweets', 'hotTweets'])
        if (Array.isArray(props[key])) for (const row of props[key]) rows.push(row);
    }
    function resolve(value) {
      if (typeof value !== 'string') return '';
      if (value.startsWith('$$')) return clean(value.slice(1));
      return clean(value.startsWith('$') ? refs.get(value) : value);
    }
    const items = [];
    for (const row of rows) {
      if (!row) continue;
      const {id, screenName: handle, lang: language, repliesCount: replyCount, sourceUrl: url} = row;
      const createdAt = Date.parse(row.tweetCreatedAt);
      if (!['zh', 'en'].includes(language) || !Number.isSafeInteger(replyCount) || replyCount < 1 ||
          !(createdAt <= now && now - createdAt < 86400000) || typeof id !== 'string' ||
          !/^[1-9]\d{0,19}$/.test(id) || typeof handle !== 'string' || !/^[A-Za-z0-9_]{1,15}$/.test(handle) ||
          url !== 'https://x.com/' + handle + '/status/' + id) continue;
      const author = resolve(row.authorName);
      const text = resolve(row.text).replace(/https?:\/\/\s*\S+/ig, ' ').replace(/\s+/g, ' ').trim();
      if (!author || !/\p{L}/u.test(text)) continue;
      items.push({id, title: [...text].slice(0, 1000).join(''), url, kind: 'post',
                  post: {author, handle, createdAt, replyCount, language}});
    }
    return items;
  }
  function checkActive(active) {
    if (!active()) throw Error('cancelled');
  }
  const parsers = {
    weibo: [weibo, mirror('weibo'), weiboSnapshot, weiboMirror],
    zhihu: [zhihu, zhihu, mirror('zhihu')], kuaishou: [kuaishou, mirror('kuaishou')],
    baidu: [baidu], douyin: [douyin], red: [red], ai: [ai], github: [github], hn: [hn], sina: [sina]
  };
  async function load(id, request, active = () => true, now = Date.now()) {
    checkActive(active);
    if (id === 'x') {
      const pages = await Promise.all([0, 1].map(async step => {
        try { return posts(await request(id, step), now); }
        catch (error) {
          if (error.code === 'cancelled' || error.message === 'cancelled') throw error;
          return [];
        }
      }));
      checkActive(active);
      const seen = new Set();
      const items = pages.flat().sort((a, b) => b.post.replyCount - a.post.replyCount ||
        b.post.createdAt - a.post.createdAt || b.id.localeCompare(a.id))
        .filter(({id}) => !seen.has(id) && seen.add(id));
      return validate({items, source: 'SoPilot', fetched: now});
    }
    const deadline = Date.now() + 10000;
    for (const [step, parse] of parsers[id].entries()) {
      checkActive(active);
      if (Date.now() >= deadline) break;
      try {
        const data = await request(id, step);
        checkActive(active);
        return validate({...parse(data, now), fetched: now});
      } catch (error) {
        if (error.code === 'cancelled' || error.message === 'cancelled') throw error;
      }
    }
    throw Error('unavailable');
  }
  return {sources, ids, home, enabled, safe, load, validate};
})();
if (typeof module !== 'undefined') module.exports = NewsFeeds;
