(() => {
  let next=0;
  const pending=new Map(), output=document.getElementById('result');
  const report=text=>{output.textContent+='\n'+text;};
  function send(method,value){
    const id=String(++next);pending.set(id,method);
    window.chrome.webview.postMessage(JSON.stringify({id,method,value}));
    report('pending '+method);
  }
  window.chrome.webview.addEventListener('message',event=>{
    const reply=event.data;
    if(!reply||!pending.has(reply.id)){report('unexpected reply');return;}
    const method=pending.get(reply.id);pending.delete(reply.id);
    report(method+': '+(reply.ok?'success':'rejected'));
  });
  document.getElementById('dirty').onclick=()=>send('lifecycle.setDirty',true);
  document.getElementById('clipboard').onclick=()=>send('clipboard.writeText','synthetic');
  document.getElementById('reload').onclick=()=>location.reload();
})();
