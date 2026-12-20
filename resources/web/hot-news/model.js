'use strict';

class NewsModel {
  constructor(feeds, services, changed) {
    this.feeds = feeds;
    this.services = services;
    this.changed = changed;
    this.enabled = [];
    this.boards = new Map();
    this.loading = new Map();
    this.failures = new Set();
    this.read = new Set();
    this.active = true;
    this.selected = this.cursor = null;
    this.list = false;
    this.query = '';
  }

  apply(settings) {
    if (!this.active) return;
    const enabled = this.feeds.enabled(settings), added = enabled.filter(id => !this.enabled.includes(id));
    const revision = settings.cacheRevision || '';
    const clear = this.revision !== undefined && revision !== this.revision;
    this.revision = revision;
    this.enabled = enabled;
    if (!enabled.includes(this.selected)) this.selected = null;
    for (const id of this.feeds.ids) {
      if (!clear && enabled.includes(id)) continue;
      // Invalidate the token before any late response can write or publish.
      this.loading.delete(id);
      this.boards.delete(id);
      this.failures.delete(id);
    }
    if (clear) {
      this.read.clear();
      this.cursor = null;
      this.cacheError = false;
    } else {
      this.refresh(added, true);
    }
    this.changed();
  }

  stop() {
    this.active = false;
    this.loading.clear();
    this.boards.clear();
  }

  refresh(ids = this.enabled, restore = false) {
    return Promise.all([...ids].map(id => this.update(id, restore)));
  }

  async update(id, restore) {
    if (!this.active || !this.enabled.includes(id) || this.loading.has(id)) return;
    const token = Symbol(), path = 'cache/' + id + '.json';
    const current = () => this.loading.get(id) === token;
    this.loading.set(id, token);
    this.failures.delete(id);
    this.changed();

    // X content is display-only. Do not even try to read it from disk.
    if (restore && id !== 'x') {
      try {
        const text = await this.services.storage.readText(path);
        if (!current()) return;
        if (text) {
          const saved = JSON.parse(text);
          if ((saved.cacheRevision || '') === this.revision) {
            this.boards.set(id, this.feeds.validate(saved));
            this.changed();
          }
        }
      } catch {
        if (!current()) return;
        this.cacheError = true;
      }
    }

    try {
      const board = await this.feeds.load(id, this.services.news.fetch, current);
      if (!current()) return;
      this.boards.set(id, board);
      if (id !== 'x') {
        try {
          await this.services.storage.writeText(path, JSON.stringify({...board, cacheRevision: this.revision}));
        } catch {
          if (current()) this.cacheError = true;
        }
      }
    } catch {
      if (current()) this.failures.add(id);
    } finally {
      if (current()) {
        this.loading.delete(id);
        this.changed();
      }
    }
  }

  get term() { return this.query.trim().toLowerCase(); }

  stories(id) {
    const term = this.term;
    const items = this.boards.get(id)?.items || [];
    const stories = [];
    items.forEach((item, index) => {
      if (term && !item.title.toLowerCase().includes(term) && !(item.post &&
          (item.post.author.toLowerCase().includes(term) || ('@' + item.post.handle.toLowerCase()).includes(term)))) return;
      stories.push({feed: id, item, rank: index + 1, key: id + ':' + item.url});
    });
    return stories;
  }

  sections() {
    const ids = this.selected ? [this.selected] : this.enabled;
    return ids.map(id => {
      const stories = this.stories(id);
      return {id, count: stories.length, visible: this.list || this.term ? stories : stories.slice(0, 10)};
    }).filter(section => !this.term || section.count);
  }

  present(list, selected = null) {
    this.list = list;
    this.selected = selected;
    this.cursor = null;
    this.changed();
  }

  move(step, across) {
    const sections = this.sections().map(s => s.visible).filter(rows => rows.length);
    const rows = sections.flat();
    if (!rows.length) return;
    const selected = row => row.key === this.cursor;
    const index = rows.findIndex(selected);
    if (index < 0) this.cursor = rows[0].key;
    else if (across) {
      const current = sections.findIndex(section => section.some(selected));
      const next = sections[current + step];
      if (next) this.cursor = next[Math.min(sections[current].findIndex(selected), next.length - 1)].key;
    } else this.cursor = rows[Math.min(rows.length - 1, Math.max(0, index + step))].key;
  }

  activate() {
    const rows = this.sections().flatMap(section => section.visible);
    const story = rows.find(row => row.key === this.cursor) || rows[0];
    if (story) return this.visit(story.feed, story);
  }

  async visit(id, story) {
    const address = story ? story.item.url : this.feeds.home(id);
    if (!this.active || !this.enabled.includes(id) || !this.feeds.safe(address)) return;
    try {
      await this.services.links.open(address);
      if (story) this.read.add(story.key);
    } catch { this.openError = true; }
    if (this.active) this.changed();
  }
}
if (typeof module !== 'undefined') module.exports = NewsModel;
