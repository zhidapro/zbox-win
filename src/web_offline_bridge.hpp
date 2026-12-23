#pragma once
// v3 receives just this document-start SDK. Never load the legacy SDK and
// attempt to remove its privileged services after the page has started.
inline constexpr const wchar_t* OfflineWebSDK=LR"JS(((activation, initialContext)=>{
'use strict';
if(window!==top)return;
const post=chrome.webview.postMessage.bind(chrome.webview);
const define=Object.defineProperty,freeze=Object.freeze;
const expose=(key,value)=>define(window,key,{value});
let failed=false, keyboard=false;
const origin=window.location.origin+'/';
window.addEventListener('error',event=>{
  if(!event.isTrusted)return;
  const node=event.target;
  // Fail on broken package resources. A blocked external request is still
  // denied by the browser policy, but must not close a functional offline UI.
  if((node?.tagName==='SCRIPT'&&node.src.startsWith(origin))||
     (node?.tagName==='LINK'&&node.rel==='stylesheet'&&node.href.startsWith(origin))||
     (event instanceof ErrorEvent&&event.filename?.startsWith(origin)))failed=true;
},true);
define(window,'__zboxStartupFailed',{get:()=>failed});
// Record trusted activation before page handlers. The native side matches an
// unguessable, per-document token held only by this closure. Never trust a
// page-supplied boolean or a script-created event.
const input=event=>{
  if(!event.isTrusted||event.repeat)return;
  if(event.type==='keydown'){
    if(event.key!=='Enter'&&event.key!==' '&&!(event.ctrlKey&&(event.key==='c'||event.key==='C')))return;
    keyboard=true;
  }else{
    if(event.button!==0)return;
    const duplicate=keyboard&&event.detail===0;
    keyboard=false;
    if(duplicate)return;
  }
  post(activation);
};
window.addEventListener('click',input,true);
window.addEventListener('keydown',input,true);
const block=event=>{event.preventDefault();event.stopImmediatePropagation()};
for(const event of ['drop','dragover','dragenter'])window.addEventListener(event,block,true);
window.addEventListener('click',event=>{
  if(event.composedPath().some(node=>node instanceof HTMLInputElement&&node.type==='file'))block(event);
},true);
const disable=(object,keys)=>{
  for(const key of keys)if(key in object)define(object,key,{value:undefined,configurable:false,writable:false});
};
disable(window,['RTCPeerConnection','webkitRTCPeerConnection','WebTransport','WebSocket','EventSource',
  'Worker','SharedWorker','Notification','PaymentRequest','webkitRequestFileSystem','showOpenFilePicker',
  'showSaveFilePicker','showDirectoryPicker','open','print']);
disable(Navigator.prototype,['geolocation','clipboard','mediaDevices','getUserMedia','webkitGetUserMedia',
  'serviceWorker','sendBeacon','share','bluetooth','usb','serial','hid','presentation','credentials','contacts']);
// Retain the user's normal keyboard shortcuts while disabling script-driven
// clipboard writes which do not go through the granted native bridge.
disable(Document.prototype,['execCommand']);
disable(HTMLInputElement.prototype,['showPicker']);
const pending=new Map(),handlers=new Map(),listeners=new Map();
let next=0,context=initialContext,lastOpen;
const failure=code=>Object.assign(new Error(code),{code});
const send=(method,value=null)=>new Promise((resolve,reject)=>{
  if(pending.size>=32)throw failure('busy');
  const id=++next;
  const timer=method==='file.save'?undefined:setTimeout(()=>{pending.delete(id);reject(failure('timeout'))},30000);
  pending.set(id,{resolve,reject,timer});
  try{post({type:'service',id,method,value})}
  catch(error){pending.delete(id);clearTimeout(timer);reject(error)}
});
const subscribe=(name,listener)=>{
  if(typeof listener!=='function')throw failure('invalid_listener');
  if(!listeners.has(name))listeners.set(name,new Set());
  const target=listeners.get(name);
  target.add(listener);
  return ()=>target.delete(listener);
};
const notify=(name,value)=>listeners.get(name)?.forEach(listener=>listener(value));
expose('__zboxDataReply',(id,result)=>{
  const reply=pending.get(id);if(!reply)return;
  pending.delete(id);clearTimeout(reply.timer);
  if(result.ok)reply.resolve(result.value);else reply.reject(failure(result.code));
});
expose('__zboxContext',value=>{context=value;notify('context',freeze({...context}))});
expose('__zboxLifecycle',(event,value)=>{
  if(event==='open')lastOpen=freeze(value);
  notify(event,value===undefined?undefined:freeze(value));
});
expose('__zboxInvoke',request=>{
  Promise.resolve().then(()=>{
    const handler=handlers.get(request.action);
    if(!handler)throw failure('action_not_implemented');
    return handler(freeze({...request.arguments}));
  }).then(values=>post({type:'result',id:request.id,ok:true,values}))
    .catch(()=>post({type:'result',id:request.id,ok:false}));
});
window.addEventListener('pagehide',()=>{
  for(const p of pending.values()){clearTimeout(p.timer);p.reject(failure('cancelled'))}
  pending.clear();handlers.clear();listeners.clear();
},{once:true});
expose('toolbox',freeze({
  bridgeVersion:1,
  getContext:async()=>({...context}),onContextChanged:f=>subscribe('context',f),
  capabilities:freeze({get:()=>send('capabilities.get'),onChanged:f=>subscribe('capabilities',f)}),
  settings:freeze({get:()=>send('settings.read'),open:()=>send('settings.open'),onChanged:f=>subscribe('settings',f)}),
  lifecycle:freeze({
    ready:()=>send('lifecycle.ready'),setDirty:value=>send('lifecycle.setDirty',!!value),
    onOpen:f=>{const off=subscribe('open',f);if(lastOpen){const event=lastOpen;queueMicrotask(()=>f(event))}return off},
    onResume:f=>subscribe('resume',f),onClockChanged:f=>subscribe('clockChanged',f)
  }),
  actions:freeze({register:(id,handler)=>{
    if(typeof id!=='string'||!id||typeof handler!=='function'||handlers.has(id))throw failure('invalid_action');
    handlers.set(id,handler);return ()=>handlers.delete(id);
  }}),
  clipboard:freeze({writeText:text=>send('clipboard.writeText',text)}),
  storage:freeze({readText:path=>send('storage.readText',{path}),writeText:(path,text)=>send('storage.writeText',{path,text})}),
  transfer:freeze({begin:size=>send('transfer.begin',{size}),append:value=>send('transfer.append',value),discard:id=>send('transfer.discard',{id})}),
  files:freeze({saveExport:(name,transfer)=>send('file.save',{name,transfer})})
}));
expose('__zboxOffline',true);
}))JS";
