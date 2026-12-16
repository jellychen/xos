'use strict';

// The same workspace version uses one color in every history view, even after filtering.
function versionInk(id){
  const palette=['#ffbd81','#8ac6ff','#73dfca','#ffa8d4','#e1b1ff','#ffd47d','#b0e596'];
  return id?palette[id%palette.length]:'#ffce72';
}

// Keep preview selection separate from the active folder contents.
function historySidebar() {
  const head=sidebar(true).split('<hr>')[0];
  return head+`<hr><div class="caption between">我的工作区${tool('add','新建文件夹','Plus',16)}</div>
    <div class="history-folders">${spaces().map(w=>button('folder-timeline:'+w.id,
      folder(w)+'<span class="clip">'+escapeHtml(w.name)+'</span>'+(current()===w?icon('Check',14):''),
      '', 'nav timeline-folder'+(current()===w?' active':''))).join('')}</div>
    <div class="aside-tail"></div>
    ${button('page:plans','版本与激活<span class="badge">Free</span>','Sparkles','nav plans-nav')}
    <div class="side-bottom">${button('page:settings','设置','Settings','nav')+tool('help','帮助','CircleHelp')}</div>
  </aside>`;
}

function commits(w) {
  const currentFiles={id:0,title:'当前文件',date:'现在',entries:w.entries,sourceId:w.restoreSource};
  return w.changed ? [currentFiles,...w.versions] : w.versions;
}

function changeSet(w,v) {
  const base=v.id?w.versions[w.versions.indexOf(v)+1]:w.versions.find(s=>s.id===w.baseline);
  const before=new Map((base?.entries||[]).map(f=>[f[0],f]));
  const changes=[];
  for(const f of v.entries){
    const old=before.get(f[0]);
    if(!old||old!==f)changes.push({f,kind:old?'修改':'新增',record:v});
    before.delete(f[0]);
  }
  for(const f of before.values())changes.push({f,kind:'删除',record:base});
  return {base,changes};
}

function previewChange(w,v,index) {
  const record=v||commits(w)[0];
  const change=changeSet(w,record).changes[index];
  if(!change)return;
  if(change.f[4]==='Folder'){
    remember();page='files';query='';fileIndex=0;subfolder=change.f[0];
    viewing=change.record.id?change.record:null;render();
  }else previewFile(change.f,change.record.id?change.record:null);
}

function revisionDetails(w,v) {
  const {base,changes}=changeSet(w,v);
  const image=v.entries.find(f=>f[5]);
  const rows=changes.map(({f,kind},i)=>button('change-file:'+i,
    fileGraphic(f)+'<span class="clip">'+escapeHtml(f[0])+'</span><small>'+kind+'</small>',
    '','commit-file',16,'data-kind="'+kind+'"')).join('');
  const browse=v.id?'browse-version':'files';
  return `<section class="commit-details column" aria-label="版本详情">
    <div class="compare-head between"><span>${v.id?'版本详情':'当前文件'}</span>
      <span class="row">${v.id?icon('Lock',13)+'只读预览':icon('CircleDot',13)+'使用中'}</span></div>
    <div class="commit-scroll">
      ${image?button(v.id?'revision-image':'files',`<img src="${image[5]}" alt="${escapeHtml(image[0])}"><span>${icon('Expand',14)}</span>`,'','commit-cover'):'<div class="commit-blank">'+folder(w,true)+'</div>'}
      <h2>${escapeHtml(v.title)}</h2>
      <small>${v.id?'v'+v.id+'　·　'+v.date:'尚未保存为版本'}</small>
      ${v.note?'<p class="commit-log">'+escapeHtml(v.note)+'</p>':''}
      ${v.sourceId?'<p>恢复自 v'+v.sourceId+'</p>':''}
      <hr><div class="between"><h3>${base?'文件变化':'初始文件'} <span>${changes.length}</span></h3>
      <small>${base?'对比 v'+base.id:''}</small></div>
      <div class="commit-files">${rows||'<small>没有文件变化</small>'}</div>
    </div>
    <div class="commit-actions">${button(browse,'浏览文件','FolderOpen')+
      (v.id?button('restore','恢复到这里','RotateCcw'):saveControl(w,true))}</div>
  </section>`;
}

// A side arc denotes a known restore source, never a guessed branch or parent.
function graph(positions,height) {
  const lines=[];
  const first=positions[0];
  if(!first)return '';
  for(let i=1;i<positions.length;i++){
    const a=positions[i-1],b=positions[i],key='fade-'+i;
    lines.push(`<defs><linearGradient id="${key}" gradientUnits="userSpaceOnUse" x1="0" y1="${a.y}" x2="0" y2="${b.y}">
      <stop stop-color="${versionInk(a.item.id)}"/><stop offset="1" stop-color="${versionInk(b.item.id)}"/>
    </linearGradient></defs><path d="M24 ${a.y}V${b.y}" stroke="url(#${key})" opacity=".66" ${a.item.id?'':'stroke-dasharray="3 4"'}/>`);
  }
  const tracks=[];
  for(const {item,y} of positions){
    const to=positions.find(p=>p.item.id===item.sourceId);
    if(!to||to.y<=y)continue;
    let lane=tracks.findIndex(end=>end<=y);
    if(lane<0)lane=tracks.length;
    tracks[lane]=to.y;
    const x=43+Math.min(lane,2)*5;
    lines.push(`<path d="M24 ${y} C24 ${y+14} ${x} ${y+8} ${x} ${y+25} V${to.y-25} C${x} ${to.y-8} 24 ${to.y-14} 24 ${to.y}" stroke="#c4a0ff"/>`);
  }
  return `<svg class="commit-lines" width="56" height="${height}" fill="none" stroke="#567498" stroke-width="1.6">${lines.join('')}</svg>`;
}

function historyPage() {
  const w=current();
  if(!w)return empty('还没有文件夹','',button('add','新建文件夹','FolderPlus'),'History');
  const all=commits(w);
  const list=all.filter(v=>matching([v.title,v.note,'v'+v.id,v.date].join(' ')));
  const choice=list.find(v=>v.id===revision)||list[0];
  revision=choice?.id;
  const positions=[];
  let day='',height=0;
  const rows=list.map(v=>{
    const date=v.date.replace(/\s+\d\d?:\d\d$/,'').replace(/刚刚|现在/,'今天');
    const group=date!==day;
    day=date;
    if(group)height+=30;
    const time=v.date.match(/\d\d?:\d\d$/)?.[0]||v.date;
    const source=v.sourceId?'恢复自 v'+v.sourceId:'';
    const selected=choice===v;
    positions.push({item:v,y:height+27});
    height+=54;
    const count=changeSet(w,v).changes.length;
    return (group?`<div class="commit-day">${date}</div>`:'')+
      `<button class="commit-row${selected?' selected':''}${!v.id?' pending':''}" style="--ink:${versionInk(v.id)}" data-do="pick:${v.id}" aria-current="${selected}">
      <i class="commit-dot"></i><span class="commit-info"><span class="commit-title">
        <b class="clip">${escapeHtml(v.title)}</b>
        ${(w.changed?!v.id:v.id===w.baseline)?'<em>使用中</em>':''}</span>
      <small>${v.id?time:'未存为版本'}<span>·</span>${count} 项变化${source?'<span class="source">'+icon('RotateCcw',12)+source+'</span>':''}</small></span>
      <code>${v.id?'v'+v.id:icon('CircleDot',15)}</code></button>`;
  }).join('');
  const y=positions.find(p=>p.item===choice)?.y;
  return `<div class="body commit-body">
    <div class="commit-main column">
      ${heading('版本历史',w.versions.length,saveControl(w))}
      <div class="commit-scroll log-scroll">
        ${choice?`<div class="commit-rows">${graph(positions,height)}${rows}
          <div class="commit-rail" title="拖动切换预览" aria-hidden="true">
            <i class="commit-cursor" style="--ink:${versionInk(choice.id)};transform:translateY(${y}px)"></i>
          </div></div>`:empty(query?'未找到版本':'还没有保存的版本','',query?button('clear','清除搜索'):button('files','浏览文件','FolderOpen'),'History')}
      </div>
    </div>${choice?revisionDetails(w,choice):''}
  </div>${status(`<span>${query?'找到 '+list.length+' 条记录':'已保留 '+w.versions.length+' 个版本'}</span>`,
   button('settings-w','保留上限 '+w.limit+' 个 '+icon('ChevronRight',12),'','link'))}`;
}

function pickVersion(id,keyboard=false) {
  const row=host.querySelector('[data-do="pick:'+id+'"]');
  const item=commits(current()).find(v=>v.id===id);
  if(!row||!item)return;
  if(id!==revision){
    revision=id;
    for(const r of host.querySelectorAll('.commit-row')){
      r.classList.toggle('selected',row===r);
      r.setAttribute('aria-current',row===r?'true':'false');
    }
    $('.commit-cursor').style.setProperty('--ink',versionInk(id));
    $('.commit-cursor').style.transform='translateY('+(row.offsetTop+27)+'px)';
    $('.commit-details').outerHTML=revisionDetails(current(),item);
  }
  if(keyboard){
    row.scrollIntoView({block:'nearest'});
    if(document.activeElement.id!=='search')row.focus({preventScroll:true});
  }
}

function timelineKey(event){
  const rows=Array.from(host.querySelectorAll('.commit-row'));
  if(!rows.length||!['ArrowUp','ArrowDown','Enter'].includes(event.key))return false;
  if(event.target.closest('button:not(.commit-row)'))return false;
  event.preventDefault();
  if(event.key==='Enter')dispatch(revision?'browse-version':'files');
  else {
    const index=rows.findIndex(r=>r.classList.contains('selected'));
    const to=Math.max(0,Math.min(rows.length-1,index+(event.key==='ArrowDown'?1:-1)));
    pickVersion(Number(rows[to].dataset.do.split(':')[1]),true);
  }
  return true;
}

document.addEventListener('pointerdown',event=>{
  const rail=event.target.closest('.commit-rail');
  if(!rail||event.button!==0)return;
  event.preventDefault();
  rail.setPointerCapture(event.pointerId);
  const scroller=rail.closest('.log-scroll');
  const rows=Array.from(rail.parentElement.querySelectorAll('.commit-row'));
  const edges=scroller.getBoundingClientRect();
  let pointer=event.clientY,frame=0;
  rail.classList.add('scrubbing');
  function update(){
    const position=pointer-rail.getBoundingClientRect().top;
    let closest=rows[0];
    for(const r of rows)if(Math.abs(r.offsetTop+27-position)<Math.abs(closest.offsetTop+27-position))closest=r;
    pickVersion(Number(closest.dataset.do.split(':')[1]));
    if(pointer<edges.top+20 || pointer>edges.bottom-20){
      scroller.scrollTop+=pointer<edges.top+20?-6:6;
      if(!frame)frame=requestAnimationFrame(()=>{frame=0;if(rail.isConnected)update()});
    }
  }
  rail.onpointermove=e=>{if(e.pointerId===event.pointerId){pointer=e.clientY;update()}};
  rail.onlostpointercapture=()=>{
    cancelAnimationFrame(frame);
    rail.classList.remove('scrubbing');
    rail.onpointermove=null;
  };
  update();
});
