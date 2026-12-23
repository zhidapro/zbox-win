// The host reads this same snapshot for the saved count and JSON backup.
const PromptLibrary = (() => {
  'use strict';
  const path = 'prompts/library.json';
  const epoch = Date.UTC(2001, 0, 1); // Foundation Date's reference date
  const now = () => (Date.now() - epoch) / 1000;
  const uuid = () => crypto.randomUUID().toUpperCase();
  const byTitle = new Intl.Collator(undefined, {numeric: true, sensitivity: 'base'}).compare;
  const validID = id => typeof id === 'string' && /^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/i.test(id);

  function parseTags(text) {
    return [...new Set(text.split(/[,，、\r\n\v\f\u0085\u2028\u2029]/u)
      .map(tag => tag.replace(/^[#\s]+/u, '').trim()).filter(Boolean))];
  }

  function validSource(text) {
    if (text === '') return true;
    if (typeof text !== 'string' || /[\\\s\p{Cc}]/u.test(text)) return false;
    const host = /^https?:\/\/([^/?#]+)/i.exec(text)?.[1];
    if (!host || host.includes('@') || host.endsWith(':')) return false;
    try {
      const url = new URL(text);
      return url.port !== '0' && !url.hostname.startsWith('.') && !url.hostname.includes('..') &&
        (/^[\w.-]+$/.test(url.hostname) || /^\[[a-f\d:]+\]$/i.test(url.hostname));
    } catch { return false; }
  }

  // Only match the original text. Values like "$1", "{{another}}" and newlines stay literal.
  function *pieces(text, values = new Map()) {
    let offset = 0;
    for (const match of text.matchAll(/\{\{([^{}\r\n]+)\}\}/g)) {
      const name = match[1].trim();
      if (!name || name.length > 40 || /[\v\f\u0085\u2028\u2029]/u.test(name)) continue;
      if (match.index > offset) yield {text: text.slice(offset, match.index)};
      const value = values.get(name);
      yield {name, text: value?.trim() ? value : match[0]};
      offset = match.index + match[0].length;
    }
    if (offset < text.length) yield {text: text.slice(offset)};
  }

  function variables(text) {
    const keys = new Set();
    for (const part of pieces(text)) if (part.name) keys.add(part.name);
    return [...keys];
  }

  function rendered(text, values) {
    let result = '';
    for (const part of pieces(text, values)) {
      if (result.length + part.text.length > 4000000) throw Error('clipboard_limit');
      result += part.text;
    }
    return result;
  }

  function validate(snapshot) {
    const require = (ok, error = 'invalid_library') => { if (!ok) throw Error(error); };
    require(snapshot?.version === 1 && Array.isArray(snapshot.groups) && Array.isArray(snapshot.prompts));
    const names = new Set(['未分组', 'ungrouped']), groups = new Set(), ids = new Set();
    for (const group of snapshot.groups) {
      require(validID(group.id) && !groups.has(group.id));
      require(typeof group.name === 'string' && group.name.trim(), 'invalid_group');
      const name = group.name.trim().toLowerCase();
      require(!names.has(name), 'duplicate_group');
      groups.add(group.id);
      names.add(name);
    }
    for (const p of snapshot.prompts) {
      require(validID(p.id) && !ids.has(p.id));
      ids.add(p.id);
      require(typeof p.title === 'string' && p.title.trim(), 'invalid_title');
      require(typeof p.text === 'string' && p.text.trim(), 'invalid_text');
      require(validSource(p.source), 'invalid_source');
      require(p.groupID == null || groups.has(p.groupID), 'invalid_group');
      require(Array.isArray(p.tags) && p.tags.every(tag => typeof tag === 'string' && tag) &&
        new Set(p.tags).size === p.tags.length);
      require(typeof p.starred === 'boolean' && Number.isFinite(p.edited) &&
        (p.lastCopied == null || Number.isFinite(p.lastCopied)) &&
        Number.isSafeInteger(p.copyCount) && p.copyCount >= 0);
    }
    return snapshot;
  }

  function decode(raw) {
    if (raw === null) return {version: 1, groups: [], prompts: []};
    const library = JSON.parse(raw);
    for (const item of [...library.groups, ...library.prompts]) {
      item.id = item.id.toUpperCase();
      if (item.groupID != null) item.groupID = item.groupID.toUpperCase();
    }
    return validate(library);
  }

  // Keep short searchable fields only while the corresponding record is live.
  // Repeated keystrokes needn't rebuild a concatenated string for every prompt.
  const searchFields = new WeakMap();
  function matches(prompt, terms, tagMatches) {
    let fields = searchFields.get(prompt);
    if (!fields || fields.title !== prompt.title || fields.text !== prompt.text) {
      fields = {title: prompt.title, text: prompt.text};
      if (prompt.title.length + prompt.text.length <= 2048) searchFields.set(prompt, fields);
    }
    fields.lowerTitle ??= fields.title.toLowerCase();
    return terms.every(term => {
      if (fields.lowerTitle.includes(term)) return true;
      for (const tag of prompt.tags) {
        let lower = tagMatches.get(tag);
        if (lower === undefined) {
          lower = tag.toLowerCase();
          if (tagMatches.size < 128) tagMatches.set(tag, lower);
        }
        if (lower.includes(term)) return true;
      }
      fields.lowerText ??= fields.text.toLowerCase();
      return fields.lowerText.includes(term);
    });
  }

  function filter(prompts, {scope = 'all', tags = new Set(), query = '', sort = 'edited'} = {}) {
    const terms = query.trim().toLowerCase().split(/\s+/).filter(Boolean);
    const selectedTags = [...tags], tagMatches = new Map();
    return prompts.filter(p => {
      if (scope === 'star' && !p.starred || scope === 'recent' && p.lastCopied == null) return false;
      if (!['all', 'recent', 'star'].includes(scope) && scope !== (p.groupID || 'ungrouped')) return false;
      if (!selectedTags.every(tag => p.tags.includes(tag))) return false;
      return !terms.length || matches(p, terms, tagMatches);
    }).sort((a, b) => {
      if (sort === 'title') return byTitle(a.title, b.title) || b.edited - a.edited;
      if (sort === 'uses' && a.copyCount !== b.copyCount) return b.copyCount - a.copyCount;
      if (sort === 'recent' && a.lastCopied !== b.lastCopied)
        return (b.lastCopied ?? -Infinity) - (a.lastCopied ?? -Infinity) || b.edited - a.edited;
      return b.edited - a.edited;
    });
  }

  function replace(items, item) {
    const index = items.findIndex(other => other.id === item.id);
    if (index >= 0) items[index] = item;
    else items.push(item);
  }

  class Store {
    constructor(storage) { this.storage = storage; }

    async load() {
      const raw = await this.storage.readText(path);
      this.data = decode(raw);
      this.raw = raw;
    }

    // Keep the live model and the current draft intact on read, validation or write failure.
    async commit(change) {
      if (!this.data || this.saving) throw Error('unavailable');
      this.saving = true;
      try {
        const next = structuredClone(this.data);
        change(next);
        const text = JSON.stringify(validate(next));
        if (await this.storage.readText(path) !== this.raw) throw Error('changed');
        await this.storage.writeText(path, text);
        this.raw = text;
        this.data = next;
      } finally { this.saving = false; }
    }

    save(prompt, group) {
      return this.commit(next => {
        if (group) replace(next.groups, {...group, name: group.name.trim()});
        if (prompt) {
          const entry = {
            ...prompt, title: prompt.title.trim(), text: prompt.text.trim(), source: prompt.source.trim(),
            groupID: group?.id || prompt.groupID, tags: parseTags(prompt.tags.join(',')), edited: now()
          };
          if (!entry.groupID) delete entry.groupID;
          replace(next.prompts, entry);
        }
      });
    }

    removeGroup(id) {
      return this.commit(next => {
        next.groups = next.groups.filter(g => g.id !== id);
        for (const prompt of next.prompts) if (prompt.groupID === id) delete prompt.groupID;
      });
    }

    remove(id) { return this.commit(next => { next.prompts = next.prompts.filter(p => p.id !== id); }); }
    star(id) {
      return this.commit(next => {
        const item = next.prompts.find(p => p.id === id);
        item.starred = !item.starred;
      });
    }

    async copy(prompt, values, template, clipboard) {
      if (!template) {
        const missing = variables(prompt.text).find(name => !values.get(name)?.trim());
        if (missing) return {missing};
      }
      await clipboard.writeText(template ? prompt.text : rendered(prompt.text, values));
      try {
        await this.commit(next => {
          const item = next.prompts.find(p => p.id === prompt.id);
          if (item.copyCount < Number.MAX_SAFE_INTEGER) item.copyCount++;
          item.lastCopied = now();
        });
        return {recorded: true};
      } catch { return {recorded: false}; }
    }
  }
  return {Store, uuid, epoch, byTitle, parseTags, validSource, variables, pieces, rendered, filter, decode};
})();
