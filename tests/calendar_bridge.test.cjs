const assert=require('node:assert/strict'),fs=require('node:fs'),vm=require('node:vm'),path=require('node:path');
const source=fs.readFileSync(path.join(__dirname,'../src/web_bridge.hpp'),'utf8').split('LR"JS(')[1].split(')JS"')[0];
const transfers=new Map(),files=new Map(),messages=[];let disposed,next=0;
const window={addEventListener:(name,callback)=>{if(name==='pagehide')disposed=callback;}};
const chrome={webview:{postMessage:message=>{messages.push(message);queueMicrotask(()=>{
 let value=true;const {method,id,value:v}=message;
 if(method==='transfer.begin'){value=String(++next);transfers.set(value,[]);}
 if(method==='transfer.append')transfers.get(v.id).push(Buffer.from(v.data,'base64'));
 if(method==='transfer.discard')transfers.delete(v.id);
 if(method==='storage.writeText')files.set(v.path,v.transfer?Buffer.concat(transfers.get(v.transfer)).toString('utf8'):v.text);
 if(method==='storage.readText')value=files.get(v.path)??null;
 if(method==='network.fetch')value={status:404,text:''};
 window.__zboxDataReply(id,{ok:true,value});
 });}}};
vm.runInNewContext(source,{window,top:window,chrome,TextEncoder,setTimeout,clearTimeout,queueMicrotask,btoa:s=>Buffer.from(s,'binary').toString('base64')});
(async()=>{
 let resumes=0,clocks=0;const off=window.toolbox.lifecycle.onResume(()=>resumes++);window.toolbox.lifecycle.onClockChanged(()=>clocks++);window.__zboxLifecycle('resume');off();window.__zboxLifecycle('resume');window.__zboxLifecycle('clockChanged');assert.equal(resumes,1);assert.equal(clocks,1);
 const text='农历与缓存'.repeat(6000);await window.toolbox.storage.writeText('calendar-data/2027.json',text);assert.equal(await window.toolbox.storage.readText('calendar-data/2027.json'),text);assert.equal(transfers.size,0);
 assert(messages.every(m=>Buffer.byteLength(JSON.stringify(m))<=65536));assert.equal((await window.toolbox.network.fetch('https://example.com/2027.json')).status,404);disposed();
 console.log('PASS shared SDK lifecycle subscriptions, UTF-8 storage chunking, 64 KiB messages and status replies');
})().catch(error=>{console.error(error);process.exitCode=1;});
