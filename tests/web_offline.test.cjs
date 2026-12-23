'use strict';
const {test}=require('node:test');
const assert=require('node:assert/strict');
const vm=require('node:vm');
const {readFileSync}=require('node:fs');
const {join}=require('node:path');
const {setImmediate:flush}=require('node:timers/promises');
const examples=process.env.ZBOX_SDK_EXAMPLES||join(__dirname,'../SDK/Examples');
const sdk=readFileSync(join(__dirname,'../src/web_offline_bridge.hpp'),'utf8').split('LR"JS(')[1].split(')JS"')[0];

// Run the production document-start script in a fresh realm. Only the DOM and
// the WebView2 transport are doubles, the sample app scripts are unmodified.
function page(){
  const nodes=new Map(),listeners={},sent=[],data=new Map(),chunks=[];
  function node(key){
    if(!nodes.has(key))nodes.set(key,{
      style:{},value:'',disabled:false,focus(){},select(){this.selected=true},
      setAttribute(k,v){this[k]=v},addEventListener(k,f){this[k]=f}
    });
    return nodes.get(key);
  }
  const host={grants:['settings.read','settings.open','storage.readText','storage.writeText','file.export'],
              preferences:{size:16,count:true,font:'System'},denied:new Set()};
  const world=vm.createContext({
    location:{origin:'https://zbox.localhost'},
    document:{documentElement:{dataset:{}},querySelector:node},
    addEventListener:(name,listener)=>(listeners[name]??=[]).push(listener),
    setTimeout,clearTimeout,queueMicrotask,TextEncoder,btoa,
    chrome:{webview:{postMessage:message=>{
      sent.push(message);
      if(message.type!=='service')return;
      const {id,method,value}=message;
      let result=true;
      if(method==='capabilities.get')result=host.grants.slice();
      if(method==='settings.read')result={...host.preferences};
      if(method==='storage.readText')result=data.get(value.path)??null;
      if(method==='storage.writeText')data.set(value.path,value.text);
      if(method==='transfer.begin'){chunks.length=0;result='token'}
      if(method==='transfer.append')chunks.push(Buffer.from(value.data,'base64'));
      if(method==='file.save')result=value.name;
      const ok=!host.denied.has(method);
      queueMicrotask(()=>world.__zboxDataReply(id,{ok,value:result,code:'permission_denied'}));
    }}}
  });
  vm.runInContext("window=top=globalThis;class Navigator{};class Document{execCommand(){}};class HTMLInputElement{};class ErrorEvent{};window.WebSocket=class {};Navigator.prototype.sendBeacon=()=>true;",world);
  vm.runInContext(sdk+"('private-activation',{language:'zh-CN',theme:'light'})",world);
  return {world,node,sent,host,data,chunks,api:world.toolbox,
    emit:(name,event)=>listeners[name].forEach(listener=>listener({...event,composedPath:()=>[]})),
    async load(app){
      const folder=join(examples,app);
      const html=readFileSync(join(folder,'index.html'),'utf8');
      for(const item of html.matchAll(/<script[^>]*src="([^"]+)"/g))
        vm.runInContext(readFileSync(join(folder,item[1]),'utf8'),world,{filename:item[1]});
      await flush();
    }
  };
}

test('v3 exposes only the offline SDK, not official services',async()=>{
  const {world,api,host,sent}=page();
  assert.equal(api.bridgeVersion,1);
  assert.equal(world.__zboxOffline,true);
  assert.equal(world.__zboxStartupFailed,false);
  assert.equal(world.WebSocket,undefined);
  assert.equal(vm.runInContext('Navigator.prototype.sendBeacon',world),undefined);
  assert.equal(vm.runInContext('Document.prototype.execCommand',world),undefined);
  for(const key of ['network','archive','assistant','news','links','window'])assert.equal(api[key],undefined);
  assert.equal(api.clipboard.readText,undefined);
  assert.equal(api.files.chooseExportDirectory,undefined);
  assert.ok(Object.isFrozen(api)&&Object.isFrozen(api.settings));
  assert.equal((await api.getContext()).language,'zh-CN');
  assert.deepEqual(await api.capabilities.get(),host.grants);
  assert.equal((await api.settings.get()).size,16);
  assert.equal(await api.lifecycle.ready(),true);
  assert.equal(await api.lifecycle.setDirty(true),true);
  assert.equal(sent.at(-1).value,true);
  host.denied.add('settings.open');
  await assert.rejects(api.settings.open(),{code:'permission_denied'});
});
test('only a failed package script or stylesheet invalidates the offline bootstrap',()=>{
  const {world,emit}=page();
  emit('error',{isTrusted:true,target:{tagName:'SCRIPT',src:'https://example.invalid/script.js'}});
  emit('error',{isTrusted:false,target:{tagName:'SCRIPT',src:'https://zbox.localhost/app.js'}});
  assert.equal(world.__zboxStartupFailed,false);
  emit('error',{isTrusted:true,target:{tagName:'SCRIPT',src:'https://zbox.localhost/app.js'}});
  assert.equal(world.__zboxStartupFailed,true);
  const stylesheet=page();
  stylesheet.emit('error',{isTrusted:true,target:{tagName:'LINK',rel:'stylesheet',href:'https://zbox.localhost/s.css'}});
  assert.equal(stylesheet.world.__zboxStartupFailed,true);
});
test('synthetic events, repeats and keyboard-generated duplicate clicks grant nothing',()=>{
  const {sent,emit}=page();
  emit('click',{type:'click',button:0,isTrusted:false});
  emit('click',{type:'click',button:2,isTrusted:true});
  emit('keydown',{type:'keydown',key:'Enter',isTrusted:true,repeat:true});
  emit('keydown',{type:'keydown',key:'x',isTrusted:true});
  assert.equal(sent.length,0);
  emit('keydown',{type:'keydown',key:'Enter',isTrusted:true});
  emit('click',{type:'click',detail:0,button:0,isTrusted:true});
  assert.deepEqual(sent,['private-activation']);
});
test('open replay, resume, revocation and registered action responses',async()=>{
  const {world,api,sent}=page();
  let opens=0,resumes=0,changes=0;
  world.__zboxLifecycle('open',{id:'r',readClipboard:false});
  const off=api.lifecycle.onOpen(event=>{assert.equal(event.readClipboard,false);opens++});
  await flush();off();world.__zboxLifecycle('open',{id:'r2',readClipboard:false});
  api.lifecycle.onResume(()=>resumes++);
  world.__zboxLifecycle('resume');
  const stop=api.capabilities.onChanged(()=>changes++);
  world.__zboxLifecycle('capabilities',[]);stop();world.__zboxLifecycle('capabilities',[]);
  assert.deepEqual([opens,resumes,changes],[1,1,1]);
  const unregister=api.actions.register('echo',args=>({text:args.text}));
  assert.throws(()=>api.actions.register('echo',()=>({})),{code:'invalid_action'});
  world.__zboxInvoke({action:'echo',id:'r3',arguments:{text:'中文'}});
  await flush();assert.equal(sent.at(-1).values.text,'中文');
  unregister();world.__zboxInvoke({action:'echo',id:'r4',arguments:{}});
  await flush();assert.equal(sent.at(-1).ok,false);
});
test('text-cleaner SDK sample formats, copies and handles a revoked clipboard grant',async()=>{
  const {node,world,sent,host,load}=page();
  await load('text-cleaner');
  node('#input').value='  原文 \n\n\n hello  ';node('#input').input();
  await node('#copy').onclick();
  assert.equal(sent.at(-1).method,'clipboard.writeText');
  assert.equal(sent.at(-1).value,'原文\n\nhello');
  world.__zboxContext({theme:'dark',language:'en'});
  assert.equal(node('h1').textContent,'Text Cleaner');
  host.denied.add('clipboard.writeText');await node('#copy').onclick();
  assert.equal(node('#result').selected,true);
});
test('drafts SDK sample restores, saves, exports UTF-8 chunks and observes settings and grants',async()=>{
  const {node,world,sent,load,data,chunks}=page();
  data.set('drafts/current.txt','恢复草稿');
  await load('drafts');
  assert.equal(node('#draft').value,'恢复草稿');
  const text='草稿😀'.repeat(2600);
  node('#draft').value=text;node('#draft').input();
  assert.equal(node('#save').disabled,false);
  await node('#save').onclick();
  assert.equal(data.get('drafts/current.txt'),text);
  assert.equal(sent.at(-1).method,'lifecycle.setDirty');
  assert.equal(sent.at(-1).value,false);
  await node('#export').onclick();
  assert.ok(chunks.length>1);
  assert.equal(Buffer.concat(chunks).toString(),text);
  assert.equal(sent.at(-1).method,'file.save');
  assert.equal(sent.at(-1).value.name,'draft.txt');
  world.__zboxContext({theme:'dark',language:'en'});
  assert.equal(node('h1').textContent,'Local Draft');
  assert.equal(node('#save').textContent,'Save');
  assert.equal(world.document.documentElement.dataset.theme,'dark');
  world.__zboxLifecycle('settings',{size:20,title:'Example',count:false,font:'Monospace'});
  assert.equal(node('#draft').style.fontSize,'20px');
  assert.equal(node('#draft').style.fontFamily,'monospace');
  assert.equal(node('#count').textContent,'');
  assert.equal(node('#draft').value,text);
  assert.equal(node('h1').textContent,'Example');
  world.__zboxLifecycle('capabilities',[]);
  assert.equal(node('#export').disabled,true);
  assert.equal(node('#settings').disabled,true);
});
