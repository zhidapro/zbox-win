'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const feeds = require('../resources/web/hot-news/feeds.js');
const NewsModel = require('../resources/web/hot-news/model.js');

const now = Date.parse('2026-12-20T08:33:00Z');
const load = (id, raw) => feeds.load(id, async () => raw, () => true, now);
const only = (...ids) => Object.fromEntries(feeds.ids.map(id => ['feed.' + id, String(ids.includes(id))]));
const baidu = (...words) => JSON.stringify({success: true, data: {cards: [
  {typeName: 'realtime', updateTime: 1750000000, topContent: [{word: '固定项'}],
   content: words.map(word => ({word, hotScore: '7809416', hotTag: '1'}))}
]}});
const idle = () => new Promise(resolve => setImmediate(resolve));

test('source order repairs duplicates, preserves disabled slots and appends omitted IDs', () => {
  assert.deepEqual(feeds.enabled({}), ['weibo','zhihu','baidu','github','ai','douyin','red','kuaishou','x']);
  const settings = {feedOrder: 'github,hn,unknown,github,weibo', 'feed.github': 'false', 'feed.hn': 'true'};
  assert.deepEqual(feeds.enabled(settings), ['hn','weibo','zhihu','baidu','ai','douyin','red','kuaishou','x']);
  settings['feed.github'] = 'true';
  assert.equal(feeds.enabled(settings)[0], 'github');
});

test('links and cached boards reject unsafe destinations and duplicate titles by URL', async () => {
  const bad = ['file:///secret', 'http://example.org/', 'javascript:doSomething()', 'https://name@domain.com/',
    'https://example.org:8080/', 'https://127.0.0.1/', 'https://host.local/', 'https://a.localhost/',
    'https://a.com\\path', 'https://example.org/\nhello', 'https://example.org/' + 'a'.repeat(8192)];
  for (const raw of bad) assert.equal(feeds.safe(raw), undefined, raw);
  const board = await load('baidu', baidu('C++ & #AI?', 'C++ & #AI?', '   '));
  assert.deepEqual(board.items, [{title: 'C++ & #AI?', kind:'search', tag:'新', metric:'780.9 万',
    url:'https://www.baidu.com/s?wd=C%2B%2B%20%26%20%23AI%3F'}]);
  assert.equal(board.published, 1750000000000);
  const invalid = bad.map(url => ({...board.items[0], url}));
  assert.throws(() => feeds.validate({items: invalid, fetched: now}));
});

test('Weibo skips ads, preserves hashtags and uses only the first usable source', async () => {
  const raw = JSON.stringify({ok: 1, data: {realtime: [
    {word: '冬夜', word_scheme: '#冬夜#', num: 1201200, label_name: '热'}, {word: '广告', is_ad: '1'},
    {word: '推广', is_ad: 1}, {word: 'A+B & C', num: '9400', label_name: '其他'}
  ]}});
  const feed = await feeds.load('weibo', async (_, step) => {assert.equal(step, 0); return raw;});
  assert.deepEqual(feed.items.map(i => i.kind), ['topic', 'search']);
  assert.equal(feed.items[0].metric, '120.1 万');
  assert.equal(feed.items[1].url, 'https://s.weibo.com/weibo?q=A%2BB%20%26%20C');
  const requested = [];
  const snapshot = JSON.stringify({boards: [{platform:'weibo', ok:true, fetched_at:'2026-12-20T16:29:03.000000000+08:00',
    items:[{rank:2, title:'晚霞', hot:9100}, {rank:1, title:'云海', hot:300000}]}]});
  const fetch = async (_, step) => {
    requested.push(step);
    return ['<login>', '<html>Unavailable</html>', snapshot,
            '{"code":200,"data":[{"title":"后备榜","link":"https://wrong.example/"}]}'][step];
  };
  const fresh = await feeds.load('weibo', fetch, () => true, now);
  assert.deepEqual(requested, [0,1,2]);
  assert.deepEqual(fresh.items.map(i => i.title), ['云海', '晚霞']);
  assert.equal(fresh.source, 'solarhell.github.io');
  const expired = await feeds.load('weibo', fetch, () => true, now + 3600000);
  assert.equal(expired.source, '60s.viki.moe');
  assert.equal(new URL(expired.items[0].url).hostname, 's.weibo.com');
  let calls = 0;
  await assert.rejects(feeds.load('weibo', async () => { calls++; throw Error('cancelled'); }), /cancelled/);
  assert.equal(calls, 1);
});

test('Zhihu validates question URLs, removes tracking and keeps mobile IDs exact', async () => {
  const web = await load('zhihu', JSON.stringify({data: ['https://www.zhihu.com/question/123?source=feed',
    'https://www.zhihu.com.example.org/question/9', 'https://www.zhihu.com/question/123/answer/4'].map(url =>
      ({card_label: {type:'new'}, target:{title_area:{text:'冬天'}, metrics_area:{text:'127 万热度'}, link:{url}}}))}));
  assert.deepEqual(web.items, [{kind:'question', url:'https://www.zhihu.com/question/123', title:'冬天', tag:'新', metric:'127 万'}]);
  const mobile = await feeds.load('zhihu', async (_, step) => step === 1 ?
    '{"data":[{"target":{"type":"question","id":2117593105037893837,"title":"星星"},"detail_text":"3024 万热度"}]}' : '');
  assert.equal(mobile.items[0].url, 'https://www.zhihu.com/question/2117593105037893837');
});

test('Douyin uses Beijing time and Kuaishou chooses unique, valid video IDs without executing scripts', async () => {
  const douyin = await load('douyin', '{"status_code":0,"active_time":"2026-12-20 15:47:21","word_list":[{"word":"冬/夏","label":3,"hot_value":10000000}]}');
  assert.equal(douyin.items[0].url, 'https://www.douyin.com/search/%E5%86%AC%2F%E5%A4%8F');
  assert.equal(douyin.published, Date.parse('2026-12-20T07:47:21Z'));
  const page = '<script>window.__APOLLO_STATE__=' + JSON.stringify({defaultClient:{
    '$ROOT_QUERY.visionHotRank({})': {result:1, items: ['pin','a','missing','b','a','c'].map(id => ({id}))},
    pin: {rank:0, name:'置顶', photoIds:{json:['bad']}},
    a: {rank:1, name:'大雪', hotValue:'1199.1万', photoIds:{json:['3snow']}},
    b: {rank:2, name:'日落', photoIds:{json:['3snow','3sun']}},
    c: {rank:3, name:'无效', photoIds:{json:['../other']}}
  }}) + ';(function(){throw Error()})();</script>';
  const board = await load('kuaishou', page);
  assert.deepEqual(board.items.map(i => i.url), ['https://www.kuaishou.com/short-video/3snow', 'https://www.kuaishou.com/short-video/3sun']);
  assert.equal(board.items[0].metric, '1199.1 万');
});

test('AIHOT prefers originals and restricts alternate links, Sina rejects stale or foreign stories', async () => {
  const ai = await load('ai', JSON.stringify({items:[
    {rank:2, title:'话题', links:{story:'https://aihot.news/story/2', original:'file:///bad'}},
    {rank:1, title:'新模型', sourceCount:7, links:{original:'https://example.org/model'}},
    {rank:3, title:'补充', links:{original:'https://x.com/research/status/3'}},
    {rank:4, title:'报道', links:{aihot:'https://aihot.news/items/4'}},
    {rank:5, title:'无效地址', links:{story:'https://invalid.example/story/5'}}
  ]}));
  assert.deepEqual(ai.items.map(i => i.kind), ['article','event','post','article']);
  assert.equal(ai.items[0].metric, '7 个来源');
  const body = JSON.stringify({status:0, data:{date:now/1000, hotList:[
    'https://so.sina.cn/search?q=test', 'http://k.sina.com.cn/123.html', 'https://news.sina.cn.example.com/4'
  ].map(url => ({base:{base:{url}}, info:{title:'标题', hotValue:'33万'}}))}});
  assert.deepEqual((await load('sina', body)).items.map(i => i.kind), ['search','article']);
  await assert.rejects(feeds.load('sina', async () => body, () => true, now + 86400000));
});

const post = (id, repliesCount, text) => ({id, repliesCount, text, lang:'zh', screenName:'user_1', authorName:'作者',
  tweetCreatedAt: '2026-12-20T08:00:00Z', sourceUrl:'https://x.com/user_1/status/' + id});
function page(rows, extra = '') {
  const stream = 'a:[1]\n23:' + JSON.stringify(['$', '$Lf', null, {range:'24h', risingTweets:rows}]) + '\n' + extra;
  return [stream.slice(0,37), stream.slice(37)].map(part =>
    '<script>self.__next_f.push(' + JSON.stringify([1, part]) + ')</script>').join('');
}
test('X combines two 24h lists by replies, validates posts, decodes UTF-8 references and tolerates partial failure', async () => {
  const long = '雪🌨️\n下一行' + '长'.repeat(1200);
  const a = page([post('9',2,'旧讨论'), post('10',4,'星空\n摄影 https://t.co/link'), post('9',7,'新讨论'),
    post('3',99,'https://example.org'), {...post('4',99,'错误'),sourceUrl:'https://x.com.bad.test/user_1/status/4'},
    {...post('5',99,'过去'),tweetCreatedAt:'2026-12-19T08:00:00Z'}, {...post('6',99,'外语'),lang:'ja'}]);
  const b = page([{...post('12',12,'News https://\nexample.org'),lang:'en'}, post('10',3,'重复'),
    post('51',1,'$2b'), post('52',20,'$missing')], '2b:T' + Buffer.byteLength(long).toString(16) + ',' + long + '2c:[1]\n');
  const board = await feeds.load('x', async (_, step) => step ? b : a, () => true, now);
  assert.deepEqual(board.items.map(i => i.post.replyCount), [12,7,4,1]);
  assert.deepEqual(board.items.slice(0,3).map(i => i.title), ['News','新讨论','星空 摄影']);
  assert.equal([...board.items[3].title].length, 1000);
  const partial = await feeds.load('x', async (_, step) => { if (step) throw Error('timeout'); return a; }, () => true, now);
  assert.equal(partial.items.length, 2);
  await assert.rejects(feeds.load('x', async (_, step) => { if (step) throw Error('cancelled'); return a; }, () => true, now));
});

test('search keeps ranks beyond the preview, keyboard and click open the same link, X never goes to disk', async () => {
  const opened = [], paths = [], calls = [];
  const model = new NewsModel(feeds, {
    news:{fetch:async id => {
      calls.push(id);
      return id === 'x' ? page([{...post('10',5,'摄影'), tweetCreatedAt:new Date(Date.now() - 2000).toISOString()}]) :
        baidu(...Array.from({length:10}, (_,i) => '故事' + i), 'AI 天气');
    }},
    storage:{readText:async path => paths.push(path) && null, writeText:async path => paths.push(path)},
    links:{open:async url => opened.push(url)}
  }, () => {});
  model.apply(only('baidu','x'));
  await idle();
  assert.deepEqual(paths, ['cache/baidu.json','cache/baidu.json']);
  assert.equal(model.sections()[0].visible.length, 10);
  model.move(1,false); model.move(1,false); model.move(1,true);
  assert.equal(model.cursor, 'x:https://x.com/user_1/status/10');
  for (const query of [' 摄影 ', '作者', '@USER_1']) {
    model.query = query;
    assert.equal(model.sections()[0].id, 'x');
  }
  model.query = ' ai ';
  const story = model.sections()[0].visible[0];
  assert.equal(story.rank, 11);
  await model.activate();
  await model.visit('baidu', story);
  assert.deepEqual(opened, [story.item.url, story.item.url]);
  assert.equal(model.read.size,1);
  model.present(true,'baidu');
  model.apply({...only('baidu','x'), feedOrder:'x,baidu'});
  assert.equal(model.selected,'baidu');
  assert.equal(calls.length,3);
  model.apply(only('x'));
  assert.equal(model.selected,null);
  await model.visit('baidu', story);
  model.stop();
  await model.visit('x');
  assert.equal(opened.length,2);
});

test('offline restore, retry, stale response after clear, cache write failure and re-enabled sources', async () => {
  const old = await load('baidu', baidu('缓存'));
  const storage = {readText:async () => JSON.stringify(old), writeText:async () => {throw Error('disk_full');}};
  const news = {fetch:async () => {throw Error('offline');}};
  const model = new NewsModel(feeds, {storage,news}, () => {});
  model.apply(only('baidu'));
  await idle();
  assert.equal(model.failures.size,1);
  assert.deepEqual(model.boards.get('baidu'),old);
  news.fetch = async () => baidu('更新');
  await model.refresh(model.failures);
  assert.equal(model.boards.get('baidu').items[0].title,'更新');
  assert.equal(model.cacheError,true);
  let finish, writes = 0;
  storage.writeText = async () => { writes++; };
  news.fetch = () => new Promise(resolve => { finish = resolve; });
  const waiting = model.refresh();
  model.apply({...only('baidu'),cacheRevision:'1'});
  finish(baidu('过时'));
  await waiting;
  assert.equal(model.boards.size,0);
  assert.equal(writes,0);
  model.apply({...only(),cacheRevision:'1'});
  news.fetch = async () => baidu('重新获取');
  model.apply({...only('baidu'),cacheRevision:'1'});
  await idle();
  assert.equal(writes,1);
  assert.equal(model.boards.get('baidu').items[0].title,'重新获取');
});
