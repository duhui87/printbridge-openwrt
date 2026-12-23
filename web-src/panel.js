let lastReport,lastState,driverList=[],driverMatch=null,dlTimer=null,consentModel=null;
let otaExpected='',otaPrevious='',otaSlot='',otaDeadline=0;
let otaTimer=null,otaActive=false,otaRebooting=false,otaTick=0,otaLast=0;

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
 $('slot').textContent='V'+d.version+' · '+d.partition+' · Wi-Fi 断线 '+d.wifiLosses+' 次 · DHCP 重试 '+d.dhcpRetries+' 次';
 const otaNet=v.phase==='online'&&v.ip!=='0.0.0.0';
 const updateBusy=busy||v.native_busy||[1,3].includes(v.state)||!!d.ota?.busy;
 $('otaCheck').disabled=!otaNet||updateBusy;
 $('otaHelp').textContent=otaNet?'从 GitHub Releases 获取最新签名固件，校验通过后自动重启。升级中请勿断电。':'请先在页面顶部连接可上网的家庭 Wi-Fi（板子热点本身不能联网）；离线时可在下方手动上传 .ota 文件。';
 $('upgrade').disabled=updateBusy;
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
document.addEventListener('keydown',e=>{if(e.key==='Escape'){if(!$('dlMask').hidden&&!$('dlClose').hidden)closeDownloadModal();if(!$('otaMask').hidden&&!$('otaClose').hidden)closeOtaModal()}});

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

$('upgrade').onclick=async()=>{
 const file=$('release').files[0],out=$('upgradeStatus');
 if(busy||polling||$('upgrade').disabled){out.textContent='正在读取状态、打印或升级，请稍后重试';return}
 if(!file||!file.name.toLowerCase().endsWith('.ota')||file.size<1152||file.size>0x3f0080){out.textContent='请选择签名 .ota 文件';return}
 if(!confirm('将校验并安装 '+file.name+'，成功后自动重启。继续吗？'))return;
 busy=true;controls();$('upgrade').disabled=true;out.textContent='正在写入备用分区，请保持供电…';
 try{out.textContent=await api('update',file,null,190000)}
 catch(e){out.textContent='连接已中断，请重新连接并检查版本，无法确认升级结果'}
 finally{busy=false;setTimeout(state,4000)}
};

if($('otaSrc')){
 try{$('otaSrc').value=localStorage.getItem('pbOtaSrc')||''}catch(e){}
 $('otaSrc').onchange=()=>{try{localStorage.setItem('pbOtaSrc',$('otaSrc').value.trim())}catch(e){}};
}
function openOtaModal(){
 if(otaTimer){clearTimeout(otaTimer);otaTimer=null}
 otaActive=true;otaRebooting=false;otaTick=0;otaLast=0;
 otaExpected='';otaPrevious=lastState?.diagnostics?.version||'';
 otaSlot=lastState?.diagnostics?.partition||'';otaDeadline=Date.now()+300000;
 $('otaMask').hidden=false;
 $('otaBox').className='dlBox';
 $('otaSpin').hidden=false;
 $('otaIcon').hidden=true;$('otaIcon').className='dlIcon';$('otaIcon').textContent='';
 $('otaBarWrap').hidden=true;$('otaBar').style.width='0%';
 $('otaNote').hidden=false;$('otaClose').hidden=true;
 $('otaTitle').textContent='正在检查更新';
 $('otaText').textContent='正在查询最新发布信息…';
}
function closeOtaModal(){
 if(otaTimer){clearTimeout(otaTimer);otaTimer=null}
 otaActive=false;
 $('otaMask').hidden=true;
 if(!busy)state();
}
function finishOtaModal(ok,title,text,autoClose){
 if(otaTimer){clearTimeout(otaTimer);otaTimer=null}
 otaActive=false;otaRebooting=false;
 $('otaSpin').hidden=true;
 $('otaIcon').hidden=false;
 $('otaIcon').className='dlIcon '+(ok?'ok':'bad');
 $('otaIcon').textContent=ok?'✓':'✕';
 $('otaBox').className='dlBox '+(ok?'ok':'bad');
 $('otaTitle').textContent=title;
 $('otaText').textContent=text;
 $('otaBarWrap').hidden=true;
 $('otaNote').hidden=!!ok;
 $('upgradeStatus').textContent=text;
 busy=false;controls();
 if(ok){
  $('otaClose').hidden=true;
  if(autoClose)otaTimer=setTimeout(closeOtaModal,autoClose);
 }else{
  $('otaClose').hidden=false;$('otaClose').focus();
 }
 setTimeout(()=>{if(!otaActive&&!busy)state()},300);
}
function otaProgressText(o){
 const total=Number(o.total||0),done=Number(o.done||0);
 if(total>0){
  const pct=Math.max(0,Math.min(100,Math.floor(done*100/total)));
  $('otaBarWrap').hidden=false;
  $('otaBar').style.width=pct+'%';
  const mb=n=>(n/1048576).toFixed(2);
  return '正在下载 V'+(o.version||o.tag||'新版本')+' 并写入备用分区：'+mb(done)+' / '+mb(total)+' MB（'+pct+'%）';
 }
 return o.msg||'正在下载并写入固件…';
}
function updateOtaModal(o){
 if(!otaActive||!o)return;
 const stage=o.stage;
 if(stage===1){
  $('otaTitle').textContent='正在检查更新';
  $('otaText').textContent=o.msg||'正在查询最新发布信息…';
 }else if(stage===2){
  $('otaTitle').textContent='正在下载并安装固件';
  $('otaText').textContent=otaProgressText(o);
 }else if(stage===3){
  $('otaTitle').textContent='正在校验固件';
  $('otaBarWrap').hidden=false;$('otaBar').style.width='100%';
  $('otaText').textContent=o.msg||'正在校验签名并完成写入…';
 }else if(stage===4){
  $('otaTitle').textContent='正在重启设备';
  $('otaBarWrap').hidden=false;$('otaBar').style.width='100%';
  $('otaText').textContent=o.msg||'校验通过，正在重启…';
 }else if(stage===5){
  finishOtaModal(false,'升级未完成',o.msg||'升级未完成，请稍后重试');
 }else if(stage===6){
  finishOtaModal(true,'已是最新版本',o.msg||'当前已是最新版本',2400);
 }
}
async function pollState(ms){
 const ctl=new AbortController(),t=setTimeout(()=>ctl.abort(),ms);
 try{
  const r=await fetch('/state',{method:'POST',headers:{'X-Print-Key':key},signal:ctl.signal});
  if(r.status===403)signOut();
  if(!r.ok)throw Error('HTTP '+r.status);
  return JSON.parse(await r.text());
 }finally{clearTimeout(t)}
}
async function pollOta(){
 if(!otaActive)return;
 if(Date.now()>=otaDeadline){
  finishOtaModal(false,'升级结果未知','等待设备确认超时，请重新连接并核对版本。');return;
 }
 let v;
 try{v=await pollState(4000)}catch(e){
  if(!otaActive)return;
  if(++otaTick>45){finishOtaModal(false,'升级结果未知','暂时无法连接设备，请重新连接并核对版本。');return}
  $('otaText').textContent='等待设备重新上线并确认运行版本…';
  otaTimer=setTimeout(pollOta,1500);return;
 }
 if(!otaActive)return;
 const d=v.diagnostics||{},o=d.ota;
 if(!o){finishOtaModal(false,'升级结果未知','设备未返回升级状态，请核对实际版本。');return}
 otaTick=0;
 if(o.version)otaExpected=o.version;
 if(o.stage===4)otaRebooting=true;
 if(!o.busy&&o.stage===0){
  if(!otaExpected){
   finishOtaModal(false,'升级结果未知','未获取目标版本。当前运行 V'+(d.version||'未知')+'，请核对版本。');return
  }
  if(d.version!==otaExpected||d.version===otaPrevious||(otaSlot&&d.partition===otaSlot)){
   finishOtaModal(false,'升级未生效','目标 V'+otaExpected+'，当前 V'+(d.version||'未知')+'。可能已回滚，请检查设备。');return
  }
  if(d.bootConfirmed===true){
   finishOtaModal(true,'升级完成','设备已通过启动自检，当前固件版本 V'+d.version+'。',1800);return
  }
  $('otaText').textContent='正在等待 V'+otaExpected+' 完成启动自检…';
 }else{
  otaLast=o.stage;
  updateOtaModal(o);
  if(o.stage===5||o.stage===6)return;
 }
 otaTimer=setTimeout(pollOta,otaRebooting?1200:800);
}
if($('otaCheck'))$('otaCheck').onclick=async()=>{
 const out=$('upgradeStatus');
 if(busy||polling){out.textContent='正在读取状态，请稍后重试';return}
 if(!lastState||lastState.phase!=='online'||lastState.ip==='0.0.0.0'){out.textContent='请先连接可上网的家庭 Wi-Fi（板子热点本身不能联网）；离线时可在下方手动上传 .ota。';return}
 const src=$('otaSrc').value.trim();
 try{localStorage.setItem('pbOtaSrc',src)}catch(e){}
 openOtaModal();
 busy=true;controls();$('otaCheck').disabled=true;
 try{
  const raw=await api('ota_online',src,null,15000);
  let res;try{res=JSON.parse(raw)}catch(e){res={ok:false,msg:raw}}
  if(!res.ok){finishOtaModal(false,'无法开始升级',res.msg||'请求失败');return}
  otaTimer=setTimeout(pollOta,700);
 }catch(e){finishOtaModal(false,'请求失败',e.message||'请检查连接后重试')}
};
if($('otaClose')){
 $('otaClose').onclick=closeOtaModal;
 $('otaMask').onclick=e=>{if(e.target===$('otaMask')&&!$('otaClose').hidden)closeOtaModal()};
}

// WeChat in-app browser guidance. This runs before the hash-stripping IIFE in
// the generated page, so initialHref keeps the #k= access code for copying.
(function(){
 const ua=(typeof navigator!=='undefined'&&navigator.userAgent)||'';
 if(!/MicroMessenger/i.test(ua))return;
 const box=$('wxGuide'),input=$('wxLink'),msg=$('wxCopyMsg');
 if(!box||!input||!msg)return;
 const ios=/iPhone|iPad|iPod/i.test(ua);
 $('wxGuideText').textContent=ios
  ?'检测到你在微信内打开本页。微信内置浏览器可能无法正常打印，请点右上角 ···，选择“在 Safari 中打开”（或“用其它应用打开”）。'
  :'检测到你在微信内打开本页。微信内置浏览器可能无法正常打印，请点右上角 ···，选择“用其它应用打开”（或“在浏览器打开”）。';
 const initialHref=location.href;
 function currentLink(){
  let link=initialHref;
  if(key&&!/[#?&]k=/.test(link))link=link.split('#')[0]+'#k='+encodeURIComponent(key);
  return link;
 }
 function refreshLink(){
  const link=currentLink();
  input.value=link;
  const warn=$('wxKeyWarn');
  if(warn)warn.hidden=!/[#?&]k=/.test(link);
  return link;
 }
 refreshLink();
 box.hidden=false;
 input.onclick=()=>{try{input.select()}catch(e){}};
 $('wxCopy').onclick=async()=>{
  const link=refreshLink();
  let copied=false;
  try{input.focus();input.select();if(input.setSelectionRange)input.setSelectionRange(0,link.length)}catch(e){}
  try{
   if(navigator.clipboard&&window.isSecureContext){await navigator.clipboard.writeText(link);copied=true}
  }catch(e){}
  if(!copied){try{copied=document.execCommand('copy')}catch(e){}}
  if(copied){
   msg.textContent='链接已复制，请粘贴到系统浏览器打开。';
   $('wxCopy').textContent='已复制';
   setTimeout(()=>{$('wxCopy').textContent='复制链接'},1800);
  }else{
   msg.textContent='自动复制失败，请长按上方链接全选复制，再到系统浏览器打开。';
  }
 };
 $('wxClose').onclick=()=>{box.hidden=true};
})();
