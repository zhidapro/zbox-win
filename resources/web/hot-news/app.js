(() => {
  'use strict';
  const $ = id => document.getElementById(id);
  const search = $('search'), results = $('results'), nav = $('nav');
  let english = false, started = false, pending = false;
  const t = (zh, en) => english ? en : zh;
  const name = id => NewsFeeds.sources[id][english ? 1 : 0];
  const model = new NewsModel(NewsFeeds, toolbox, schedule);
  const rowNodes = new Map();
  const destinations = {
    article: ['查看原文', 'Article'], topic: ['查看话题', 'Topic'], search: ['搜索热词', 'Search'],
    post: ['查看帖子', 'Post'], event: ['查看专题', 'Story'], video: ['观看视频', 'Video'],
    question: ['查看问题', 'Question'], repository: ['查看仓库', 'Repository']
  };

  function node(tag, className, text) {
    const element = document.createElement(tag);
    if (className) element.className = className;
    if (text != null) element.textContent = text;
    return element;
  }
  function button(text, click, cls = 'link') {
    const action = node('button', cls, text);
    action.onclick = click;
    return action;
  }
  function icon(id) {
    const image = node('img', 'source-icon ' + id);
    image.alt = ''; image.src = 'icons/' + id + '.png';
    return image;
  }
  function time(stamp) {
    const date = new Date(stamp);
    const clock = date.toLocaleTimeString(t('zh-CN', 'en-US'), {hour: '2-digit', minute: '2-digit'});
    if (date.toDateString() === new Date().toDateString()) return clock;
    return date.toLocaleDateString(t('zh-CN', 'en-US'), {month: '2-digit', day: '2-digit'}) + ' ' + clock;
  }
  function age(stamp) {
    const mins = Math.floor((Date.now() - stamp) / 60000);
    if (mins < 1) return t('刚刚', 'Just now');
    if (mins < 60) return mins + t(' 分钟前', 'm ago');
    if (mins < 1440) return Math.floor(mins / 60) + t(' 小时前', 'h ago');
    return Math.floor(mins / 1440) + t(' 天前', 'd ago');
  }
  const compact = new Intl.NumberFormat('en-US', {notation: 'compact'});
  function metric(text) {
    if (!english || !text) return text;
    const m = /^([\d.]+) ([万亿])$/.exec(text);
    if (m) return compact.format(+m[1] * (m[2] === '万' ? 1e4 : 1e8));
    return text.replace(' 个来源', ' sources').replace(' 分', ' pts');
  }
  function highlight(value) {
    const fragment = document.createDocumentFragment();
    const index = model.term ? value.toLowerCase().indexOf(model.term) : -1;
    if (index < 0) fragment.append(value);
    else {
      const end = index + model.term.length;
      fragment.append(value.slice(0, index), node('mark', '', value.slice(index, end)), value.slice(end));
    }
    return fragment;
  }

  function storyButton(story) {
    const {feed, rank, item, key} = story;
    const action = button('', () => model.visit(feed, story), 'story');
    action.classList.toggle('repository', item.kind === 'repository');
    action.dataset.rank = rank;
    action.classList.toggle('read', model.read.has(key));
    action.classList.toggle('current', key === model.cursor);
    rowNodes.set(key, action);
    const title = node('span', 'title');
    const destination = item.post ? t('查看原帖', 'View post') : t(...destinations[item.kind]);
    const tooltip = [item.title, item.summary, destination + ' · ' + new URL(item.url).hostname].filter(Boolean);
    let score = metric(item.metric);
    if (item.post) {
      const {author, handle, replyCount, createdAt} = item.post;
      const replies = replyCount.toLocaleString('en-US');
      score = '↩ ' + replies;
      const mention = '@' + handle, when = age(createdAt);
      tooltip.unshift(author + ' ' + mention + ' · ' + when);
      tooltip.splice(2, 0, replies + t(' 条回复', replyCount === 1 ? ' reply' : ' replies'));
      if (model.list) {
        const byline = node('span', 'byline ellipsis'), strong = node('strong'), body = node('span', 'post');
        strong.append(highlight(author));
        byline.append(strong, ' ', highlight(mention), ' · ' + when);
        body.append(highlight(item.title));
        title.append(byline, body);
      } else {
        const match = [author, mention].find(text => text.toLowerCase().includes(model.term));
        const prefix = match && !item.title.toLowerCase().includes(model.term) ? match + ' · ' : '';
        title.append(highlight(prefix + item.title));
      }
    } else {
      title.append(highlight(item.title));
      if (item.summary) title.append(node('small', '', item.summary));
    }
    action.title = tooltip.join('\n');
    action.setAttribute('aria-label', rank + ' · ' + tooltip.join(' · '));
    action.append(node('span', 'rank top' + rank, rank), title);
    if (item.tag && !english) action.append(node('span', 'tag ellipsis', item.tag));
    action.append(node('span', 'metric', score), node('span', 'destination', destination + ' ↗'));
    return action;
  }

  function present(list, id = null) {
    model.present(list, id);
    search.blur();
    results.scrollTop = 0;
  }
  function columns(id) {
    const labels = {
      ai: t('来源数', 'Sources'), x: t('回复数', 'Replies'), hn: t('得分', 'Score'),
      baidu: t('热搜指数', 'Search index'), github: t('今日新增星标', 'Stars today')
    };
    const text = id === 'x' ? t('作者与帖子内容', 'Author and post') :
      id === 'github' ? t('仓库与项目简介', 'Repository and description') : t('热点标题', 'Headline');
    const row = node('div', 'columns');
    row.append(node('span', 'rank', t('排名', 'Rank')), node('span', 'ellipsis', text),
               node('span', 'metric', labels[id] || t('热度', 'Popularity')), node('span', 'destination', t('跳转目标', 'Open')));
    return row;
  }
  function boardHeading(id, count) {
    const board = model.boards.get(id);
    const head = node('div', 'board-head');
    const open = () => present(true, id);
    const label = model.list ? node('div', 'source-name') : button('', open, 'source-name');
    const text = node('span');
    text.append(node('b', 'ellipsis', name(id)));
    if (board) {
      const details = [];
      if (id === 'red') details.push(t('每日榜', 'Daily'));
      if (id === 'github') details.push(t('今日榜', 'Today'));
      if (id === 'x') {
        details.push(t('近 24 小时', 'Last 24 hours'));
        if (model.list) details.push(t('按回复数排序', 'Ranked by replies'));
      }
      details.push(board.source || new URL(NewsFeeds.home(id)).hostname);
      if (board.published) details.push(time(board.published));
      else if (model.list && id !== 'x') details.push(time(board.fetched));
      text.append(node('small', 'ellipsis', details.join(' · ')));
      label.title = details.join(' · ') + t(' · 获取于 ', ' · Fetched ') + time(board.fetched);
    }
    label.append(icon(id), text);
    head.append(label);
    if (model.loading.has(id)) head.append(node('span', 'spinner'));
    else if (model.failures.has(id)) {
      if (board) head.append(node('span', 'cached', t('缓存 ', 'Cached ') + time(board.fetched)));
      head.append(button(t('重试', 'Retry'), () => model.refresh([id])));
    } else if (!model.list) {
      const status = t((model.term ? '匹配 ' : '全部 ') + count + ' 条', count + (count === 1 ? ' item' : ' items'));
      head.append(button(status + '  ›', open, 'more'));
    }
    if (model.list) head.append(siteButton(id));
    return head;
  }
  const siteButton = id => button(t('前往平台', 'Visit site') + ' ↗', () => model.visit(id));
  function empty(text, action) {
    const box = node('div', 'empty', text);
    if (action) box.append(action);
    return box;
  }
  function section({id, visible, count}) {
    const panel = node('section');
    panel.dataset.source = id;
    panel.append(boardHeading(id, count));
    if (visible.length) {
      if (model.list) panel.append(columns(id));
      for (const story of visible) panel.append(storyButton(story));
    } else if (model.loading.has(id)) panel.append(empty(t('正在获取榜单…', 'Fetching stories…')));
    else if (model.failures.has(id)) panel.append(empty(id === 'x' ? t('暂时无法获取热议帖', 'X posts are unavailable') :
      t('暂时无法获取榜单', 'This source is unavailable'), siteButton(id)));
    else panel.append(empty('', button(t('刷新榜单', 'Refresh feed'), () => model.refresh([id]))));
    return panel;
  }
  function sidebar() {
    nav.hidden = !model.list || !model.enabled.length;
    if (nav.hidden) return;
    const counts = model.enabled.map(id => model.stories(id).length);
    nav.replaceChildren(...[null, ...model.enabled].map((id, index) => {
      const label = id ? id === 'github' ? 'GitHub' : name(id) : t('全部渠道', 'All sources');
      const count = id ? counts[index - 1] : counts.reduce((a, b) => a + b, 0);
      const action = button('', () => present(true, id), 'channel');
      action.dataset.source = id || 'all';
      action.setAttribute('aria-pressed', model.selected === id);
      action.append(id ? icon(id) : $('grid').firstElementChild.cloneNode(true),
                    node('span', 'ellipsis', label), node('span', 'count', count));
      return action;
    }));
  }

  function warnings() {
    const box = $('warnings');
    box.replaceChildren();
    function issue(text, label, click) {
      const line = node('div', 'warning', text);
      line.append(button(label, click, ''));
      box.append(line);
    }
    const dismiss = t('关闭', 'Dismiss');
    if (model.cacheError) issue(t('本地缓存操作失败，当前窗口仍可使用。', 'Local cache unavailable. You can continue browsing.'),
      dismiss, () => { model.cacheError = false; schedule(); });
    if (model.openError) issue(t('无法打开链接，请检查默认浏览器。', 'Unable to open the link. Check your default browser.'),
      dismiss, () => { model.openError = false; schedule(); });
    if (model.failures.size) {
      const cached = [...model.failures].some(id => model.boards.has(id));
      const detail = cached ? t('标有「缓存」的榜单为上次获取的内容。', 'Cached results are marked.') :
        t('可单独重试或前往平台查看。', 'Retry or visit the site.');
      issue(model.failures.size + t(' 个渠道未更新。', model.failures.size === 1 ? ' source unavailable. ' : ' sources unavailable. ') + detail,
            t('重试失败渠道', 'Retry failed sources'), () => model.refresh(model.failures));
    }
    box.hidden = !box.childElementCount;
  }
  function toolbar(sections) {
    const label = model.term ? t('搜索结果', 'Search results') :
      model.list ? t('完整榜单', 'Full rankings') : t('热点总览', 'Top stories');
    $('heading').textContent = label;
    const count = sections.reduce((sum, section) => sum + section.count, 0);
    const meta = [model.selected ? name(model.selected) : sections.length + t(' 个渠道', sections.length === 1 ? ' source' : ' sources'),
                  count + t(' 条热点', count === 1 ? ' item' : ' items')];
    const latest = Math.max(0, ...sections.map(s => model.boards.get(s.id)?.fetched || 0));
    if (model.loading.size) meta.push(t('正在刷新…', 'Refreshing…'));
    else if (latest) meta.push(t(time(latest) + ' 获取', 'Fetched ' + time(latest)));
    $('metadata').textContent = $('metadata').title = meta.join('  ·  ');
    search.placeholder = model.selected === 'x' ? t('搜索帖子或作者', 'Posts or authors') :
      model.selected ? t('搜索当前渠道', 'Search this source') : t('搜索全部热点', 'Search all stories');
    search.setAttribute('aria-label', search.placeholder);
    for (const [key, title] of [['grid', t('热点总览', 'Overview')], ['list', t('完整榜单', 'Full rankings')]]) {
      $(key).title = title;
      $(key).setAttribute('aria-label', title);
      $(key).setAttribute('aria-pressed', model.list === (key === 'list'));
    }
    const refresh = $('refresh');
    refresh.disabled = !!model.loading.size || !model.enabled.length;
    refresh.classList.toggle('loading', !!model.loading.size);
    refresh.querySelector('span').textContent = t('刷新', 'Refresh');
    refresh.title = t('刷新已开启的渠道 (Ctrl+R)', 'Refresh enabled sources (Ctrl+R)');
  }
  function schedule() {
    if (pending) return;
    pending = true;
    requestAnimationFrame(() => {
      pending = false;
      if (!model.active) return;
      const sections = model.sections();
      const focused = [...rowNodes].find(([, row]) => row === document.activeElement)?.[0];
      const selected = nav.contains(document.activeElement) ? document.activeElement.dataset.source : null;
      toolbar(sections);
      warnings();
      sidebar();
      rowNodes.clear();
      results.className = model.list && model.enabled.length ? 'list panel' : 'grid';
      if (!started) results.replaceChildren(empty(t('正在读取设置…', 'Loading preferences…')));
      else if (!model.enabled.length) results.replaceChildren(empty(t('还没有开启渠道', 'No sources enabled'),
        button(t('选择渠道', 'Choose sources'), () => toolbox.settings.open().catch(() =>
          showFeedback(t('无法打开设置', 'Cannot open settings'), true)))));
      else if (!sections.length) results.replaceChildren(model.loading.size ? empty('', node('span', 'spinner')) :
        empty(t('未找到相关热点', 'No matching stories'), button(t('清空搜索', 'Clear search'), clearSearch)));
      else if (sections.every(s => !s.count && !model.loading.has(s.id) && !model.failures.has(s.id))) {
        results.replaceChildren(empty(t('暂无热点', 'No stories yet'),
          button(t('刷新榜单', 'Refresh feeds'), () => model.refresh(sections.map(s => s.id)))));
      } else results.replaceChildren(...sections.map(section));
      if (!rowNodes.has(model.cursor)) model.cursor = null;
      if (focused) rowNodes.get(focused)?.focus({preventScroll: true});
      if (selected) nav.querySelector('[data-source="' + selected + '"]')?.focus({preventScroll: true});
    });
  }

  function clearSearch() {
    search.value = '';
    search.oninput();
    search.focus();
  }
  search.oninput = () => {
    model.query = search.value;
    model.cursor = null;
    results.scrollTop = 0;
    schedule();
  };
  $('grid').onclick = () => present(false);
  $('list').onclick = () => present(true);
  $('refresh').onclick = () => model.refresh();
  document.addEventListener('keydown', event => {
    if (event.isComposing || event.altKey || event.metaKey || event.shiftKey) return;
    const key = event.key;
    if (event.ctrlKey) {
      if (key === 'f') { search.focus(); search.select(); }
      else if (key === 'r') model.refresh();
      else return;
    } else if (key === 'Escape') {
      if (model.query) clearSearch();
      else if (model.list) present(false);
      else {
        model.cursor = null;
        document.activeElement.blur();
        schedule();
      }
    } else if (key.startsWith('Arrow')) {
      const across = key === 'ArrowLeft' || key === 'ArrowRight';
      if (across && (model.list || (event.target === search && (model.query || !model.cursor)))) return;
      rowNodes.get(model.cursor)?.classList.remove('current');
      model.move(key === 'ArrowRight' || key === 'ArrowDown' ? 1 : -1, across);
      const current = rowNodes.get(model.cursor);
      if (current) {
        current.classList.add('current');
        if (event.target !== search) current.focus({preventScroll: true});
        current.scrollIntoView({block: 'nearest'});
      }
    } else if (key === 'Enter' && (event.target === search || (model.cursor && !event.target.closest('button')))) {
      model.activate();
    } else return;
    event.preventDefault();
  });
  function context(value) {
    english = value.language === 'en';
    document.documentElement.lang = t('zh-CN', 'en');
    document.documentElement.dataset.skin = value.skin || 'classic';
    document.documentElement.dataset.theme = value.theme || 'light';
    if (value.icon) $('icon').src = value.icon;
    schedule();
  }
  toolbox.getContext().then(context);
  toolbox.onContextChanged(context);
  function settings(value) {
    started = true;
    model.apply(value);
  }
  toolbox.settings.onChanged(settings);
  toolbox.settings.get().then(value => { if (!started) settings(value); }).catch(() => {
    // Do not contact any default source when saved preferences are unreadable.
    if (started) return;
    started = true;
    showFeedback(t('读取渠道设置失败，请重新打开窗口。', 'Cannot load preferences. Reopen the window.'), true);
    schedule();
  });
  const timer = setInterval(() => { if (model.list && model.boards.has('x')) schedule(); }, 60000);
  window.addEventListener('pagehide', () => { clearInterval(timer); model.stop(); }, {once: true});
})();
