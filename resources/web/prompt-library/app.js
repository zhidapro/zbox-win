(() => {
  'use strict';
  const lib = PromptLibrary, store = new lib.Store(toolbox.storage);
  const $ = id => document.getElementById(id);
  const t = (zh, en) => english ? en : zh;
  const view = {scope: 'all', sort: 'edited', tags: new Set(), query: '', selection: null, market: false};
  // Values belong to the current window, never to the saved prompt or the backup.
  const values = new Map();
  let english = false, busy = false, visible = [], groups = new Map(), tagList = [], category = 'all';
  const current = () => visible.find(p => p.id === view.selection);
  const filtering = () => !!(view.tags.size || view.query);
  const groupName = id => groups.get(id)?.name ?? t('未分组', 'Ungrouped');
  const scopeName = key => ({
    all: t('全部提示词', 'All prompts'), star: t('我的星标', 'Starred'), recent: t('最近使用', 'Recent')
  })[key] || groupName(key);
  const clearTitle = () => t('清除筛选', 'Clear filters');
  const newTitle = () => t('新建提示词', 'New prompt');
  const marketTitle = () => t('提示词市场', 'Marketplace');

  // Text is always inserted as a text node, including prompt contents and user-defined tags.
  function el(tag, cls, ...children) {
    const node = document.createElement(tag);
    node.className = cls;
    node.append(...children.filter(child => child != null));
    return node;
  }
  const row = (...children) => el('div', 'row', ...children);
  const spacer = () => el('span', 'grow');
  const label = text => el('span', 'ellipsis', text);
  function glyph(name, cls = '') {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg'), use = document.createElementNS(ns, 'use');
    svg.setAttribute('viewBox', '0 0 24 24');
    svg.setAttribute('aria-hidden', 'true');
    svg.setAttribute('class', cls);
    use.setAttribute('href', '#i-' + name);
    svg.append(use);
    return svg;
  }
  function button(cls, title, action, ...content) {
    const btn = el('button', cls, ...(content.length ? content : [title]));
    btn.type = 'button';
    btn.title = title;
    btn.setAttribute('aria-label', title);
    btn.onclick = () => { if (!busy) action(btn); };
    return btn;
  }
  function shortcut(cls, name, text, keys, action) {
    const btn = button(cls, text, action, glyph(name), text);
    btn.title += ' (' + keys + ')';
    btn.setAttribute('aria-keyshortcuts', keys.replace('Ctrl', 'Control'));
    return btn;
  }
  function popup(anchor, ...children) {
    const menu = $('menu');
    menu.replaceChildren(...children);
    menu.showPopover();
    const rect = anchor.getBoundingClientRect();
    menu.style.left = Math.max(6, Math.min(rect.left, innerWidth - menu.offsetWidth - 6)) + 'px';
    menu.style.top = (rect.bottom + menu.offsetHeight < innerHeight - 6 ?
      rect.bottom + 3 : Math.max(6, rect.top - menu.offsetHeight - 3)) + 'px';
    menu.querySelector('button')?.focus({preventScroll: true});
  }
  function menuItem(text, action, cls = '') {
    return button('menuItem ' + cls, text, () => { $('menu').hidePopover(); action(); });
  }

  function confirm(title, text, action, safe = t('取消', 'Cancel')) {
    return new Promise(resolve => {
      const dialog = $('reminder'), heading = el('h2', '', title), message = el('p', '', text);
      heading.id = 'reminderTitle';
      message.id = 'reminderBody';
      const cancel = button('primary', safe, () => dialog.close('cancel'));
      cancel.autofocus = true;
      dialog.replaceChildren(heading, message, row(spacer(),
        button('secondary', action, () => dialog.close('confirm')), cancel));
      dialog.returnValue = 'cancel';
      dialog.onclose = () => resolve(dialog.returnValue === 'confirm');
      dialog.showModal();
      cancel.focus();
    });
  }

  function failure(error) {
    switch (error.message) {
      case 'changed': return t('文件已在外部更改，请保留草稿后重新打开提示词库。', 'The file changed outside the app. Keep a copy of your draft and reopen the library.');
      case 'quota_exceeded':
      case 'transfer_failed': return t('提示词库太大，请缩短内容后重试。', 'The library is too large. Shorten the content and try again.');
      default: return t('保存失败，请检查数据目录权限和磁盘空间。', 'Could not save. Check folder permissions and available disk space.');
    }
  }
  async function run(action, onError = error => showFeedback(failure(error), true)) {
    if (busy) return;
    busy = true;
    $('workspace').inert = true;
    $('editor').inert = true;
    try { await action(); }
    catch (error) { onError(error); }
    finally {
      busy = false;
      $('workspace').inert = false;
      $('editor').inert = false;
    }
  }

  function updateIndexes() {
    groups = new Map(store.data.groups.map((group, index) => [group.id, {...group, color: 'folder' + (index % 6)}]));
    const freq = new Map();
    for (const p of store.data.prompts)
      for (const tag of p.tags) freq.set(tag, (freq.get(tag) || 0) + 1);
    tagList = [...freq.keys()].sort((a, b) => freq.get(b) - freq.get(a) || lib.byTitle(a, b));
    for (const tag of view.tags) if (!freq.has(tag)) view.tags.delete(tag);
  }
  function resetScope(scope) {
    Object.assign(view, {scope, sort: scope === 'recent' ? 'recent' : 'edited', query: '', market: false});
    view.tags.clear();
  }
  function show(scope) { resetScope(scope); render(); }
  function clearFilters() { view.tags.clear(); view.query = ''; render(); }
  function openMarket() { view.market = true; category = 'all'; render(); }
  function tags(list) {
    const buttons = list.map(tag => {
      const btn = button('tag', tag, () => {
        if (view.market) resetScope('all');
        if (view.tags.has(tag)) view.tags.delete(tag); else view.tags.add(tag);
        render();
        if ($('menu').matches(':popover-open')) $('menu').querySelector('.tags')?.replaceWith(tags(tagList));
      }, label('# ' + tag));
      btn.setAttribute('aria-pressed', view.tags.has(tag));
      return btn;
    });
    return el('div', 'tags', ...buttons);
  }

  function renderSidebar() {
    const counts = new Map([['all', store.data.prompts.length]]);
    const addCount = scope => counts.set(scope, (counts.get(scope) || 0) + 1);
    for (const p of store.data.prompts) {
      if (p.starred) addCount('star');
      if (p.lastCopied != null) addCount('recent');
      addCount(p.groupID || 'ungrouped');
    }

    function scopeRow(key, icon, group) {
      const title = scopeName(key), selected = !view.market && view.scope === key;
      const btn = button('scope', title, () => show(key), glyph(icon, group?.color || ''), label(title),
        spacer(), el('small', 'count', counts.get(key) || 0));
      btn.setAttribute('aria-current', selected);
      const line = el('div', 'navItem' + (selected ? ' selected' : ''), btn);
      if (group) {
        const manage = button('iconButton manage', t('管理分组', 'Manage group'), anchor => popup(anchor,
          menuItem(t('重命名分组', 'Rename group'), () => editGroup(group)),
          menuItem(t('删除分组', 'Delete group'), () => deleteGroup(group), 'danger')), glyph('more'));
        line.append(manage);
        line.oncontextmenu = event => { event.preventDefault(); manage.click(); };
      }
      return line;
    }

    $('newAction').replaceChildren(shortcut('primary', 'plus', newTitle(), 'Ctrl+N', () => editPrompt()));
    const sidebar = $('sidebar');
    sidebar.replaceChildren(scopeRow('all', 'grid'), scopeRow('star', 'star'), scopeRow('recent', 'clock'),
      el('div', 'sideHeading row', t('分组', 'Groups'), spacer(),
        button('iconButton', t('新建分组', 'New group'), () => editGroup(), glyph('plus'))),
      ...[...groups].map(([id, group]) => scopeRow(id, 'folder', group)), scopeRow('ungrouped', 'folder'));
    if (tagList.length) {
      const first = [...view.tags, ...tagList.filter(tag => !view.tags.has(tag)).slice(0, Math.max(0, 6 - view.tags.size))];
      const all = t('全部标签', 'All tags');
      sidebar.append(el('div', 'sideHeading row', t('标签', 'Tags'), spacer(),
        button('iconButton', all, anchor => popup(anchor,
          row(el('strong', '', all), spacer(), menuItem(clearTitle(), clearFilters, 'link')), tags(tagList)), glyph('more'))),
        tags(first));
    }
    $('marketAction').replaceChildren(button(view.market ? 'selected' : '', marketTitle(), openMarket,
      glyph('compass', 'compass'), marketTitle(), spacer(), glyph('chevron')));
  }

  function timestamp(edited) {
    const date = new Date(lib.epoch + edited * 1000), now = new Date(), seconds = (now - date) / 1000;
    const locale = document.documentElement.lang;
    if (seconds >= 0 && seconds < 60) return t('刚刚', 'Now');
    if (seconds >= 60 && seconds < 3600) return Math.floor(seconds / 60) + t(' 分钟前', 'm ago');
    if (date.toDateString() === now.toDateString()) return date.toLocaleTimeString(locale, {timeStyle: 'short'});
    now.setDate(now.getDate() - 1);
    if (date.toDateString() === now.toDateString()) return t('昨天', 'Yesterday');
    return date.toLocaleDateString(locale);
  }

  function fillResult(btn, p) {
    btn.replaceChildren(
      row(el('strong', 'ellipsis', p.title), spacer(), p.starred ? glyph('star', 'starred') : null),
      label(p.text.slice(0, 150).replaceAll('\n', ' ')),
      row(el('span', 'dot ' + (groups.get(p.groupID)?.color || '')), label(groupName(p.groupID)), spacer(),
        el('time', '', timestamp(p.edited))));
  }
  const previewRows = new IntersectionObserver(entries => {
    for (const {target, isIntersecting} of entries) {
      if (!isIntersecting || !target.isConnected) continue;
      previewRows.unobserve(target);
      fillResult(target, visible[target.dataset.index]);
    }
  }, {root: $('results'), rootMargin: '800px 0px'});

  function renderResults(keep) {
    visible = lib.filter(store.data.prompts, view);
    const sort = el('select', 'sort');
    sort.setAttribute('aria-label', t('排序', 'Sort'));
    for (const [key, title] of Object.entries({edited: t('最近编辑', 'Last edited'), uses: t('复制次数', 'Most copied'),
      title: t('标题排序', 'Title'), recent: t('最近使用', 'Last used')})) sort.add(new Option(title, key));
    sort.value = view.sort;
    sort.onchange = () => { view.sort = sort.value; renderResults(); };
    const heading = el('h2', 'ellipsis', view.query ? t('搜索结果', 'Results') : scopeName(view.scope));
    $('listHeader').replaceChildren(heading, el('small', '', visible.length), spacer(), sort);
    if (view.tags.size) $('listHeader').append(button('iconButton', clearTitle(), clearFilters, glyph('close')));
    const list = $('results');
    list.replaceChildren();
    if (!visible.length) list.append(el('p', 'noResults', t('暂无提示词', 'No prompts')));
    const fragment = document.createDocumentFragment();
    // Keep keyboard targets in order; only build previews near the viewport.
    previewRows.disconnect();
    visible.forEach((p, index) => {
      const btn = button('result', p.title, () => select(p.id));
      btn.dataset.id = p.id;
      if (index < 24 || p.id === keep) fillResult(btn, p);
      else {
        btn.dataset.index = index;
        previewRows.observe(btn);
      }
      fragment.append(btn);
    });
    list.append(fragment);
    select(visible.some(p => p.id === keep) ? keep : visible[0]?.id);
  }
  function select(id) {
    view.selection = id;
    $('results').querySelector('[aria-current="true"]')?.removeAttribute('aria-current');
    if (id) {
      const btn = $('results').querySelector('[data-id="' + id + '"]');
      btn.setAttribute('aria-current', 'true');
      btn.scrollIntoView({block: 'nearest'});
    }
    renderDetail();
  }

  function renderEmpty() {
    const [icon, title, message] = filtering()
      ? ['search', t('没有匹配的提示词', 'No matches'), t('试试其他关键词，或清除当前筛选条件。', 'Try another keyword or clear your filters.')]
      : view.scope === 'all'
        ? ['library', t('还没有提示词', 'No prompts yet'), t('新建第一条提示词，或去提示词市场寻找灵感。', 'Create your first prompt or explore the marketplace.')]
        : view.scope === 'star'
          ? ['star', t('还没有星标', 'No starred prompts'), t('点击标题旁的星星，把常用的提示词放在这里。', 'Select the star next to a title to keep it here.')]
          : view.scope === 'recent'
            ? ['clock', t('还没有使用记录', 'Nothing copied yet'), t('复制过的提示词会显示在这里。', 'Prompts you copy will appear here.')]
            : ['folder', t('这个分组还是空的', 'This group is empty'), t('新建提示词，或在编辑时把其他提示词移到这里。', 'Create a prompt or edit one to move it here.')];
    const actions = row();
    if (filtering()) actions.append(button('primary', clearTitle(), clearFilters));
    else if (['star', 'recent'].includes(view.scope))
      actions.append(button('primary', t('查看全部提示词', 'View all prompts'), () => show('all')));
    else actions.append(shortcut('primary', 'plus', newTitle(), 'Ctrl+N', () => editPrompt()),
      button('secondary', marketTitle(), openMarket));
    $('detail').replaceChildren(el('div', 'empty', glyph(icon, 'hero'), el('h2', '', title), el('p', '', message), actions));
  }

  function renderDetail() {
    const p = current();
    if (!p) return renderEmpty();
    const title = row(el('h1', 'grow', p.title),
      button('iconButton', p.starred ? t('取消星标', 'Remove star') : t('添加星标', 'Star prompt'),
        () => run(async () => { await store.star(p.id); render(p.id); }), glyph('star', p.starred ? 'starred' : '')),
      shortcut('edit', 'edit', t('编辑', 'Edit'), 'Ctrl+E', () => editPrompt(p)),
      button('iconButton', t('更多操作', 'More actions'), anchor => popup(anchor,
        menuItem(t('创建副本', 'Duplicate'), () => editPrompt(p, {duplicate: true})),
        menuItem(t('删除提示词', 'Delete prompt'), () => deletePrompt(p), 'danger')), glyph('more')));
    const group = button('group', groupName(p.groupID), () => show(p.groupID || 'ungrouped'),
      glyph('folder', groups.get(p.groupID)?.color || ''), label(groupName(p.groupID)));
    const header = el('header', '', title, el('div', 'meta', group, tags(p.tags)));
    if (p.source) header.append(button('link source', p.source, () => visit(p.source),
      label(t('来源 ', 'Source ') + new URL(p.source).hostname), glyph('external')));
    const caption = el('h3', ''), preview = el('div', 'preview');
    const content = el('article', '', header, caption, preview);
    const fields = new Map(), names = lib.variables(p.text);
    if (!values.has(p.id)) values.set(p.id, new Map());
    const inputs = values.get(p.id);
    function updatePreview() {
      caption.textContent = [...inputs.values()].some(value => value.trim()) ? t('成稿预览', 'Preview') : t('提示词正文', 'Prompt text');
      const fragment = document.createDocumentFragment();
      let size = 0;
      for (const part of lib.pieces(p.text, inputs)) {
        size += part.text.length;
        if (size > 4000000) { fragment.append(t('内容过长，请缩短变量。', 'Result too long. Shorten the variables.')); break; }
        if (!part.name) fragment.append(part.text);
        else {
          const token = el('mark', '', part.text);
          token.title = part.name;
          token.onclick = () => fields.get(part.name).focus();
          fragment.append(token);
        }
      }
      preview.replaceChildren(fragment);
    }
    if (names.length) {
      const grid = el('div', 'fieldGrid');
      for (const name of names) {
        const input = el('textarea', 'variable');
        input.rows = 1;
        input.placeholder = t('填写', 'Enter ') + name;
        input.value = inputs.get(name) || '';
        input.oninput = () => {
          input.removeAttribute('aria-invalid');
          inputs.set(name, input.value);
          updatePreview();
        };
        fields.set(name, input);
        grid.append(el('label', 'field', name, input));
      }
      const reset = button('reset', t('重置', 'Reset'), () => {
        inputs.clear();
        for (const input of fields.values()) { input.value = ''; input.removeAttribute('aria-invalid'); }
        updatePreview();
      }, glyph('undo'), t('重置', 'Reset'));
      content.append(el('div', 'variables', row(glyph('braces'), el('h3', '', t('填入变量', 'Fill variables')), spacer(), reset), grid));
    }
    updatePreview();

    const footer = el('footer', 'row', el('small', '', t('已复制 ' + p.copyCount + ' 次', 'Copied ' + p.copyCount + ' times')), spacer());
    if (names.length) footer.append(button('secondary', t('复制模板', 'Copy template'), () => copy(true),
      glyph('copy'), t('复制模板', 'Copy template')));
    const copyTitle = names.length ? t('复制成稿', 'Copy result') : t('复制提示词', 'Copy prompt');
    const copyButton = shortcut('primary', 'copy', copyTitle, 'Ctrl+Enter', () => copy(false));
    copyButton.id = 'copy';
    copyButton.append(el('kbd', '', 'Ctrl ↵'));
    footer.append(copyButton);
    $('detail').replaceChildren(content, footer);

    function copy(template) {
      run(async () => {
        const result = await store.copy(p, inputs, template, toolbox.clipboard);
        if (result.missing) {
          const field = fields.get(result.missing);
          field.setAttribute('aria-invalid', 'true');
          requestAnimationFrame(() => field.focus());
          showFeedback(t('请先填写「' + result.missing + '」，或复制模板。', 'Fill in “' + result.missing + '” first or copy the template.'), true);
          return;
        }
        if (!result.recorded) return showFeedback(t('已复制，使用记录未能保存。', 'Copied, but usage could not be saved.'), true);
        const offset = content.scrollTop;
        render(p.id);
        $('detail').querySelector('article').scrollTop = offset;
        showFeedback(template ? t('已复制模板，保留变量', 'Template copied with placeholders') : t('已复制，可直接粘贴', 'Copied to clipboard'));
      }, () => showFeedback(t('复制失败，请重试或选中正文手动复制。', 'Copy failed. Retry or select the text to copy it manually.'), true));
    }
  }

  async function visit(url) {
    try { await toolbox.links.open(new URL(url).href); }
    catch { showFeedback(t('无法打开链接，请检查默认浏览器。', 'Could not open this link. Check your default browser.'), true); }
  }

  function renderMarket() {
    const sites = [
      ['aishort', 'AiShort', 'https://www.aishort.top/', 'text', t('中文 · 综合', 'Chinese · General'),
        t('按写作、翻译、编程等场景查找模板，试填变量后再复制。', 'Find templates for writing, translation and coding. Fill in variables and copy the result.')],
      ['chat', 'prompts.chat', 'https://prompts.chat/', 'text', t('社区 · 多模态', 'Community · Multimodal'),
        t('浏览社区分享的角色设定和任务提示词，比较同一问题的不同写法。', 'Explore community prompts and compare how people phrase the same task.')],
      ['base', 'PromptBase', 'https://promptbase.com/', 'visual', t('交易市场 · 含付费内容', 'Marketplace · Includes paid content'),
        t('按模型挑选文本、图像和视频提示词，通过作品示例对比效果。', 'Browse text, image and video prompts by model and compare sample results.')],
      ['hero', 'PromptHero', 'https://prompthero.com/', 'visual', t('图像 · 视频', 'Images · Video'),
        t('按模型或风格找作品，对照画面学习如何描述构图、光线和镜头。', 'Browse by model or style to study how prompts describe composition, lighting and lenses.')],
      ['guide', t('提示工程指南', 'Prompt Engineering Guide'), 'https://www.promptingguide.ai/zh/prompts', 'learning', t('中文导航 · 示例教程', 'Chinese navigation · Examples'),
        t('从分类、摘要和信息提取入手，学习如何组织指令和示例。', 'Learn to structure instructions and examples for classification, summaries and extraction.')],
      ['flow', 'FlowGPT', 'https://flowgpt.com/', 'text', t('社区 · 角色对话', 'Community · Roleplay'),
        t('体验社区创作的角色和对话场景，参考语气设定与多轮提问方式。', 'Try community characters and explore tone and follow-up questions in conversations.')]
    ];
    const filters = el('div', 'filters'), cards = el('div', 'cards');
    for (const [key, title] of Object.entries({all: t('全部', 'All'), text: t('文本', 'Text'),
      visual: t('图像与视频', 'Images & video'), learning: t('学习', 'Learn')})) {
      const btn = button('', title, () => { category = key; renderMarket(); });
      btn.setAttribute('aria-pressed', category === key);
      filters.append(btn);
    }
    for (const [id, name, url, kind, label, summary] of sites) {
      if (category !== 'all' && category !== kind) continue;
      const icon = el('img', id);
      icon.src = 'markets/' + id + '.png';
      icon.alt = '';
      const collect = button('', t('从 ' + name + ' 收录提示词', 'Save a prompt from ' + name),
        () => editPrompt(null, {source: url}), glyph('plus'), t('收录提示词', 'Save a prompt'));
      const open = button('secondary link', t('访问 ' + name + ' 网站', 'Visit ' + name),
        () => visit(url), t('访问网站', 'Visit site'), glyph('external'));
      open.title = url;
      cards.append(el('div', 'card', row(icon, el('div', '', el('h2', '', name), el('small', '', label))),
        el('p', '', summary), row(collect, spacer(), open)));
    }
    $('market').replaceChildren(el('div', 'marketHeading',
      el('div', '', el('h1', '', t('提示词市场', 'Prompt markets')), el('p', '',
        t('在浏览器中查看示例，回到这里收录喜欢的提示词并保留来源。', 'Explore examples in your browser, then save prompts here with their sources.'))),
      filters), cards);
  }

  async function deleteGroup(group) {
    if (!await confirm(t('删除分组？', 'Delete group?'),
      t('删除「' + group.name + '」后，组内的提示词将移到「未分组」。', 'Prompts in “' + group.name + '” will move to Ungrouped.'),
      t('删除分组', 'Delete group'))) return;
    run(async () => {
      await store.removeGroup(group.id);
      if (view.scope === group.id) resetScope('ungrouped');
      render(view.selection);
    });
  }
  async function deletePrompt(prompt) {
    if (!await confirm(t('删除提示词？', 'Delete prompt?'),
      t('将永久删除「' + prompt.title + '」。此操作无法撤销。', '“' + prompt.title + '” will be permanently deleted.'),
      t('删除', 'Delete'))) return;
    run(async () => {
      await store.remove(prompt.id);
      values.delete(prompt.id);
      render();
      showFeedback(t('已删除提示词', 'Prompt deleted'));
    });
  }

  function field(name, title, placeholder, value = '', type = 'input') {
    const input = el(type, '');
    input.id = name;
    input.autocomplete = 'off';
    input.placeholder = placeholder;
    input.value = value;
    return el('label', 'field', title, input);
  }
  function editGroup(group) {
    const title = group ? t('重命名分组', 'Rename group') : t('新建分组', 'New group');
    const name = field('groupName', t('分组名称', 'Group name'), t('例如，产品调研', 'e.g. Product research'), group?.name);
    editor(title, 'groupEditor', [name], async () => {
      const id = group?.id || lib.uuid();
      await store.save(null, {id, name: $('groupName').value});
      if (!group) resetScope(id);
      render(view.selection);
    });
  }

  function editPrompt(prompt, {duplicate = false, source = ''} = {}) {
    const isNew = !prompt || duplicate;
    const title = source ? t('收录提示词', 'Save a prompt') : isNew ? newTitle() : t('编辑提示词', 'Edit prompt');
    const titleField = field('title', t('标题', 'Title'), t('给提示词起一个容易搜索的名字', 'Enter a searchable name'),
      (prompt?.title || '') + (duplicate ? t(' 副本', ' copy') : ''));
    const picker = el('select', '');
    picker.id = 'groupPicker';
    for (const [id, group] of groups) picker.add(new Option(group.name, id));
    picker.add(new Option(groupName(), ''));
    picker.add(new Option(t('新建分组…', 'New group…'), 'new'));
    picker.value = prompt ? prompt.groupID || '' : !view.market && groups.has(view.scope) ? view.scope : '';
    const group = el('label', 'field', t('分组', 'Group'), picker);
    const tagField = field('tags', t('标签（选填）', 'Tags (optional)'), t('用逗号分隔多个标签', 'Separate tags with commas'),
      prompt?.tags.join(', '));
    const newGroup = field('groupName', t('新分组名称', 'New group name'), t('输入分组名称', 'Enter a group name'));
    newGroup.hidden = true;
    picker.onchange = () => {
      newGroup.hidden = picker.value !== 'new';
      if (!newGroup.hidden) $('groupName').focus();
    };
    const textField = field('text', '', source ? t('粘贴你收集的提示词，再按需修改', 'Paste a prompt from the site and customize it')
      : t('输入或粘贴提示词内容', 'Type or paste a prompt'), prompt?.text, 'textarea');
    const insertTitle = t('插入变量', 'Insert variable'), textTitle = t('提示词正文', 'Prompt text');
    const body = textField.lastChild;
    body.setAttribute('aria-label', textTitle);
    body.setSelectionRange(body.value.length, body.value.length);
    textField.prepend(row(textTitle, spacer(), button('link', insertTitle, () => {
      const start = body.selectionStart, end = body.selectionEnd;
      const name = body.value.slice(start, end).trim() || t('变量名', 'variable');
      if (name.length > 40 || /[{}\r\n\v\f\u0085\u2028\u2029]/u.test(name)) {
        $('editorError').textContent = t('变量名最多 40 个字符，不能含换行或花括号。', 'Use up to 40 characters without line breaks or braces.');
        return;
      }
      body.focus();
      body.setRangeText('{{' + name + '}}', start, end);
      body.setSelectionRange(start + 2, start + 2 + name.length);
      body.dispatchEvent(new Event('input', {bubbles: true}));
    }, glyph('braces'), insertTitle)));
    textField.append(el('small', '', t('用 {{变量名}} 标记每次需要替换的内容，如 {{文章主题}}。',
      'Mark text to fill in each time with {{variable}}, such as {{topic}}.')));
    const sourceField = field('source', t('来源链接（选填）', 'Source link (optional)'), 'https://', prompt?.source || source);
    const star = el('input', '');
    star.type = 'checkbox';
    star.checked = prompt ? !duplicate && prompt.starred : !view.market && view.scope === 'star';
    const starred = el('label', 'row', star, t('添加到我的星标', 'Add to starred'));

    editor(title, 'promptEditor', [titleField, el('div', 'pair', group, tagField), newGroup, textField, sourceField, starred],
      async () => {
        const entry = {
          ...(!isNew && prompt), id: isNew ? lib.uuid() : prompt.id,
          title: $('title').value, text: body.value, groupID: picker.value, tags: lib.parseTags($('tags').value),
          source: $('source').value, starred: star.checked, copyCount: isNew ? 0 : prompt.copyCount
        };
        const added = picker.value === 'new' ? {id: lib.uuid(), name: $('groupName').value} : null;
        await store.save(entry, added);
        if (prompt?.text !== entry.text.trim()) values.delete(entry.id);
        if (view.market || !lib.filter(store.data.prompts, view).some(item => item.id === entry.id)) resetScope('all');
        render(entry.id);
        const savedGroup = groupName(added?.id || entry.groupID);
        showFeedback(t('已保存到「' + savedGroup + '」', 'Saved to ' + savedGroup));
      });
  }

  function editor(title, kind, fields, save) {
    const dialog = $('editor'), heading = el('h2', '', title), error = el('div', 'danger');
    error.id = 'editorError';
    error.setAttribute('role', 'alert');
    heading.id = 'editorTitle';
    const panel = el('div', 'editorFields', ...fields);
    const controls = [...panel.querySelectorAll('input,textarea,select')];
    const read = input => input.type === 'checkbox' ? input.checked : input.value;
    const initial = controls.map(read);
    let dirty = false;
    function check() {
      error.textContent = '';
      const changed = controls.some((input, i) => !input.closest('[hidden]') && read(input) !== initial[i]);
      if (changed !== dirty) {
        dirty = changed;
        toolbox.lifecycle.setDirty(dirty);
      }
    }
    function finish() {
      dialog.close();
      dialog.replaceChildren();
      toolbox.lifecycle.setDirty(false);
    }
    async function cancel() {
      if (!dirty || await confirm(t('放弃这次修改？', 'Discard changes?'),
        t('尚未保存的内容会丢失。', 'Your unsaved changes will be lost.'), t('放弃修改', 'Discard'), t('继续编辑', 'Keep editing'))) finish();
    }
    function saveError(reason) {
      const issue = {
        invalid_group: ['groupName', t('请填写分组名称。', 'Enter a group name.')],
        duplicate_group: ['groupName', t('这个分组名称已存在，请换一个。', 'This group name is already in use.')],
        invalid_title: ['title', t('请填写提示词标题。', 'Enter a title.')],
        invalid_text: ['text', t('请填写提示词正文。', 'Enter prompt text.')],
        invalid_source: ['source', t('请填写以 https:// 或 http:// 开头的完整网页链接。', 'Enter a complete https:// or http:// URL.')]
      }[reason.message];
      error.textContent = issue ? issue[1] : failure(reason);
      if (issue) requestAnimationFrame(() => $(issue[0])?.focus());
    }
    const submit = button('primary', t('保存', 'Save'), () => run(async () => { await save(); finish(); }, saveError));
    submit.title += ' (Ctrl+Enter)';
    submit.setAttribute('aria-keyshortcuts', 'Control+Enter');
    dialog.className = kind;
    dialog.replaceChildren(row(heading, spacer(), kind === 'promptEditor' ?
      button('iconButton', t('关闭编辑器', 'Close editor'), cancel, glyph('close')) : null), panel, error,
      row(spacer(), button('secondary', t('取消', 'Cancel'), cancel), submit));
    // A text field can fire change as focus moves to a validation error.
    // Only fresh input should clear that message.
    panel.oninput = check;
    panel.onchange = event => { if (event.target.tagName === 'SELECT') check(); };
    dialog.oncancel = event => { event.preventDefault(); if (!busy) cancel(); };
    dialog.onkeydown = event => {
      if (event.isComposing || busy || event.key !== 'Enter') return;
      if (event.ctrlKey || kind === 'groupEditor' && event.target.tagName === 'INPUT') {
        event.preventDefault();
        submit.click();
      }
    };
    dialog.showModal();
    controls[0].focus();
  }

  function render(keep) {
    if (!store.data) return;
    updateIndexes();
    renderSidebar();
    $('list').hidden = $('detail').hidden = view.market;
    $('market').hidden = !view.market;
    $('search').value = view.query;
    $('search').placeholder = t('搜索标题、正文或标签', 'Search prompts or tags');
    $('search').setAttribute('aria-label', $('search').placeholder);
    if (view.market) renderMarket();
    else renderResults(keep);
  }
  $('search').oninput = event => { view.query = event.target.value; renderResults(); };
  document.addEventListener('keydown', event => {
    if (event.isComposing || busy || !store.data || event.defaultPrevented || event.altKey || event.shiftKey ||
      $('editor').open || $('reminder').open || $('menu').matches(':popover-open')) return;
    const key = event.key, search = event.target === $('search');
    if (event.ctrlKey) {
      switch (key.toLowerCase()) {
        case 'k': case 'f':
          if (view.market) { view.market = false; render(view.selection); }
          $('search').focus(); $('search').select(); break;
        case 'n': editPrompt(); break;
        case 'e': if (!view.market && current()) editPrompt(current()); break;
        case 'enter': if (!view.market) $('copy')?.click(); break;
        default: return;
      }
    } else if (key === 'Escape') {
      if (view.market) { view.market = false; render(view.selection); }
      else if (search && filtering()) clearFilters();
      else if (search || event.target.matches('textarea,select')) event.target.blur();
      else if (filtering()) clearFilters();
      else toolbox.window.close();
    } else if (view.market || event.target.matches('textarea,select')) return;
    else if (key === 'ArrowUp' || key === 'ArrowDown') {
      const index = visible.findIndex(p => p.id === view.selection);
      if (index >= 0) select(visible[Math.max(0, Math.min(visible.length - 1, index + (key === 'ArrowDown' ? 1 : -1)))].id);
    } else if (search && key === 'Enter') $('search').blur();
    else return;
    event.preventDefault();
  });

  function context(value) {
    const previous = english;
    english = value.language === 'en';
    document.documentElement.lang = english ? 'en' : 'zh-CN';
    document.documentElement.dataset.skin = value.skin || 'classic';
    document.documentElement.dataset.theme = value.theme || 'light';
    document.title = t('提示词库', 'Prompt Library');
    if (previous !== english && store.data) render(view.selection);
  }
  async function load() {
    $('status').replaceChildren();
    try {
      const [settings] = await Promise.all([toolbox.settings.get().catch(() => ({})), store.load()]);
      resetScope(settings?.start === 'star' ? 'star' : 'all');
      $('status').hidden = true;
      $('workspace').hidden = false;
      render();
    } catch {
      $('status').hidden = false;
      $('workspace').hidden = true;
      $('status').replaceChildren(glyph('warn', 'hero'), t('无法读取提示词库，原文件已保留。',
        'Could not read the library. The original file was preserved.'), button('secondary', t('重试', 'Retry'), load));
    }
  }
  toolbox.onContextChanged(context);
  toolbox.getContext().then(context);
  load();
})();
