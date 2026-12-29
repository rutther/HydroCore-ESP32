#pragma once
namespace hc {
constexpr char page[]=R"HC7(<!doctype html><html lang="zh-CN"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><meta name="referrer" content="no-referrer">
<title>HydroCore · 7B</title>
<style>
:root{color-scheme:dark;font:16px system-ui,"Microsoft YaHei",sans-serif;background:#000;color:#eee}
body{max-width:850px;margin:0 auto;padding:22px}h1{max-width:55%;overflow-wrap:anywhere}#identity{overflow-wrap:anywhere}header{gap:12px;display:flex;align-items:center;justify-content:space-between;border-bottom:1px solid #333;padding-bottom:16px}
h1{font-size:22px;margin:0}h2{font-size:20px;margin:28px 0 14px}small,#status{color:#80ceff}
#points{display:grid;gap:12px;grid-template-columns:repeat(auto-fit,minmax(min(205px,100%),1fr))}
article{background:#1a1a1a;padding:16px;border-radius:14px}
strong{display:block;font-weight:500;font-size:24px;margin-top:8px}
form{display:flex;align-items:end;flex-wrap:wrap;gap:12px}label,p{color:#bbb;font-size:15px}
input,button{display:block;margin-top:6px;font:inherit;padding:10px 12px;border:1px solid #454545;border-radius:9px;background:#151515;min-height:46px;box-sizing:border-box}
button{background:#eee;color:#111;cursor:pointer;padding-inline:23px;font-weight:600}button:disabled{opacity:.45}
[hidden]{display:none!important}#clear{background:transparent;color:#80ceff;border:0;font-weight:400}
header.download{max-width:470px;margin:22px 0 10px;border:0;padding:0;min-height:46px}
header.download h2,header.download button{margin:0}header.download button{padding-inline:8px}
#receipt:not(:empty){border-left:3px solid #80ceff;padding-left:12px;line-height:1.6;color:#eee}
#receipt.bad,#receipt.partial{border-color:#ff8484}
#receipt span{display:block}
#files{margin-bottom:22px}
#export button{min-height:50px}
#export .dateBox{display:block;position:relative;margin-top:6px}
#export input{margin:0;width:100%;min-width:0}
@media(min-width:531px){
 #export{display:grid;grid-template-columns:repeat(3,minmax(0,1fr))}
 #export label{min-width:0}
 #export input{height:50px}
 #export button{padding-inline:5px}
 header.download{max-width:none}
}
@media(min-width:531px) and (max-width:610px){#export input{padding-inline:3px;font-size:14px}}
#files .zone{display:inline-block;color:#bbb;font-size:14px;font-weight:400}
#clear{flex:none;white-space:nowrap}
@media(max-width:365px){#fileTitle{font-size:18px}#files .zone{white-space:nowrap}}
#files #scope,#files #shift{font-size:14px;margin:10px 0;color:#ccc;line-height:1.5;text-wrap:pretty}
#files #shift{color:#80ceff}
#scope span{display:block}
@media(max-width:420px){
 body > header:has(#status.bad){align-items:flex-start;flex-direction:column;gap:6px}
 body > header #status.bad,body > header:has(#status.bad) h1{max-width:100%;text-align:left}
}
h2:has(+#points:empty){display:none}
#files #receipt:not(:empty):not(.bad)~#scope{display:none}
#files.isolated #clear{display:none}
#files.isolated .dateBox{opacity:.72}
#files.isolated input{cursor:default}
#files.isolated input::-webkit-calendar-picker-indicator{visibility:hidden}
#files #notice{white-space:pre-line;line-height:1.55}
#files #writeCounts:not(:empty){display:grid;grid-template-columns:repeat(auto-fit,minmax(115px,1fr));gap:10px;margin:14px 0;font-size:15px;color:#bbb}
#writeCounts h3{grid-column:1/-1;font-size:15px;margin:0;color:#eee}
#writeCounts b{display:block;font-size:18px;color:#fff;font-variant-numeric:tabular-nums}
#files #notice:empty,#files #error:empty{display:none}
.dateBox .any{display:none;pointer-events:none}
.dateBox.empty input:not(:focus){color:transparent}
.dateBox.empty input:not(:focus)+.any{display:block;position:absolute;inset:1px 32px 1px 10px;background:#151515;line-height:44px;color:#eee}
@media(max-width:365px){#export input{font-size:14px;padding-inline:3px}#export label{font-size:14px}}
#receipt:not(:empty)+#notice:not(.bad){display:none}
.bad,#error{color:#ff8484!important}
#status{text-align:right;max-width:55%;font-size:15px}
@media(max-width:530px){body{padding:16px}h1{font-size:19px}#points{grid-template-columns:1fr 1fr;gap:8px}
article{padding:12px 10px;min-width:0;overflow-wrap:anywhere}strong{font-size:18px}
form{display:grid;grid-template-columns:1fr 1fr;gap:8px}label,input{width:100%;min-width:0}
input{padding-inline:4px}button{grid-column:1/-1}}
article[role=button]{cursor:pointer}article[role=button]:focus-visible{outline:2px solid #76caff}
article .ago{display:block;margin-top:6px;font-size:13px;color:#bbb}strong span{white-space:nowrap;font-size:.73em;color:#ddd}
article .go{float:right;font-size:13px;color:#8ed4ff}article small{font-size:14px}
#gaps{color:#ff9393;font-size:14px;margin:6px 0 0}#gaps:empty{display:none}.undated{display:block;margin-top:8px;font-size:14px;color:#c8c8c8}
article svg{float:right;margin-top:3px;color:#84cdff}article small{color:#ccc}
dialog{background:#101010;color:#eee;width:min(760px,100% - 20px);border:1px solid #383838;border-radius:16px;padding:16px;box-sizing:border-box}
dialog::backdrop{background:#000b}dialog header{padding-bottom:12px}
dialog h2{font-size:18px;margin:0;min-width:0;overflow-wrap:anywhere}
dialog button{flex-shrink:0;white-space:nowrap}#close{min-width:60px}
@media(max-width:360px){dialog h2{font-size:16px}}dialog button,select{font:inherit;color:#ddd;background:#262626;padding:8px 12px;border:0;border-radius:8px;margin:0;min-height:44px}
dialog select{color:#7fcfff}#plot{width:100%;height:226px;touch-action:pan-y}
#timeEnds,#toolbar{display:flex;justify-content:space-between;gap:6px;align-items:center;margin:12px 0;font-size:14px;color:#bbb}
#timeEnds{font-variant-numeric:tabular-nums;font-size:13px;margin:4px 0 12px}
#inspect{display:flex;flex-direction:column;justify-content:center;min-height:46px;margin:0;color:#8ed4ff;overflow-wrap:anywhere;line-height:1.5}#inspect:empty{display:none}
#measure span{display:inline-block;white-space:nowrap;font-size:14px;color:#ccc;margin-left:6px;font-weight:400}
#inspect span{display:block}#inspect .stamp{font-size:13px;color:#ddd}
#inspect .reading{font-weight:600;font-size:17px;font-variant-numeric:tabular-nums}
#trendState{margin:10px 0 0}
#readings{display:flex;justify-content:space-between;align-items:center;gap:8px}
#readings span{font-size:14px;text-align:right;font-weight:400}
@media(max-width:360px){article .go{font-size:12px}article small{font-size:13px}article strong{font-size:17px}dialog{padding:10px}#toolbar{font-size:13px}#timeEnds{font-size:12px}article svg{width:15px}}
#field{border-block:1px solid #333;margin-top:18px}
summary{display:flex;align-items:center;gap:12px;cursor:pointer;min-height:54px;font-size:17px}
summary::-webkit-details-marker{display:none}
summary:after{content:"›";color:#83ceff;font-size:25px}
details[open]>summary:after{transform:rotate(90deg)}
#brief{font-size:14px;margin-left:auto;color:#89ceff}
#report,#planReport{padding-bottom:8px;max-width:580px}#planReport .why{display:block;font-size:14px;margin:0 0 12px 71px;color:#ff9696}#planReport h3,#report h3{font-size:14px;color:#bbb;margin:18px 0 6px;font-weight:400}
#planReport p,#report p{margin:4px 0;color:#ddd;font-size:14px;line-height:1.65}
:is(#report,#planReport) .entry{display:grid;grid-template-columns:65px 1fr auto;gap:6px;align-items:center;padding:10px 0;border-top:1px solid #252525;font-size:15px}
:is(#report,#planReport) .entry span:nth-child(2){color:#ccc;overflow-wrap:anywhere}:is(#report,#planReport) .entry span:last-child{text-align:right}
.poll{display:grid;grid-template-columns:86px 1fr;align-items:center;gap:4px 8px;padding:9px 0;border-top:1px solid #292929;font-size:15px;font-variant-numeric:tabular-nums}
.poll span:nth-child(n+2){text-align:right;overflow-wrap:anywhere}
.poll span:nth-child(n+3){grid-column:1/-1;color:#bbb;font-size:14px}
.poll span.bad:nth-child(n+3){color:#ff9292}
#planReport details{border-top:1px solid #333}
#planReport summary{display:grid;grid-template-columns:1fr auto 13px;gap:6px 9px;padding:9px 0;font-size:15px;min-height:44px}
#planReport summary:after{grid-area:1/3/3/4;text-align:center;line-height:1}
#planReport summary span:first-child{overflow-wrap:anywhere;color:#8ed4ff;font-weight:600}
#planReport summary span:nth-child(2){text-align:right}
#planReport summary span:nth-child(3){grid-column:1/3;color:#ccc;font-size:14px;overflow-wrap:anywhere}
#planReport summary .why{grid-column:1/-1;margin:0}
#planReport .recipe{padding:2px 12px 12px;background:#161616;border-radius:10px;margin-bottom:12px;font-variant-numeric:tabular-nums;overflow-wrap:anywhere}
#planReport .recipe h3{color:#8ed4ff;margin:12px 0 5px}
#planReport .recipe p{margin:0;line-height:1.6}
#planReport .recipe .reading{color:#aaa;margin-bottom:7px}
#planReport .recipe .pair{display:flex;flex-wrap:wrap;gap:0 16px;justify-content:space-between}
#report .lock{display:flex;align-items:center;gap:8px;color:#ff9292;background:#271818;border-radius:8px;padding:9px 12px}
#report .lock:before{content:"";border:2px solid currentColor;width:8px;height:8px;border-radius:50%}
#recordOpen{display:flex;align-items:center;gap:9px;padding:8px 14px;color:#86ceff;background:#161616;border-color:#3e3e3e;font-weight:500;margin:0 0 18px}
#planLine{display:flex;align-items:center;justify-content:space-between;max-width:580px;margin:10px 0 2px;font-size:15px;color:#ccc}
#recordOpen{margin:0;font-size:15px}
#records{max-width:545px;overflow:hidden;height:min(606px,90dvh)}
#recordRows{flex:1}
#records[open]{display:flex;flex-direction:column;max-height:90dvh}
#recordTabs{display:flex;gap:6px;margin:12px 0}
#recordTabs button{font-size:15px;padding-inline:10px;background:transparent}
#recordTabs [aria-pressed=true]{background:#eee;color:#111}
#recordTabs #recordReload{margin-left:auto;color:#86ceff}
#recordStatus{font-size:14px;margin:0 0 10px}
#recordRows{overflow-y:auto;overscroll-behavior:contain;min-height:0;font-variant-numeric:tabular-nums}
#recordRows section{padding:13px 0;border-top:1px solid #363636}
#recordRows summary{font-size:15px;color:#8ed4ff}
#recordRows details p:nth-of-type(3n+1){color:#f5f5f5;font-weight:600;margin-top:11px}
#recordRows details p:nth-of-type(3n){color:#aaa;margin:0}
#recordRows time{font-size:14px;color:#bbb}
#recordRows h3{display:flex;justify-content:space-between;gap:10px;font-size:16px;margin:5px 0;font-weight:500}
#recordRows h3 span{color:#8ed4ff;text-align:right}
#recordRows p{font-size:14px;color:#ccc;margin:6px 0 0;line-height:1.55;overflow-wrap:anywhere}
</style>
<header><h1>HydroCore 7B</h1><span id="status">正在连接</span></header>
<p id="identity" hidden></p>
<details id="field" hidden><summary>现场状态<span id="brief"></span></summary><div id="report"></div><div id="planLine">计划模拟<button id="recordOpen"><svg width="20" height="20" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M3 4v6h6M3 10a9 9 0 1 1 1.4 7M12 7v5l4 2"/></svg>判断记录</button></div><div id="planReport"></div></details>
<dialog id="records" aria-labelledby="recordTitle"><header><h2 id="recordTitle">模拟判断记录</h2><button id="recordClose">关闭</button></header>
<div id="recordTabs"><button id="recNow">本次开机</button><button id="recPast">往次开机</button><button id="recordReload">刷新</button></div>
<p id="recordStatus" role="status"></p><div id="recordRows" tabindex="0"></div></dialog>
<h2 id="readings">实时读数<span role="status" class="bad" id="chartNotice" hidden></span></h2><div id="points"></div>
<section id="files" aria-labelledby="fileTitle">
<header class="download"><h2 id="fileTitle">数据下载 · CSV <span class="zone">UTC</span></h2><button type="button" id="clear" hidden>清空日期</button></header>
<form id="export"><label>起始日期<span class="dateBox"><input type="date" name="from" min="2000-01-01" max="2099-12-31"><span class="any" aria-hidden="true">不限</span></span></label>
<label>结束日期<span class="dateBox"><input type="date" name="to" min="2000-01-01" max="2099-12-31"><span class="any" aria-hidden="true">不限</span></span></label>
<button disabled>下载已存数据</button></form><p id="receipt" role="status"></p><p id="scope" aria-live="polite"></p><p id="notice"></p><div id="writeCounts"></div><p id="error" role="alert"></p>
<p id="shift" role="status" hidden></p>
</section>
<dialog id="history" aria-labelledby="measure"><header><h2 id="measure"></h2><button id="close">关闭</button></header>
<div id="toolbar"><select id="span" aria-label="历史范围">
<option value="1">近 1 小时</option><option value="3">近 3 小时</option><option value="6">近 6 小时</option>
<option value="12">近 12 小时</option><option value="24">近 24 小时</option><option value="168">近 7 天</option>
<option value="720">近 30 天</option><option value="2160">近 90 天</option><option value="4320">近 180 天</option>
<option value="8760">近 1 年</option><option value="26280">近 3 年</option></select>
<span id="grain"></span><button id="reload">刷新</button></div>
<canvas id="plot" role="img" aria-label="历史均值曲线" tabindex="0" hidden></canvas><div id="timeEnds"></div>
<p id="inspect" aria-live="polite"></p><p id="trendState" role="status"></p><p id="gaps"></p></dialog>
<script>
const $=id=>document.getElementById(id),form=$('export'),btn=form.querySelector('button')
const fragment=new URLSearchParams(location.hash.slice(1)),key=fragment.get('key')
history.replaceState(null,'',location.pathname)
window.addEventListener('hashchange',()=>{if(location.hash)location.reload()})
if(fragment.get('view')==='csv')$('identity').after($('files'))
let offset=0,zone='UTC',pinned=false,siteOffset=null,rangeOffset=null
let fileSource=null,wasSent=false,revocations=0
function zoneName(n){
 const m=Math.abs(n),pad=x=>String(x).padStart(2,'0')
 return n?'UTC'+(n<0?'-':'+')+pad(Math.floor(m/60))+':'+pad(m%60):'UTC'
}
function selectOffset(n){
 if(!Number.isInteger(n)||n< -720||n>840||n%15)return
 offset=n
 zone=zoneName(n)
 return true
}
if(fragment.getAll('offset').length===1&&/^-?\d+$/.test(fragment.get('offset')))pinned=!!selectOffset(Number(fragment.get('offset')))
let invalidLink=fragment.has('offset')&&!pinned
if(!fragment.get('from')&&!fragment.get('to')){pinned=false;selectOffset(0)}
for(const name of ['from','to']){
 const field=form.elements[name],raw=fragment.get(name)||''
 field.value=raw
 if(field.value!==raw||!field.validity.valid||fragment.getAll(name).length>1)invalidLink=true
}
function syncDates(){
 const dated=!!(form.elements.from.value||form.elements.to.value)
 if(!dated && !invalidLink){
  pinned=false;rangeOffset=null
  selectOffset(siteOffset??0)
 }else if(dated&&!invalidLink&&rangeOffset===null&&(pinned||siteOffset!==null)){
  rangeOffset=offset
 }
 const selected=rangeOffset??offset,changed=dated&&siteOffset!==null&&siteOffset!==selected
 document.querySelector('#files .zone').textContent=zoneName(selected)
 $('shift').hidden=!changed
 $('shift').textContent=changed?'现场已是 '+zoneName(siteOffset)+'，仍按 '+zoneName(selected)+' 下载。':''
}
function range(reset=true){
 if(reset){$('receipt').textContent='';wasSent=false}
 syncDates()
 for(const field of [form.elements.from,form.elements.to])field.parentElement.classList.toggle('empty',!field.value&&!field.validity.badInput)
 if(invalidLink){
  $('scope').textContent=''
  $('error').textContent='日期或时区无效，请重新扫码或清空日期'
  $('clear').hidden=false;btn.disabled=true;btn.textContent='日期无效';return
 }
 const a=form.elements.from.value,b=form.elements.to.value,all=!a&&!b
 btn.textContent=all?'下载已存数据':a&&a===b?'下载当天数据':'下载所选时段'
 $('clear').hidden=all
 $('scope').textContent=''
 if(!a||!b||a<=b){
  detail($('scope'),'全部入库测点与报警 · 文件时间 UTC')
  detail($('scope'),all?'含未校时记录':(a&&b?'含起止当天':b?'含结束当天':'含开始当天')+' · 按采样时段结束时间筛选')
  if(!all)detail($('scope'),'不含未校时记录')
 }
 $('error').textContent=''
}
$('clear').onclick=()=>{form.reset();const reload=invalidLink;invalidLink=false;range();if(reload)update()}
for(const field of [form.elements.from,form.elements.to]){
 field.addEventListener('click',e=>{
  if(e.isTrusted && field.showPicker && !field.disabled)try{field.showPicker()}catch{}
 })
}
range();form.oninput=range
const request=async (uri,signal=AbortSignal.timeout(8000),retryBusy=false)=>{
 if(!key)throw Error('请扫描设备上的访问码')
 const headers={Authorization:'Bearer '+key}
 if(uri.startsWith('/api/v1/trend?'))headers['X-HC-Interactive']='1'
 const res=await fetch(uri,{headers,cache:'no-store',signal})
 if(res.status===503&&retryBusy&&!signal.aborted){
  await new Promise(resolve=>setTimeout(resolve,200))
  return request(uri,signal)
 }
 if(!res.ok)throw Object.assign(Error(res.status===403?'访问码已失效，请重新扫码':res.status===503?'设备正忙，请稍后刷新':'读取失败，请检查设备和日期'),{status:res.status})
 return res
}
const sheet=$('history'),plot=$('plot'),period=$('span')
let current=null,payload=null,ticket=0,picked=-1,nextPoll=0,activeHistory=null
const num=v=>Number(v.toPrecision(6))
const when=(ms,shift=offset)=>new Date(ms+shift*60000).toISOString().slice(0,19).replace('T',' ')
const distance=step=>step>=86400000?'1 天':step>=3600000?step/3600000+' 小时':step>=60000?step/60000+' 分钟':step/1000+' 秒'
function draw(){
 if(!payload||!sheet.open||plot.hidden)return
 const t=payload,v=t.values,good=v.filter(Number.isFinite)
 const w=plot.clientWidth,h=plot.clientHeight,r=Math.min(3,devicePixelRatio||1)
 plot.width=Math.round(w*r);plot.height=Math.round(h*r)
 const c=plot.getContext('2d');c.scale(r,r)
 const high=Math.max(...good),low=Math.min(...good)
 const x=i=>6+(w-12)*(i+.5)/v.length,y=a=>high===low?h/2:28+(h-56)*(high-a)/(high-low)
 c.fillStyle='#bbb';c.font='13px system-ui'
 if(high!==low){c.fillText(num(high),5,16);c.fillText(num(low),5,h-5)}
 else c.fillText(num(high),5,h/2-10)
 c.fillStyle='#242424'
 for(let i=0;i<v.length;i++)if(v[i]===null){
  const first=i
  while(v[i+1]===null)i++
  c.fillRect(x(first-.5),28,(i+1-first)*(w-12)/v.length,h-56)
 }
 c.strokeStyle='#343434'
 for(let i=0;i<5;i++){const py=28+i*(h-56)/4;c.beginPath();c.moveTo(6,py);c.lineTo(w-6,py);c.stroke()}
 c.lineWidth=2;c.strokeStyle=c.fillStyle='#78ccff';c.beginPath()
 for(let i=0;i<v.length;i++)if(Number.isFinite(v[i])){
  if(!Number.isFinite(v[i-1]))c.moveTo(x(i),y(v[i]));else c.lineTo(x(i),y(v[i]))
  if(!Number.isFinite(v[i-1])&&!Number.isFinite(v[i+1]))c.fillRect(x(i)-1.5,y(v[i])-1.5,3,3)
 }
 c.stroke()
 if(picked>=0){
  c.fillStyle='#ddd';c.fillRect(x(picked)-1,23,2,h-46)
  if(v[picked]!==null){
   c.beginPath();c.arc(x(picked),y(v[picked]),4.5,0,2*Math.PI)
   c.fillStyle='#fff';c.strokeStyle='#000';c.fill();c.stroke()
  }
  const a=t.from+picked*t.step,b=Math.min(a+t.step,t.until)-1
  const label=when(a,t.offset).slice(t.step>=86400000?0:5,t.step>=86400000?16:19)
  const end=when(b,t.offset),sameDay=when(a,t.offset).slice(0,10)===end.slice(0,10)
  const box=$('inspect')
  box.replaceChildren()
  detail(box,label+(t.step>=86400000?' 至 '+end.slice(0,16):' – '+end.slice(sameDay?11:5))+' '+t.zone,'stamp')
  detail(box,v[picked]===null?'无有效值':'均值　'+num(v[picked])+(current.unit?' '+current.unit:''),'reading')
 }
}
let verifying=null,liveRound=0,liveDue=false
function matchesCard(data,p){
 const u32=n=>Number.isInteger(n)&&n>=0&&n<=4294967295
 return data?.ready===true&&['epoch','revision','session'].every(k=>u32(data[k])&&data[k]===p[k])
}
function invalidateLive(){
 ++liveRound
 if(updating){const old=updating;updating=null;old.abort()}
}
let lastChange='',displayed=null
function storageIssue(data){
 return data?.recording==='isolated'?'SD 卡已隔离，请联系维护人员':'SD 卡不可用'
}
function readIssue(data){
 if(data?.recording==='isolated')return ''
 return data?.reader===1?'历史读取中断，正在自动恢复':data?.reader===2?'历史读取暂停，请联系维护人员':''
}
function updateNotice(data){
 if(!lastChange)return
 const msg=$('chartNotice')
 const available=data.ready===true&&data.storage&&(data.clock||data.estimated)
 const canOpen=available&&data.points.some(p=>p.metric)
 msg.textContent=!data.storage?storageIssue(data):!(data.clock||data.estimated)?'设备未校时':
    !available?(readIssue(data)||'历史数据不可用'):!canOpen?'暂无历史测点':lastChange+'，重选测点'
 if(!canOpen)lastChange='历史访问已恢复'
 msg.hidden=false
}
function changedChart(reason,poll=null){
 if(!poll||poll!==updating)invalidateLive()
 displayed=null
 lastChange=reason
 $('chartNotice').textContent=reason
 $('chartNotice').hidden=false
 $('points').replaceChildren()
 blankHistory()
 sheet.close()
}
function clearLive(error){
 if(error.status===403){
  ++revocations
  if(wasSent)markPrevious('共享已关闭，请重新扫码',true)
 }
 invalidateLive()
 displayed=null;lastChange=''
 inspection(null)
 blankHistory()
 sheet.close()
 $('chartNotice').hidden=true
 $('points').replaceChildren()
 $('identity').textContent='';$('identity').hidden=true
 document.querySelector('h1').textContent='HydroCore 7B'
 $('status').textContent=error.name==='TimeoutError'||error.name==='TypeError'?'设备无响应':error.message
 $('status').className='bad';btn.disabled=true
 $('notice').textContent='';$('writeCounts').replaceChildren()
}
function pinHistory(){
 if(activeHistory&&!activeHistory.signal.aborted){++ticket;activeHistory.abort()}
}
const pointAt=e=>{if(!payload||plot.hidden)return
 pinHistory()
 const box=plot.getBoundingClientRect(),n=payload.values.length
 picked=Math.max(0,Math.min(n-1,Math.floor((e.clientX-box.left-6)*n/(box.width-12))))
 draw()
}
plot.onpointerdown=pointAt;plot.onpointermove=e=>{if(e.buttons)pointAt(e)}
plot.onkeydown=e=>{if(!payload||!['ArrowLeft','ArrowRight'].includes(e.key))return
 pinHistory()
 e.preventDefault();picked=Math.max(0,Math.min(payload.values.length-1,picked+(e.key==='ArrowLeft'?-1:1)));draw()}
window.addEventListener('resize',draw)
function blankHistory(){
 activeHistory?.abort()
 ticket++;payload=null;plot.hidden=true;picked=-1;nextPoll=0
 $('timeEnds').replaceChildren();$('gaps').textContent=$('inspect').textContent=$('grain').textContent=$('trendState').textContent=''
}
async function historyPayload(res,progress){
 if(!res.body?.getReader)return res.json()
 const stream=res.body.getReader(),decoder=new TextDecoder()
 let json=''
 try{
  for(;;){
   const {value,done}=await stream.read()
   if(done)break
   if(value.length)progress()
   json+=decoder.decode(value,{stream:true})
  }
  return JSON.parse(json+decoder.decode())
 }finally{stream.releaseLock()}
}
async function historyData(refresh=false){
 if(!current||!sheet.open)return
 if(!refresh)blankHistory()
 const id=++ticket,read=new AbortController()
 activeHistory=read
 let timeout,timedOut=false
 const progress=(limit=60000)=>{
  clearTimeout(timeout)
  timeout=setTimeout(()=>{timedOut=true;read.abort()},limit)
 }
 progress()
 if(!refresh)$('trendState').textContent='正在读取…'
 $('trendState').className=''
 $('reload').disabled=period.disabled=true
 try{
  const query=new URLSearchParams({address:current.address,metric:current.metric,hours:period.value,protocol:current.protocol})
  const t=await historyPayload(await request('/api/v1/trend?'+query,read.signal,true),progress)
  if(id!==ticket||!sheet.open)return
  if(read.signal.aborted)throw read.signal.reason
  if(t.epoch!==current.epoch){changedChart('存储已变化');return}
  if(t.address!==current.address||t.metric!==current.metric||t.protocol!==current.protocol||t.unit!==current.unit||!Array.isArray(t.values)||!t.values.length)throw Error('测点已变更')
  // A response already in flight could predate the entire scan.
  verifying=read
  if(updating)liveDue=true
  invalidateLive()
  progress(8000)
  const state=await (await request('/api/v1/chart-state',read.signal)).json()
  if(id!==ticket||!sheet.open)return
  if(read.signal.aborted)throw read.signal.reason
  if(!state||typeof state.ready!=='boolean')throw Error('无法核实测点，请刷新')
  if(!matchesCard(state,current)){
   changedChart(!state.ready?'历史数据不可用':state.session!==current.session?'访问已变化':
     state.epoch!==current.epoch?'存储已变化':'测点或记录已变化')
   return
  }
  t.zone=zone;t.offset=offset;payload=t;nextPoll=Date.now()+Math.max(t.step,15000)
  $('grain').textContent=distance(t.step)+'均值'
  picked=-1
  const has=t.values.some(Number.isFinite)
  $('trendState').textContent=has?'有效样本 '+t.samples:'无有效值'
  if(t.errors||t.corrupt||t.estimated||t.undated){
   const warning=document.createElement('span')
   warning.className='bad'
   warning.textContent=t.errors?' · 采集错误 '+t.errors:''
   if(t.corrupt)detail(warning,'全库 '+t.corrupt+' 条记录无法读取，无法确认时段是否齐全','undated bad')
   if(t.undated)detail(warning,'全库 '+t.undated+' 条记录未校时，未计入时段','undated')
   if(t.estimated) {
    const basis=document.createElement('span')
    basis.textContent='含推算时间'
    basis.style.display='block'
    warning.append(basis)
   }
   $('trendState').append(warning)
  }
  let missing=[]
  for(let i=0;i<t.values.length;i++)if(t.values[i]===null){
   const start=i
   while(t.values[i+1]===null)i++
   const a=t.from+start*t.step,b=Math.min(t.until,t.from+(i+1)*t.step)-1
   const format=ms=>when(ms).slice(t.step>=86400000?0:t.step>=3600000?5:11,t.step>=86400000?16:19)
   missing.push(format(a)+' – '+format(b))
  }
  $('gaps').textContent=has&&missing.length?'无有效值 · '+missing[0]+' '+zone+(missing.length>1?' 等 '+missing.length+' 段':''):''
  const ends=[t.from,t.until-1].map(ms=>{const s=document.createElement('span');s.textContent=when(ms).slice(+period.value>=168?0:5,+period.value>=168?10:16);return s})
  $('timeEnds').replaceChildren(ends[0],zone,ends[1])
  plot.hidden=!has
  $('inspect').textContent=has?'均值范围　'+num(Math.min(...t.values.filter(Number.isFinite)))+' – '+num(Math.max(...t.values.filter(Number.isFinite))):''
  draw()
 }catch(e){if(id===ticket){
  blankHistory()
  if(e.status===403){clearLive(e);return}
  $('trendState').textContent=timedOut?'读取超时，请刷新':e.name==='TypeError'||e.name==='SyntaxError'?'读取中断，请刷新':e.message
  $('trendState').className='bad'
 }}
 finally{
  clearTimeout(timeout)
  if(activeHistory===read){activeHistory=null;$('reload').disabled=period.disabled=false}
  if(verifying===read){
   verifying=null
   if(liveDue){liveDue=false;update()}
  }
 }
}
function inspectPoint(p){
 lastChange=''
 $('chartNotice').hidden=true
 current=p;period.value='1';$('measure').textContent=p.title+' · 地址 '+p.address
 if(p.unit)detail($('measure'),p.unit)
 sheet.showModal();historyData()
}
$('close').onclick=()=>sheet.close()
sheet.onclose=()=>{if(sheet.open)return;blankHistory();current=null;$('measure').textContent='';update()}
$('reload').onclick=()=>historyData();period.onchange=()=>historyData()
const records=$('records'),recordRows=$('recordRows'),recordStatus=$('recordStatus')
let recordTicket=0,prior=false
function resetRecords(){
 ++recordTicket
 recordRows.replaceChildren()
 recordStatus.textContent=''
 records.close()
}
const planNumber=(p,n)=>p.aggregation==='decimal_mean'?n:threshold(n)
function meanText(p,v,...conditions){
 for(const c of conditions)for(const key of ['trip','recover']){
  const side=c[key+'_side']
  if(v===c[key]&&(side===1||side===-1))return (side===1?'略高于 ':'略低于 ')+planNumber(p,c[key])
 }
 return planNumber(p,v)
}
const reduced=p=>p.count+' 次'+({decimal_mean:'均值（十进制）',mean:'均值（旧算法）',min:'最低值',max:'最高值'}[p.aggregation]||'取值')
function showDecision(v){
 const section=document.createElement('section')
 function node(tag,text,parent=section){
  const el=document.createElement(tag);el.textContent=text;parent.append(el);return el
 }
 const batch=v.boot?'开机批次 '+v.boot+' · ':''
 const elapsed=Math.floor(v.uptime_ms/1000)
 const duration=(elapsed>=3600?Math.floor(elapsed/3600)+' 时 ':'')+(elapsed>=60?Math.floor(elapsed/60)%60+' 分 ':'')+elapsed%60+' 秒'
 node('time',batch+(v.utc_ms?when(v.utc_ms)+' '+zone:'开机后 '+duration+' · 记录时未校时，日期未知'))
 const caption=node('h3','计划 '+String(v.plan).padStart(2,'0'))
 const names={disabled:'停用',waiting:'等待读数恢复',ready:'待触发',running:'模拟触发',complete:'模拟完成',interlock:'联锁阻止',invalid:'读数无效',occupied:'通道冲突',cooldown:'冷却中',clock:'等待校时',stopped:'停止',configuration:'配置异常',calendar_fault:'定时记录故障',time_skipped:'定时已跳过',expired:'单次已到期',hourly_limit:'已达最近 60 分钟上限',outside_hours:'时段外',window_short:'剩余时段不足',condition_conflict:'条件冲突',collecting:'收集读数'}
 const paused={config_review:'保存待核对',pins:'引脚异常',command:'动作核验异常',gap:'监督超时或时序异常',unreadable:'停止状态未知',manual:'手动停止'}
 const group=v.state==='interlock'&&(v.channels&(v.channels-1))
 const reason=group?'整组联锁阻止':v.changed?'配置变更中断':v.state==='stopped'?paused[v.pause]||'已停止':names[v.state]||'未知'
 const result=node('span',reason,caption)
 if(v.changed||['interlock','invalid','occupied','clock','stopped','configuration','calendar_fault','time_skipped','condition_conflict'].includes(v.state))result.className='bad'
 const terminal=['K1','K2','K3','K4','PWM1','PWM2']
 const ports=terminal.filter((n,i)=>v.channels&(1<<i))
 const load={pump:' 泵',valve:' 阀门',motor:' 电机',lamp:' 灯',other:' 其他'}[v.load]||''
 node('p','当时目标　'+ports.join('、')+load)
 const keys=['DI1','DI2','常闭接线','配置不全']
 if(v.blocked){
  const hits=[]
  keys.forEach((why,j)=>{
   if(!(v.blocked&(1<<j)))return
   const affected=terminal.filter((_,i)=>v.by_port?.[i]===(1<<j))
   const target=affected.length?affected.join('、'):ports.length===1?ports[0]:'端子未记录'
   const label=(v.verify&(1<<j))?'DI'+(j+1)+' 待复核':why+(j<2?({open:' 断开',closed:' 闭合',unknown:' 未稳定'}[v.di[j]]):'')
   hits.push(target==='端子未记录'?label+' · 受阻端子未记录':label+' 阻止 '+target)
  })
  node('p',hits.join('，')).className='bad'
 }
 const levels={open:'断开',closed:'闭合',unknown:'未稳定'}
 node('p','当时接点　'+v.di.map((s,i)=>'DI'+(i+1)+' '+levels[s]).join('　　 '))
 if(v.trigger){
  const p=v.trigger,body=node('details','')
  node('summary','触发读数 · '+(p.mode==='all'?'全部满足':'任一满足')+(p.sustain_s?' · 持续 '+p.sustain_s+' 秒':' · 无需持续等待'),body)
  body.addEventListener('toggle',()=>{
   if(body.open)recordRows.scrollTop+=section.getBoundingClientRect().top-recordRows.getBoundingClientRect().top
  })
  for(const a of p.readings){
   const op=ruleOp(a)
   const side=a.trip_side??Math.sign(a.value-a.trip)
   const hit=op==='<'?side<0:op==='>'?side>0:op==='≤'?side<=0:side>=0
   const why=a.qualified?(p.sustain_s?'满足至少 '+p.sustain_s+' 秒':'满足触发条件'):hit?'持续不足 '+p.sustain_s+' 秒':'未满足阈值'
   node('p',a.name+' · 地址 '+a.address+'　'+why,body)
   if(p.count>1){
    node('p',reduced(p)+' '+meanText(p,a.value,a)+' '+a.unit,body)
    node('p','末次读数 '+planNumber(p,a.last)+' '+a.unit,body)
   }
   if(p.count>1)node('p','触发 '+op+' '+planNumber(p,a.trip)+' '+a.unit,body)
   else node('p','当时 '+threshold(a.value)+' '+a.unit+'　触发 '+op+' '+planNumber(p,a.trip)+' '+a.unit,body)
   if(p.count>1&&a.samples?.length)node('p','从早到晚　'+a.samples.map(x=>planNumber(p,x)).join(' / '),body)
   node('p',(p.count>1?'末次采样距判断 ':'采样距判断 ')+a.age_ms+' ms',body)
  }
 }
 recordRows.append(section)
}
async function getRecords(past){
 prior=past
 const ticket=++recordTicket,scope=past?'past':'current'
 $('recNow').setAttribute('aria-pressed',!past);$('recPast').setAttribute('aria-pressed',past)
 recordRows.replaceChildren();recordRows.scrollTop=0
 recordStatus.textContent='正在读取';recordStatus.className=''
 try{
  const data=await (await request('/api/v1/decisions?scope='+scope)).json()
  if(ticket!==recordTicket||!records.open)return
  if(data.scope!==scope||!data.simulated||!Array.isArray(data.events)||data.events.length>30)throw Error('记录异常')
  const issue={loading:'正在读取存储卡',offline:'SD 卡不可用',failed:'记录存取异常'}[data.storage]
  const notice=[issue,data.unresolved?'缺少匹配协议 '+data.unresolved+' 条':'',data.damaged?'跳过损坏 '+data.damaged+' 条':'',data.lost?'未确认写入 '+data.lost+' 条':''].filter(Boolean)
  recordStatus.className=notice.length?'bad':''
  recordStatus.textContent=[data.events.length?'已读取 '+data.events.length+' 条':notice.length?'':'暂无判断记录',...notice].filter(Boolean).join(' · ')
  data.events.forEach(showDecision)
 }catch(e){
  if(ticket!==recordTicket||!records.open)return
  recordRows.replaceChildren();recordStatus.className='bad'
  recordStatus.textContent=e.name==='TypeError'||e.name==='TimeoutError'?'设备无响应':e.message
 }
}
$('recordOpen').onclick=()=>{records.showModal();getRecords(false)}
$('recordClose').onclick=resetRecords
records.oncancel=resetRecords
$('recNow').onclick=()=>getRecords(false)
$('recPast').onclick=()=>getRecords(true)
$('recordReload').onclick=()=>getRecords(prior)
function onsite(plan,minutes){
 const raw=plan.utc_minute+minutes,shift=Math.floor(raw/1440),time=raw-shift*1440
 const days=Array.from('一二三四五六日').filter((v,i)=>plan.utc_weekdays&(1<<((i-shift+7)%7)))
 const pad=v=>String(v).padStart(2,'0'),m=Math.abs(minutes)
 const at=pad(Math.floor(time/60))+':'+pad(time%60)
 const suffix=minutes?(minutes<0?'-':'+')+pad(Math.floor(m/60))+':'+pad(m%60):''
 if(plan.once_utc_day) return '仅一次 '+new Date((plan.once_utc_day+shift)*86400000).toISOString().slice(0,10)+' '+at+' · UTC'+suffix
 return (days.length?'周'+days.join('、'):'每天')+' '+at+' · UTC'+suffix
}
const duration=n=>[Math.floor(n/3600),Math.floor(n/60)%60,n%60].map(v=>String(v).padStart(2,'0')).join(':')
function ruleOp(c){
 const op=c.operator
 return op==='>'||op==='<'?op:op==='>='?'≥':op==='<='?'≤':c.below?'≤':'≥'
}
function threshold(n){
 for(let i=1;i<=9;i++){
  const v=Number(n.toPrecision(i))
  if(Math.fround(v)===Math.fround(n))return v
 }
 return n
}
function inspection(x,points=[],minutes=0){
 const pane=$('field'),brief=$('brief')
 let box=$('report')
 const list=$('planReport')
 if(!x)list.replaceChildren()
 box.replaceChildren();brief.textContent='';pane.hidden=!x
 if(!x){resetRecords();pane.open=false;return}
 const add=(type,text,parent=box,cls='')=>{const n=document.createElement(type);n.textContent=text;n.className=cls;parent.append(n);return n}
 const row=(a,b,c,issue)=>{const line=add('div','',box,'entry');add('span',a,line);add('span',b,line);add('span',c,line,issue?'bad':'')}
 const channel=n=>n<5?'K'+n:'PWM'+(n-4)
 const levels={closed:'闭合',open:'断开',unknown:'未稳定'}
 const loads={pump:'泵',motor:'电机',valve:'阀门',lamp:'灯',other:'其他'}
 const guards={di1_closed:'DI1 闭合',di2_closed:'DI2 闭合',di1_open:'DI1 断开',di2_open:'DI2 断开'}
 const checks={verify:'待复核',nc:'常闭锁定',blocked:'联锁阻止',pass:'联锁放行',unknown:'未稳定',bypassed:'无联锁',not_set:'未配置'}
 const states={disabled:'已停用',waiting:'等待读数恢复',ready:'待触发',running:'模拟中',complete:'模拟完成',interlock:'联锁阻止',invalid:'读数无效',occupied:'通道冲突',cooldown:'冷却中',clock:'等待校时',stopped:'已停止',configuration:'配置异常',calendar_fault:'定时记录故障',time_skipped:'定时已跳过',expired:'单次已到期',hourly_limit:'已达最近 60 分钟上限',outside_hours:'时段外',window_short:'剩余时段不足',condition_conflict:'条件冲突',collecting:'收集读数'}
 const latest=x.pin_current
 const unread=!(Number.isInteger(latest)&&latest>=0&&latest<128)
 const pinNames=mask=>['EN','K1','K2','K3','K4','PWM1','PWM2'].filter((_,i)=>mask&(1<<i)).join(' ')
 const stopped={config_review:'保存待核对，请在本机复核后恢复调度',command:'动作核验异常',pins:!x.pin_fault?'重启前引脚异常':!unread&&latest?'输出引脚异常':'引脚故障锁定',gap:'调度中断',configuration:'配置异常',manual:'手动停止',unreadable:'停止状态未知'}[x.pause]
 const badPlan=p=>p.enabled&&['unknown','interlock','invalid','occupied','clock','stopped','configuration','calendar_fault','time_skipped','condition_conflict'].includes(p.state)
 const count=x.plans.filter(badPlan).length
 const tanks=x.tanks||[]
 const warnings=tanks.map((t,i)=>['unstable','alarm','settling','verify'].includes(t)?'DI'+(i+1)+' '+({unstable:'未稳定',alarm:'报警',settling:'待复核',verify:'待复核'}[t]):'').filter(Boolean)
 const reports=(x.polls||[]).filter(p=>p.alarm_raw>0)
 const alarmTitle=reports.length===1?'地址 '+reports[0].address+' 报警码非零':reports.length>1?reports.length+' 台仪表报警码非零':''
 const raw=n=>'0x'+n.toString(16).toUpperCase().padStart(4,'0')
 const alert=stopped||unread&&'引脚读回未知'||warnings.length>1&&'两路输入需检查'||warnings[0]||x.save_failed&&'停止状态保存失败'||alarmTitle||count&&count+' 项计划受阻'
 brief.textContent='仅模拟 · '
 detail(brief,alert||'输出锁定',alert?'bad':'')
 if(x.pin_previous)add('p','重启前异常 · '+pinNames(x.pin_previous),box,'reading')
 if(x.pin_fault)add('p','曾异常 · '+pinNames(x.pin_fault),box,'reading')
 if(x.pin_fault)add('p','本次开机锁定 · 计划已暂停',box,'bad')
 if(unread)add('p','引脚读回未知',box,'bad')
 else if(latest)add('p','电平异常 · '+pinNames(latest),box,'bad')
 else add('p',x.pin_fault?'电平已恢复 · 仍锁定':'实物输出锁定 · 无运行反馈',box,'lock')
 for(const p of reports)add('p','地址 '+p.address+' · 报警原码 '+raw(p.alarm_raw),box,'bad')
 if(stopped&&!x.pin_fault)add('p',stopped+' · 计划已暂停',box,'bad')
 if(x.configuration_review&&x.pause!=='config_review')add('p','另有配置待核对，请在本机查看自动计划',box,'bad')
 if(x.save_failed)add('p','停止状态保存失败',box,'bad')
 add('h3','输入接点')
 add('p',x.di.map((s,i)=>'DI'+(i+1)+' '+(x.input_names?.[i]||'')+'　'+(unread?'未知':levels[s])).join('　　 '))
 tanks.forEach((s,i)=>{
  if(s==='unused')return
  const label={verify:'需到本机复核',alarm:'输入报警',settling:'等待稳定',normal:'未报警',unstable:'接点未稳定'}[s]
  row(x.input_names?.[i]||'开关量','DI'+(i+1),label,s!=='normal')
 })
 add('h3','端子与联锁条件')
 if(!x.bindings.length)add('p','无绑定')
 for(const b of x.bindings){
  const block=guards[b.block_on]
  row(channel(b.channel),(b.name?b.name+" · ":"")+loads[b.load]+(block&&b.guard!=='nc'?' · '+block+'时阻止':''),unread?'读回未知':x.pin_fault?(latest&(1<<b.channel)?'引脚电平异常':x.pin_fault&(1<<b.channel)?'电平已恢复 · 仍锁定':'计划已暂停'):checks[b.guard]||'未知',unread||!!x.pin_fault||!['pass','bypassed'].includes(b.guard))
 }
 box=list
 const active=new Set(x.plans.map(p=>'rule'+p.id))
 for(const el of [...list.children])if(!active.has(el.id))el.remove()
 if(!x.plans.length)add('p','无计划')
 for(const p of x.plans){
  const bound=p.channels.map(n=>x.bindings.find(b=>b.channel===n)).filter(Boolean)
  const cycle=p.trigger==='interval'
  const holding=p.enabled&&p.state==='ready'&&p.remaining_s>0&&p.remaining_s<=p.sustain_s
  const id='rule'+p.id
  let item=$(id)
  if(!item){
   item=document.createElement('details');item.id=id
   const next=[...list.children].find(el=>el.id>id)
   list.insertBefore(item,next||null)
   add('summary','',item)
   add('div','',item,'recipe')
  }
  const head=item.firstChild,body=item.lastChild
  head.replaceChildren();body.replaceChildren()
  const title=add('span','计划 '+String(p.id).padStart(2,'0'),head)
  if(p.name){title.append(document.createElement('br'),p.name)}
  const rest=p.actions.filter(a=>a.phase==='rest').length, on=p.actions.filter(a=>a.phase==='on').length
  const phase=p.before_left_s?'开始前等待 '+p.before_left_s+' 秒':p.after_left_s?'结束后等待 '+p.after_left_s+' 秒':p.serial?(p.step?'第 '+p.step+' 步'+(rest?'间歇停顿':'模拟中'):'步间等待'):rest?(on?on+' 路模拟中 · '+rest+' 路停顿':'间歇停顿 · 无输出'):states[p.state]
  const phaseLabel=p.state==='cooldown'&&p.tail_s?'通道保护中':cycle&&p.state==='waiting'&&p.interval_left_s?(p.lead_s?'下一组倒计时':'启动倒计时'):cycle&&p.state==='complete'?'本轮已完成':states[p.state]
  add('span',p.enabled&&stopped?'已暂停':p.enabled&&p.state==='disabled'?'等待判断':p.state==='running'?phase:holding?'待触发 '+(p.sustain_s-p.remaining_s)+'/'+p.sustain_s+' 秒':phaseLabel||'未知',head,badPlan(p)?'bad':'')
  const targets=add('span',bound.length?'':'—',head)
  const repeat=p.serial&&p.actions.length>1&&p.actions.every(a=>a.id===p.actions[0].id)
  const onePort=p.serial&&bound.length>1&&bound.every(b=>b.channel===bound[0].channel)
  for(const [index,b] of (onePort?bound.slice(0,1):bound).entries()){
   if(index)targets.append(p.serial?' → ':'、')
   add('bdi',channel(b.channel)+' '+(b.name||loads[b.load]),targets).style.display='inline-block'
  }
  if(onePort)targets.append(' · '+p.actions.length+' 步 · 共 '+p.duration_s+' 秒')
  if(!repeat&&p.actions.some(a=>p.actions.some(b=>a.channel===b.channel&&a.id!==b.id)))targets.append(' · 动作 '+p.actions.map(a=>String(a.id).padStart(2,'0')).join(' → '))
  if(p.trigger==='daily'||p.trigger==='once')targets.append(' · '+onsite(p,minutes).split(' · ')[0])
  else if(cycle)targets.append(' · '+(p.interval_left_s&&!stopped&&p.enabled?'剩余 '+duration(p.interval_left_s):'间隔循环'))
  if(p.state==='interlock'&&!stopped){
   const reasons=bound.map(b=>b.guard==='verify'?b.block_on.slice(0,3).toUpperCase()+' 需本机复核':b.guard==='blocked'?guards[b.block_on]:b.guard==='nc'?channel(b.channel)+' 常闭':b.guard==='unknown'?b.block_on.slice(0,3).toUpperCase()+' 未稳定':'').filter(Boolean)
   if(reasons.length)add('span',[...new Set(reasons)].join('、')+(bound.length>1?'，整组禁止启动':'，禁止启动'),head,'why')
  }
  const pair=(a,b,issue=false)=>{
   const line=add('p','',body,'pair');add('span',a,line);add('span',b,line,issue?'bad':'')
  }
  if(p.start_days_utc){
   const begin=onsite({utc_minute:p.start_utc,utc_weekdays:p.start_days_utc===127?0:p.start_days_utc},minutes)
   const end=(p.start_utc+minutes+1440)%1440+p.span_minutes
   pair('工作时段',begin.split(' · ')[0]+' – '+(end>=1440?'次日 ':'')+duration(end%1440*60).slice(0,5))
   add('p','时段不够执行整组时不启动，截止时整组停止',body)
  }
  if(cycle){
   add('h3','间隔循环',body)
   pair('首次或恢复后等待',duration(p.interval_s))
   pair('整组结束后再等',duration(Math.max(p.interval_s,p.cooldown_s)))
  }else if((p.trigger==='daily'||p.trigger==='once')){
   add('h3','现场时区 · '+onsite(p,minutes).split(' · ')[1],body)
  }else{
   const kind=p.conditions.length===1?'':p.trigger==='all'?'全部同时':'任一项'
   add('h3',kind+(p.sustain_s?'连续满足 '+p.sustain_s+' 秒':'满足条件时触发'),body)
   const [a,b]=p.conditions
   const band=p.trigger==='any'&&p.conditions.length===2&&a.address===b.address&&a.metric===b.metric&&a.below!==b.below
   const low=band&&a.below?a:b,high=band&&a.below?b:a
   const grouped=band&&low.recover<=high.recover
   for(const c of grouped?[a]:p.conditions){
    const m=points.find(v=>v.address===c.address&&v.metric===c.metric)
    if(!m){add('p','地址 '+c.address+' · 测点不可用',body,'bad');continue}
    const unit=m.unit?' '+m.unit:''
    pair(m.title+' · 地址 '+c.address,m.value===null?m.state:(p.count>1?'实时值 ':'当前 ')+(m.reading??threshold(m.value))+unit,m.value===null)
    if(p.count>1)pair(reduced(p),c.compared!=null?meanText(p,c.compared,...(grouped?[a,b]:[c]))+unit:p.state==='collecting'?'已计入 '+p.gathered+' / '+p.count+' 次':'—')
    if(grouped){
     pair(p.count>1?reduced(p)+'触发范围':'触发范围',ruleOp(low)+' '+planNumber(p,low.trip)+' 或 '+ruleOp(high)+' '+planNumber(p,high.trip)+unit)
     pair('共同恢复范围',planNumber(p,low.recover)+(low.recover===high.recover?'':' 至 '+planNumber(p,high.recover))+unit)
     continue
    }
    const limits=add('p','',body,'reading pair')
    add('span',ruleOp(c)+' '+planNumber(p,c.trip)+unit+' 触发',limits)
    add('span',(c.below?'≥ ':'≤ ')+planNumber(p,c.recover)+unit+' 复位',limits)
   }
  }
  add('h3',p.serial?p.pause_s===null?'顺序模拟 · 分步等待':'顺序模拟 · 步间等 '+p.pause_s+' 秒':p.actions.length>1?'同时模拟':'模拟动作',body)
  if(p.lead_s||p.tail_s){
   pair('整组用时',p.duration_s+' 秒')
   if(p.lead_s)pair('动作开始前等待',p.lead_s+' 秒')
   if(p.tail_s)pair('动作结束后等待',p.tail_s+' 秒')
   add('p','等待期间保留通道，无输出',body)
  }
  for(const [step,a] of p.actions.entries()){
   const b=bound.find(b=>b.channel===a.channel)
   const mode=b?.contact==='pwm'?'占空比 '+a.duty+'%':({no:'常开触点闭合',nc:'常闭锁定'}[b?.contact]||'未确认')
   pair((p.serial?'第 '+(step+1)+' 步 · '+(p.pause_s===null?(step?'等待 '+a.wait_before_s+' 秒后 · ':p.lead_s?'':'立即 · '):''):'')+'动作 '+String(a.id).padStart(2,'0')+' · '+channel(a.channel)+(b?' '+(b.name||loads[b.load]):''),a.on_s?((a.phase==='rest'?'间歇停顿 · ':a.phase==='on'?'模拟开启 · ':'')+'常开接线 · 开 '+a.on_s+' 秒，停 '+a.off_s+' 秒，共 '+a.seconds+' 秒，末次开 '+Math.min(a.on_s,(a.seconds-1)%(a.on_s+a.off_s)+1)+' 秒'):mode+(b?.contact==='nc'?'':' '+a.seconds+' 秒'),b?.contact==='nc')
  }
  const conditions=[...new Set(bound.map(b=>guards[b.block_on]).filter(Boolean))]
  const bypass=[...new Set(bound.filter(b=>b.block_on==='none').map(b=>channel(b.channel)))]
  if(conditions.length){
   add('h3','联锁',body)
   const consequence=bound.length>1?'整组停止':'停止'
   add('p',conditions.map(g=>g+'或未知').join('，或')+'时'+consequence,body)
   if(bypass.length)add('p',bypass.join('、')+' 无单独联锁，随组停止',body,'reading')
  }else if(bound.every(b=>b.block_on==='none'))add('p','未设置输入联锁',body,'reading')
  if(p.max_runs_per_hour)pair('最近 60 分钟上限',p.max_runs_per_hour+' 次'+(p.hourly_wait_s?' · 还需等 '+duration(p.hourly_wait_s):''))
  if(p.cooldown_s)add('p','冷却 '+p.cooldown_s+' 秒',body)
  if(p.conditions.length>1)add('p','全部读数有效且均复位后可再次触发',body,'reading')
 }
 if(x.polls?.length){
  add('h3','采样与入库')
  for(const p of x.polls){
   const line=add('div','',box,'poll')
   add('span','地址 '+p.address,line)
   add('span','采样 '+p.period_s+' 秒 · 入库 '+p.persist_s+' 秒',line)
   if('alarm_raw' in p){
    add('span','报警原码 '+(p.alarm_raw===null?'未知':raw(p.alarm_raw)),line,p.alarm_raw===0?'':'bad')
    if(!p.alarm_raw&&p.last_nonzero)add('span','上次非零报警码 '+raw(p.last_nonzero)+' · '+Math.floor(p.last_nonzero_age_ms/1000)+' 秒前',line)
   }
   add('span','本表配置以来跳过 '+p.skipped+' 次轮询',line,p.skipped?'bad':'')
  }
 }
 add('h3','主机资源')
 const pct=n=>n<0?'—':n+'%'
 add('p','CPU '+pct(x.cpu)+'　内存 '+pct(x.heap)+'　PSRAM '+pct(x.psram))
 const gb=b=>(b/1e9).toFixed(1)+'G'
 if(x.total)add('p','存储占用　'+gb(x.used)+' / '+gb(x.total))
 if(x.recording_days>=0&&x.recording_days<7)add('p','按当前入库周期，预计可写不足 '+(x.recording_days+1)+' 天',box,'bad')
 if(x.boot==='brownout'||x.boot==='glitch')add('p',x.boot==='brownout'?'本次启动原因为供电欠压':'本次启动原因为电源波动',box,'bad')
}
let downloading=false,updating=null
async function update(){
 if(updating)return
 liveDue=false
 const poll=new AbortController()
 updating=poll
 const timer=setTimeout(()=>poll.abort(new DOMException('Timeout','TimeoutError')),8000)
 try {
 const data=await (await request('/api/v1/live',poll.signal)).json()
 if(updating!==poll)return
 if(poll.signal.aborted)throw poll.signal.reason
 siteOffset=data.offset??0
 if(!pinned && siteOffset!==offset)selectOffset(siteOffset)
 syncDates()
 inspection(data.inspection,data.points,data.offset)
 document.querySelector('h1').textContent=data.name||'HydroCore 7B'
 $('identity').textContent=[data.location,data.code].filter(Boolean).join(' · ')
 $('identity').hidden=!$('identity').textContent
 $('status').textContent=data.estimated?'时间推算 · 定时暂停':data.clock?'主机在线 · 已校时':'主机在线 · 未校时'
 $('status').className=data.estimated?'bad':''
 if(sheet.open&&current){
  if(!(data.clock||data.estimated)||!data.storage||!matchesCard(data,current)||!data.points.some(p=>p.address===current.address&&p.metric===current.metric&&p.protocol===current.protocol&&p.unit===current.unit&&p.title===current.title)){
   changedChart(data.session!==current.session?'访问已变化':data.epoch!==current.epoch?'存储已变化':'测点或记录已变化',poll)
  }
  else if(payload&&picked<0&&Date.now()>=nextPoll&&!period.disabled)historyData(true)
 }
 updateNotice(data)
 displayed={epoch:data.epoch,session:data.session,share:data.share,revision:data.revision,ready:data.ready}
 if(!downloading)checkFileSource(displayed)
 $('points').replaceChildren(...data.points.map(p=>{
 p.epoch=data.epoch;p.revision=data.revision;p.session=data.session
 const card=document.createElement('article'),title=document.createElement('small'),value=document.createElement('strong')
 title.textContent=p.title
 const age=document.createElement('span'),unit=document.createElement('span')
 age.className='ago'
 if(p.age_ms>=0)age.dataset.time=Date.now()-p.age_ms
 age.dataset.kind='地址 '+p.address
 age.textContent=age.dataset.kind
 value.textContent=p.value===null?p.state:num(p.value)
 if(p.value===null)value.className='bad'
 else if(p.unit){unit.textContent=' '+p.unit;value.append(unit)}
 if(p.metric&&data.ready===true&&data.storage&&(data.clock||data.estimated)){
  card.setAttribute('role','button');card.tabIndex=0
  card.setAttribute('aria-label',p.title+' 地址 '+p.address+' '+value.textContent+' 查看历史')
  card.innerHTML='<span class="go">趋势 ›</span>'
  card.onclick=()=>inspectPoint(p)
  card.onkeydown=e=>{if(e.key==='Enter'||e.key===' '){e.preventDefault();inspectPoint(p)}}
 }
 card.append(title,value,age);return card
 }))
 refreshAge()
 if(!data.points.length)$('points').textContent='尚未接入传感器'
 const low=data.inspection?.recording_days>=0&&data.inspection.recording_days<7
 const hold=readIssue(data),more=hold?'':' · 可下载已存记录'
 const issue=!data.storage?storageIssue(data):data.recording==='full'?'SD 空间不足'+more:data.recording==='failed'?'SD 写入失败'+more:low?'SD 预计可写不足 '+(data.inspection.recording_days+1)+' 天':''
 // Older devices report an inclusive lost counter with no breakdown.
 const blocked=data.log_pending||data.backlogged||data.queued&&(!data.storage||['failed','full'].includes(data.recording))
 const legacy=data.lost&&data.unconfirmed==null?'漏写或未确认 '+data.lost:''
 $('notice').textContent=[issue,hold,blocked?'有记录待写，暂勿断电':'',legacy].filter(Boolean).join('\n')
 $('notice').className=issue||hold||legacy||blocked?'bad':''
 const entries=$('writeCounts')
 entries.replaceChildren()
 if(data.written!=null&&(blocked||data.lost||data.unconfirmed||data.missed)){
  const heading=document.createElement('h3')
  heading.textContent='本次运行 · 采样窗口（个）'
  entries.append(heading)
  for(const [label,value,fault] of [['已写入',data.written],['等待写入',data.queued],['已漏写',data.missed??(data.lost-data.unconfirmed),true],['写入未确认',data.unconfirmed,true]]){
   const row=document.createElement('div'),number=document.createElement('b')
   number.textContent=String(value)
   if(fault&&value)number.className='bad'
   row.append(label,number);entries.append(row)
  }
 }
 lockDates(data.recording==='isolated')
 btn.disabled=downloading||!data.storage||!!hold||invalidLink
 }catch(e){if(updating===poll)clearLive(e)}
 finally{clearTimeout(timer);if(updating===poll)updating=null}
}
function lockDates(fault){
 const files=$('files'),changed=files.classList.contains('isolated')!==fault
 files.classList.toggle('isolated',fault)
 if(changed) files.insertBefore($('notice'),fault?form:$('writeCounts'))
 for(const field of [form.elements.from,form.elements.to,$('clear')])field.disabled=downloading||fault
}
function detail(box,text,cls=''){
 const line=document.createElement('span')
 line.textContent=text;line.className=cls;box.append(line)
}
function sameShare(a,b){return a&&b&&a.session===b.session&&a.share===b.share}
function markPrevious(reason,session){
 const box=$('receipt')
 const old=box.querySelector('.previous')||document.createElement('span')
 if(old.dataset.session==='1'&&!session)return
 if(!old.parentNode&&box.textContent.startsWith(reason))return
 if(!session&&box.textContent.startsWith('共享已'))return
 old.textContent=reason;old.dataset.session=session?'1':'0'
 old.className='bad previous';box.prepend(old)
 box.className=wasSent?'partial':'bad'
 const sent=box.querySelector('.delivery')
 if(sent)sent.textContent=sent.dataset.previous
}
function checkFileSource(next){
 if(!next)return
 if(fileSource&&!sameShare(next,fileSource))markPrevious('共享已变化，请核对设备',true)
 else if(fileSource&&next.epoch!==fileSource.epoch)markPrevious('存储已变化，请核对 SD 卡',false)
 fileSource=next
}
async function track(id,filtered,origin,access){
 const box=$('receipt')
 let unknown=0,delay=250
 for(;;){
  await new Promise(resolve=>setTimeout(resolve,delay))
  const uncertain='未确认发送结果，请检查浏览器下载记录'
  let r
  try{r=await (await request('/api/v1/download?job='+id)).json()}catch(e){
   if(e.status===403)throw e
   throw Error(uncertain)
  }
  if(!r||access!==revocations)throw Error(uncertain)
  if(r.state==='sending'){delay=2500;box.textContent='设备正在发送 CSV…';continue}
  if(r.state==='unknown'&&++unknown<5){delay=1100;continue}
  if(r.state==='busy')throw Error('设备正忙，请稍后重新下载')
  if(r.state==='changed'||r.state==='reshared'){
   const session=r.state==='reshared'
   if(sameShare(displayed,origin)&&displayed.epoch===origin.epoch){
    if(sheet.open)changedChart(session?'共享已变化':'存储已变化')
    else{invalidateLive();displayed=null;$('points').replaceChildren()}
   }
   throw Error(session?'共享已变化，请核对设备后重试':'存储已变化，请核对 SD 卡后重试')
  }
  if(r.state==='recovering')throw Error('发送中断，恢复后请重新下载')
  if(r.state==='service')throw Error('发送中断，请联系维护人员')
  if(r.state==='failed')throw Error('发送中断，请重新下载')
  if(r.state!=='sent'||![r.windows,r.lines,r.undated,r.corrupt].every(n=>Number.isSafeInteger(n)&&n>=0)||
     r.lines<r.windows||(!r.windows&&r.lines))throw Error(uncertain)
  const incomplete=r.corrupt||(filtered&&r.undated)||r.pending
  box.className=incomplete?'partial':''
  box.replaceChildren()
  if(incomplete)detail(box,'无法确认记录是否齐全','bad')
  if(r.pending)detail(box,'下载时有记录待写，补写后请重新下载','bad')
  const delivery=r.windows?'设备已发送 '+r.lines+' 行数据':r.pending?'本次仅发送表头':'没有匹配记录，仅发送表头'
  detail(box,delivery,'delivery')
  box.lastElementChild.dataset.previous=r.windows?'上次发送了 '+r.lines+' 行数据':'上次发送的文件仅含表头'
  wasSent=true
  if(r.corrupt)detail(box,'已跳过 '+r.corrupt+' 条无法读取的记录')
  if(r.undated)detail(box,filtered?r.undated+' 条无日期记录未导出':'含 '+r.undated+' 条无日期记录')
  return
 }
}
form.onsubmit=async e=>{
 e.preventDefault()
 if(downloading||btn.disabled||invalidLink)return
 const box=$('receipt')
 box.textContent='';box.className='';$('error').textContent='';wasSent=false
 const a=form.elements.from.value,b=form.elements.to.value,selectedOffset=rangeOffset??offset,previousSite=siteOffset
 if(a&&b&&a>b){$('error').textContent='结束日期不能早于起始日期';return}
 downloading=true;btn.disabled=true;btn.textContent='下载中…'
 for(const field of [form.elements.from,form.elements.to,$('clear')])field.disabled=true
 let started=false
 try{
 const round=liveRound,origin=displayed,access=revocations
 const currentSite=await (await request('/api/v1/live')).json()
 // Preflight is also a device observation. An older response cannot
 // withdraw a newly opened trace from a different configuration.
 if(origin&&origin.ready&&matchesCard(displayed,origin)&&!matchesCard(currentSite,origin)){
  changedChart(!currentSite.storage?storageIssue(currentSite):currentSite.epoch!==origin.epoch?'存储已变化':
    currentSite.session!==origin.session?'访问已变化':readIssue(currentSite)?'历史读取中断':!currentSite.ready?'历史数据不可用':'测点或记录已变化')
 }
 if(!currentSite.storage)throw Error(storageIssue(currentSite))
 if(readIssue(currentSite))throw Error(currentSite.reader===1?'历史读取中断，本次下载未开始，请重新下载':'本次下载未开始，请联系维护人员')
 if(!sameShare(currentSite,origin)||(displayed&&!sameShare(origin,displayed))||access!==revocations)
  throw Error('共享已变化，请核对设备后重试')
 if(currentSite.epoch!==origin.epoch||(displayed&&origin.epoch!==displayed.epoch))
  throw Error('存储已变化，请核对 SD 卡后重试')
 if(!displayed)throw Error('设备信息已变化，请核对后重试')
 if(!pinned && (a||b) && (currentSite.offset??0)!==selectedOffset && previousSite!==(currentSite.offset??0)){
  if(round===liveRound&&!verifying){siteOffset=currentSite.offset??0;syncDates()}
  throw Error('现场时区已更改，请核对日期后重新下载')
 }
 const link=document.createElement('a')
 const id=Array.from(crypto.getRandomValues(new Uint8Array(8)),b=>b.toString(16).padStart(2,'0')).join('')
 const source=[origin.session,origin.epoch].map(n=>{
  if(!Number.isInteger(n)||n<0||n>0xffffffff)throw Error('数据来源已变化，请核对后重新下载')
  return n.toString(16).padStart(8,'0')
 }).join('')+origin.share
 if(!/^[0-9a-f]{32}$/.test(source))throw Error('无法核对共享，请重新扫码')
 link.href='/api/v1/data.csv?format=2&from='+a+'&to='+b+(selectedOffset?'&offset='+selectedOffset:'')+'&source='+source+'&watch=1&job='+id
 link.download='HydroCore.csv';link.click();started=true
 await track(id,!!(a||b),origin,access)
 }catch(e){
  if(e.status===403)clearLive(e)
  box.className='bad'
  const offline=e.name==='TimeoutError'||e.name==='TypeError'
  box.textContent=started&&(offline||e.message.includes('访问码已失效'))?'未确认发送结果，请检查浏览器下载记录':
    offline?'未能连接设备，下载未开始':e.message
 }finally{
  downloading=false
  lockDates($('files').classList.contains('isolated'))
  checkFileSource(displayed);range(false);update()
 }
}
function refreshAge(){
 for(const el of document.querySelectorAll('.ago[data-time]')){
  const t=Math.max(0,Math.floor((Date.now()-Number(el.dataset.time))/1000))
  el.textContent=el.dataset.kind+' · '+(t>=3600?Math.floor(t/3600)+' 小时':t>=60?Math.floor(t/60)+' 分钟':t+' 秒')+'前'
 }
}
update();setInterval(update,5000);setInterval(refreshAge,1000)
</script></html>)HC7";
}
