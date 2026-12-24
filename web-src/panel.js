let lastReport,lastState,driverList=[],driverMatch=null,dlTimer=null,consentModel=null;

function renderQR(text){
 const box=$('qrSvg');if(!box||typeof qrcode!=='function')return;
 try{
  const qr=qrcode(0,'M');qr.addData(text);qr.make();
  const n=qr.getModuleCount(),q=3,sz=n+q*2;let d='';
  for(let r=0;r<n;r++)for(let c=0;c<n;c++)if(qr.isDark(r,c))d+='M'+(c+q)+' '+(r+q)+'h1v1h-1z';
  box.innerHTML='<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 '+sz+' '+sz+'" shape-rendering="crispEdges"><rect width="100%" height="100%" fill="#ffffff"/><path d="'+d+'" fill="#102a37"/></svg>';
 }catch(e){box.textContent='二维码生成失败：'+e.message}
}

function needDownload(x){return !!x&&x.download!==false}

function buildDrivers(list){
 const pick=$('driverPick'),sig=JSON.stringify(list);
 if(pick.dataset.sig===sig)return;
 pick.dataset.sig=sig;
 const old=pick.value;
 pick.replaceChildren(new Option('请选择打印机品牌和型号',''));
 const groups={};
 for(const x of list){
  let g=groups[x.brand];
  if(!g){g=document.createElement('optgroup');g.label=x.brand;pick.add(g);groups[x.brand]=g}
  g.append(new Option(x.model,x.key));
 }
 if(old&&list.some(x=>x.key===old))pick.value=old;
}

function chosenDriver(){
 if(driverMatch)return driverMatch;
 return driverList.find(x=>x.key===$('driverPick').value)||null;
}

function driverUI(v){
 const d=v.diagnostics,net=v.phase==='online'&&v.ip!=='0.0.0.0';
 const pick=$('driverPick'),det=$('detected');
 driverList=Array.isArray(v.drivers)?v.drivers:[];
 buildDrivers(driverList);
 const usb=(d.usb||'').toLowerCase();
 const connected=!!usb;
 driverMatch=connected&&d.driver?(driverList.find(x=>x.key===d.driver)||null):null;
 const chosen=chosenDriver();
 const hasDl=needDownload(chosen);
 const make=(d.manufacturer||'').trim(),mdl=(d.model||'').trim();
 const name1284=make&&mdl?(mdl.toLowerCase().startsWith(make.toLowerCase())?mdl:make+' '+mdl):(make||mdl);
 if(connected){
  det.hidden=false;
  if(driverMatch){
   det.textContent=needDownload(driverMatch)?
    '已识别到 USB 打印机：'+(name1284||driverMatch.model)+'，已自动匹配官方驱动。':
    '已识别到 USB 打印机：'+(name1284||driverMatch.model)+'，该型号无需驱动文件。';
  }else if(d.knownModel){
   det.textContent='已识别到打印机：'+d.knownBrand+' '+d.knownModel+'（'+usb.toUpperCase()+'）· 打印协议 '+d.printLanguage+' · 适配状态：'+d.support+'。'+(name1284?'':'未读到 1284 标识，按 USB ID 识别。');
  }else{
   det.textContent='已识别到 USB 设备：'+(name1284?name1284+'（'+usb.toUpperCase()+'）':usb.toUpperCase())+'，未收录该机型。';
  }
 }else{
  det.hidden=true;det.textContent='';
 }
 pick.hidden=!!driverMatch;
 const supportText=driverList.map(x=>x.brand+' '+x.model).join('、');
 let help='';
 if(driverMatch){
  help=needDownload(driverMatch)?
   '已自动识别为 '+driverMatch.brand+' '+driverMatch.model+'，将下载其官方驱动（约 117KB），校验通过后自动保存并启用；下载与使用需遵守厂商插件许可。':
   '已自动识别为 '+driverMatch.brand+' '+driverMatch.model+'，该型号自带打印固件，无需下载驱动文件；打印机就绪后可直接打印。';
 }else{
  if(connected){
   if(d.knownModel)help='当前机型（'+d.knownBrand+' '+d.knownModel+'）适配状态：'+d.support+'，当前固件暂不能驱动它。目前固件可直接支持的型号：'+(supportText||'暂无')+'。'+(chosen?'':'如需为已支持型号提前准备驱动，可在上方手动选择。');
   else help='当前连接的打印机未收录适配。目前固件可直接支持的型号：'+(supportText||'暂无')+'。'+(chosen?'':'可手动选择已支持的型号下载驱动。');
  }
  else if(!chosen)help='未检测到 USB 打印机，请选择你使用的打印机品牌和型号。';
  if(chosen){
   help+=needDownload(chosen)?
    '将下载 '+chosen.brand+' '+chosen.model+' 的官方驱动（约 117KB），校验通过后自动保存并启用；下载与使用需遵守厂商插件许可。':
    chosen.brand+' '+chosen.model+' 无需下载或上传驱动文件，连接打印机后可直接打印。';
  }
 }
 if(!net&&(!chosen||hasDl))help+='开发板尚未连上可上网的 Wi-Fi，请先完成上方配网；或连板子热点 '+apname+' 打开 192.168.4.1 手动导入本地驱动文件。';
 $('autoHelp').textContent=help;
 const btn=$('autoDriver');
 btn.textContent=chosen&&!hasDl?'该型号无需下载驱动文件':'下载官方驱动并启用';
 btn.hidden=!!(driverMatch&&!needDownload(driverMatch));
 btn.disabled=!chosen||!hasDl||!net||busy;
 $('licHint').hidden=!!chosen&&!hasDl;
 const previousConsent=consentModel?.key;
 consentModel=(chosen&&hasDl&&d.installed!==chosen.key)?chosen:null;
 if(previousConsent!==consentModel?.key)$('autoConsent').checked=false;
 const wrap=$('autoWrap');
 if(wrap){
  if(consentModel){
   wrap.hidden=false;
   $('autoConsentText').textContent='同意厂商插件许可，联网后自动获取 '+consentModel.brand+' '+consentModel.model+' 的官方驱动';
  }else{
   wrap.hidden=true;$('autoConsent').checked=false;
  }
 }
 return {chosen,hasDl};
}

function idCard(v){
 const d=v.diagnostics,el=$('idcard');
 const usb=(d.usb||'').toLowerCase();
 if(!usb){el.hidden=true;el.textContent='';el.className='';return}
 const make=(d.manufacturer||'').trim(),mdl=(d.model||'').trim();
 const name1284=make&&mdl?(mdl.toLowerCase().startsWith(make.toLowerCase())?mdl:make+' '+mdl):(make||mdl);
 const name=d.knownModel?d.knownBrand+' '+d.knownModel:(name1284||usb.toUpperCase());
 let text='已识别到打印机：'+name+'（'+usb.toUpperCase()+'）';
 if(d.printLanguage)text+='· 打印协议 '+d.printLanguage;
 if(d.knownModel)text+=' · 适配状态：'+d.support;
 else text+=' · 未收录该机型';
 const m=driverList.find(x=>x.key===d.driver)||null;
 text+=d.driverMatch?(m&&!needDownload(m)?' · 无需驱动文件，可直接打印':d.runtimeStored?' · 官方驱动已保存，可打印':d.fwver?' · 打印机已启动，断电后需要启动文件':' · 需下载官方驱动后使用'):' · 当前固件暂不支持打印';
 el.textContent=text;
 el.className=d.driverMatch?'yes':'wait';
 el.hidden=false;
}

function manualUI(v,ui){
 const manual=!!(v.ap&&ui.chosen&&ui.hasDl);
 $('plugin').hidden=$('import1020').hidden=!manual;
 $('import1020').disabled=!manual||busy;
}

function showDevice(v){
 lastState=v;
 const d=v.diagnostics;lastReport=d;
 $('stage').textContent=d.stage;
 $('device').textContent=d.knownModel?d.knownBrand+' '+d.knownModel:([d.manufacturer,d.model].filter(Boolean).join(' ')||'暂无型号');
 $('usb').textContent=d.usb||'尚未枚举';
 $('id1284').textContent=[d.manufacturer,d.model].filter(Boolean).join(' ')||'未读取';
 $('commands').textContent=d.commands||'未声明';
 $('proto').textContent=d.printLanguage||'未识别';
 $('support').textContent=d.support||'未收录';
 const ui=driverUI(v);
 idCard(v);
 const au=d.autoDriver||'';
 $('cancelDriver').hidden=!['pending','fetching'].includes(au);
 const ae=$('autoState');
 if(ae){
  if(au){
   const am=driverList.find(x=>x.key===d.autoKey);
   const an=am?am.brand+' '+am.model:(d.autoKey||'');
   const at={pending:'已同意厂商插件许可：联网后自动获取 '+an+' 的官方驱动（等待网络）',fetching:'正在后台从官方源获取 '+an+' 的官方驱动…',done:'已自动获取并启用 '+an+' 的官方驱动',error:'自动获取驱动失败：'+(d.autoMsg||'请稍后重试')}[au]||'';
   ae.hidden=!at;ae.textContent=at;ae.className=au==='error'?'badText':au==='done'?'okText':'hint';
  }else{ae.hidden=true;ae.textContent='';}
 }
 const m=driverList.find(x=>x.key===d.driver)||null;
 const noDl=!!(d.driverMatch&&m&&!needDownload(m));
 const stored=noDl?'该型号无需驱动文件':d.installed?('已存官方驱动 '+d.installed):'未存官方驱动';
 $('health').textContent='V'+d.version+' · '+d.reset+' · 已运行 '+d.uptime+' 秒\n内部可用最低 '+d.internalMinKB+' KB · 外部可用 '+d.psramKB+' KB\n'+
 (d.usb?(d.driverMatch?'驱动已匹配':'仅识别，当前固件暂不能驱动此型号'):'等待连接')+' · '+stored;
 $('runtime').hidden=noDl||!!(ui.chosen&&d.installed===ui.chosen.key);
 manualUI(v,ui);
 $('where').textContent=(v.ap?
  '首次使用请先准备打印机官方驱动：选择品牌和型号后点击上方按钮联网获取，或在下方选择对应型号的官方插件（.plugin）校验后保存到开发板。':
  '首次使用请先准备打印机官方驱动：选择品牌和型号后点击上方按钮自动获取，或连板子热点 '+apname+' 打开 192.168.4.1 手动导入。')+
  'HP LaserJet 1022 / 1022n / 1022nw 无需下载驱动。';
}

$('cancelDriver').onclick=async()=>{
 if(busy)return;
 $('autoConsent').checked=false;
 try{$('note').textContent=await api('driver_cancel',null,null,10000);await state()}
 catch(e){$('note').textContent='未能确认取消，请重新检查驱动状态。'}
};
$('driverPick').onchange=()=>{
 $('result').textContent='';
 if(lastState)manualUI(lastState,driverUI(lastState));
};

$('export').onclick=()=>{
 if(!lastReport)return;
 const text=JSON.stringify(lastReport,null,2);
 $('review').hidden=false;$('review').value=text;
 const a=document.createElement('a');
 a.href=URL.createObjectURL(new Blob([text],{type:'application/json'}));
 a.download='printbridge-diagnostics.json';a.click();setTimeout(()=>URL.revokeObjectURL(a.href),5000)
};

function openDownloadModal(chosen){
 if(dlTimer){clearTimeout(dlTimer);dlTimer=null}
 $('dlMask').hidden=false;
 $('dlBox').className='dlBox';
 $('dlSpin').hidden=false;
 $('dlIcon').hidden=true;
 $('dlIcon').className='dlIcon';
 $('dlIcon').textContent='';
 $('dlClose').hidden=true;
 $('dlNote').hidden=false;
 $('dlTitle').textContent='正在下载官方驱动';
 $('dlText').textContent='正在从官方源获取 '+chosen.brand+' '+chosen.model+' 的官方驱动，并校验文件完整性…';
}
function finishDownloadModal(ok,msg){
 $('dlSpin').hidden=true;
 $('dlIcon').hidden=false;
 $('dlIcon').className='dlIcon '+(ok?'ok':'bad');
 $('dlIcon').textContent=ok?'✓':'✕';
 $('dlBox').className='dlBox '+(ok?'ok':'bad');
 $('dlTitle').textContent=ok?'官方驱动已就绪':'下载未完成';
 $('dlText').textContent=msg;
 if(ok){
  $('dlNote').hidden=true;
  $('dlClose').hidden=true;
  if(dlTimer)clearTimeout(dlTimer);
  dlTimer=setTimeout(closeDownloadModal,1500);
 }else{
  $('dlClose').hidden=false;
  $('dlClose').focus();
 }
}
function closeDownloadModal(){
 if(dlTimer){clearTimeout(dlTimer);dlTimer=null}
 $('dlMask').hidden=true;
}
$('dlClose').onclick=closeDownloadModal;
$('dlMask').onclick=e=>{if(e.target===$('dlMask')&&!$('dlClose').hidden)closeDownloadModal()};
document.addEventListener('keydown',e=>{if(e.key==='Escape'){if(!$('dlMask').hidden&&!$('dlClose').hidden)closeDownloadModal()}});

$('import1020').onclick=async()=>{
 if(busy)return;
 const chosen=chosenDriver();
 if(!chosen||!needDownload(chosen)){$('result').textContent='请先选择需要准备驱动的打印机品牌和型号';return}
 busy=true;controls();$('import1020').disabled=true;
 try{
  const b=await extractDriver($('plugin').files[0],chosen);
  $('result').textContent=await api('runtime',b,{'X-Print-Model':chosen.key});
 }catch(e){$('result').textContent=e.message}
 finally{busy=false;await state()}
};

$('autoDriver').onclick=async()=>{
 if(busy)return;
 const chosen=chosenDriver();
 if(!chosen||!needDownload(chosen))return;
 openDownloadModal(chosen);
 busy=true;controls();$('autoDriver').disabled=true;
 let ok=false,msg='';
 try{
  const raw=await api('driver',chosen.key,null,15000);
  let res;try{res=JSON.parse(raw)}catch(e){res={ok:true,msg:raw}}
  ok=!!res.ok;msg=res.msg||raw;
  if(ok&&res.generation){
   ok=false;msg='后台还在处理，请稍后查看驱动状态。';
   const end=Date.now()+150000;
   while(Date.now()<end){
    await sleep(900);
    const d=(await pollState(5000)).diagnostics;
    if(d.autoGeneration!==res.generation||d.autoKey!==chosen.key){msg='此下载任务已取消或被替换。';break}
    if(d.autoDriver==='done'||d.autoDriver==='error'){
     ok=d.autoDriver==='done'&&d.installed===chosen.key;
     msg=d.autoMsg||(ok?'官方驱动已保存。':'未能保存驱动。');break
    }
   }
  }
 }catch(e){msg=e.message||'请求失败'}
 finishDownloadModal(ok,msg);
 busy=false;
 $('result').textContent=msg;
 try{await state()}catch(e){}
 setTimeout(()=>{if(!busy)state()},800);
};

async function pollState(ms){
 const ctl=new AbortController(),t=setTimeout(()=>ctl.abort(),ms);
 try{
  const r=await fetch('/state',{method:'POST',headers:{'X-Print-Key':key},signal:ctl.signal});
  if(r.status===403)signOut();
  if(!r.ok)throw Error('HTTP '+r.status);
  return JSON.parse(await r.text());
 }finally{clearTimeout(t)}
}
