'use strict';

// The prototype has no host permissions. Reloading resets the example sessions.
const $ = selector => document.querySelector(selector);
const args = new URLSearchParams(location.search);
const dialog = $('#dialog');
const menu = $('#menu');
const host = $('#window');
const escapeHtml = value => String(value).replace(/[&<>"']/g, c => ({
  '&':'&amp;', '<':'&lt;', '>':'&gt;', '"':'&quot;', "'":'&#39;'
}[c]));
const icon = (name,size=17) => `<svg width="${size}" height="${size}" viewBox="0 0 24 24" class="icon" fill="none" stroke="currentColor" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${glyphs[name] || ''}</svg>`;
const button = (action,label,symbol='',cls='btn',size=16,extra='') =>
  `<button type="button" class="${cls}" data-do="${action}" ${extra}>${symbol ? icon(symbol,size) : ''}${label}</button>`;
const tool = (action,label,symbol,size=17,cls='',extra='') =>
  button(action,'',symbol,'ico '+cls,size,`title="${label}" aria-label="${label}" ${extra}`);
const dot = mounted => `<span class="dot ${mounted?'live':''}"></span>`;
const editState = w => `<span class="dotline edit" aria-label="${w.changed?'有改动':'无改动'}">${w.changed?icon('Check',16):''}</span>`;
const branch = ['M11 9.25V23.75 M11 23.5C11 13 27 20 27 9.25',[[11,6],[11,27],[27,6]]];
const examples = [
  ['山野影像',24.8,18,'今天 14:32',0,'P',true,['雪峰调色定稿','整理高山精选照片','补充航拍素材','完成第一轮选片','整理湖泊与海岸线','更新拍摄计划','整理第二天素材','记录山谷路线','修订器材清单','保留第一版调色','导入延时摄影','初步筛选原片','更新行程手记','调整照片编号','导入高山照片','导入海岸照片','整理项目目录','初始版本']],
  ['品牌设计',8.6,12,'今天 11:20',1,'D',true,['更新品牌手册','确认视觉方向','图标探索']],
  ['个人文档',3.2,24,'昨天 18:45',2,'E',false,['归档年度报告','整理财务清单','更新合同']],
  ['开发项目',12.5,32,'昨天 10:16',3,'F',false,['完成工作区管理','优化交互','打包测试']],
  ['视频制作',38.7,9,'12 月 13 日',4,'V',false,['短片交付','完成调色','初剪']],
  ['音乐素材',5.4,6,'12 月 11 日',5,'M',false,['整理环境音','录音校准','收集素材']],
  ['归档资料',16.2,15,'12 月 08 日',6,'R',false,['归档旧项目','整理合同','保存原始资料']]
];
const dateList = ['今天 14:32','昨天 17:06','12 月 13 日 09:26','12 月 10 日 18:30','12 月 08 日 12:45'];
const files = [
  ['原始素材','文件夹','18.6 GB','今天 11:24','Folder'],
  ['精选照片','文件夹','3.2 GB','今天 10:14','Folder'],
  ['交付成片','文件夹','2.4 GB','昨天 18:30','Folder'],
  ['日照金山.jpg','JPEG','8.6 MB','今天 14:32','Image','assets/alpine.png'],
  ['海岸线.jpg','JPEG','6.3 MB','昨天 17:06','Image','assets/coast.jpg'],
  ['拍摄计划.pdf','PDF','1.5 MB','12 月 13 日','FileText'],
  ['器材清单.xlsx','XLSX','42 KB','12 月 11 日','FileSpreadsheet'],
  ['调色预设.zip','ZIP','36.1 MB','12 月 10 日','FileArchive'],
  ['旅行手记.md','文档','18 KB','12 月 08 日','NotebookPen']
];
let nextId = 0;
function workspace([name,gb,count,date,tone,letter,mounted,titles]) {
  const id = ++nextId;
  const entries = !gb ? [] : tone === 0 ? files.slice() : [
    ['源文件','文件夹','—',date,'Folder'], ['交付资料','文件夹','—',date,'Folder'],
    [name+'清单.xlsx','XLSX','52 KB',date,'FileSpreadsheet'],
    [name+'说明.pdf','PDF','1.2 MB',date,'FileText']
  ];
  const versions = Array.from({length:count},(_,i) => ({
    id:count-i, title:titles[i] || (i===count-1?'初始版本':`${name} · 第 ${count-i} 次整理`),
    date:i===0?date:tone===0 && dateList[i]?dateList[i]:`${11-Math.floor((i-1)/27)} 月 ${28-((i-1)%27)} 日 16:15`,
    entries:entries.slice(0,Math.max(Math.min(entries.length,4),entries.length-i))
  }));
  // Give the first two revisions distinct additions, edits and deletions.
  if(id===1){
    versions[1].sourceId = versions[4].id;
    versions[1].title = '恢复海岸线选片';
    versions[1].date = '今天 10:18';
    versions[2].date = '昨天 19:46';
    versions[3].date = '昨天 16:08';
    versions[4].date = '昨天 10:24';
    versions[5].date = '12 月 13 日 17:30';
    versions[6].date = '12 月 13 日 14:20';
    versions[7].date = '12 月 13 日 09:24';
    versions[0].note='调整雪峰高光，补齐交付所需的调色预设。';
    versions[1].entries=entries.filter(f=>f[1]!=='ZIP').map(f=>
      f===files[3]?[f[0],f[1],'7.9 MB','昨天 16:20',f[4],f[5]]:f);
    versions[1].entries.push(['临时选片.md','文档','9 KB','昨天 15:30','NotebookPen']);
    versions[4].entries=versions[1].entries.slice();
    versions[0].entries=entries.slice();
    for(let i=5;i<versions.length;i++) {
      const entry=versions[i].entries[3];
      if(entry)versions[i].entries[3]=[entry[0],entry[1],(8-i/10).toFixed(1)+' MB',versions[i].date,...entry.slice(4)];
    }
    entries[8]=['旅行手记.md','文档','19 KB','今天 14:42','NotebookPen'];
  }
  return {name,id,gb,date,tone:0,letter,versions,entries,next:count+1,limit:64,baseline:count,
          before:true,changed:!!gb && (tone===0 || tone===3),
          folder:'',drive:true};
}
const volumes = [
  {name:'我的工作盘',letter:'S',workspaces:examples.map(workspace),mounted:false},
  {name:'资料归档盘',letter:'T',workspaces:[workspace(['项目备份',14.2,6,'12 月 06 日',6,'K',false,['年末归档']])],mounted:false}
];
const options = {launch:false,tray:true,confirm:true,maintenance:true};
let win = args.has('os') ? args.get('os')==='win' : !/Mac/.test(navigator.platform);
let page = ['settings','history','mount','files','doctor','plans','types','tray'].includes(args.get('view')) ? args.get('view') : 'home';
let volumeIndex = 0, activeId = 1, revision = 18, fileIndex = 3, viewing = null, subfolder = '';
let inspect = true, compact = false, grid = false, query = '', sortKey = '', ascending = true;
let settingsTab = ['general','storage','about'].includes(args.get('tab')) ? args.get('tab') : 'workspace';
let toastId, navStack = [], forwardStack = [], activePaint = 0;
const folderPaints = [
  ['蓝色','#3276D7','#65B8FF'], ['青色','#228E93','#55D5CB'], ['绿色','#40965D','#83D99C'],
  ['金色','#CB8E29','#FFCC68'], ['杏色','#CF7241','#FFA472'], ['粉色','#BC5F8B','#F096BF'],
  ['紫色','#805FC7','#BA9FFA']
];
const volume = () => volumes[volumeIndex];
const spaces = () => volume().workspaces;
const current = () => spaces().find(w=>w.id===activeId) || spaces()[0];
const osTool = () => win?'资源管理器':'访达';
const rootPath = () => (win?'桌面\\':'桌面/') + volume().name;
const mountPath = w => rootPath() + (win?'\\':'/') + w.name;
const mountedCount = () => Number(volume().mounted);
const bytes = w => w.gb ? w.gb.toFixed(1)+' GB' : w.entries.reduce((sum,f)=>sum+(parseInt(f[2])||0),0)+' B';
const matching = s => s.toLowerCase().includes(query.toLowerCase().trim());
const total = w => w.versions.length;
const pageName = () => ({home:'工作区',doctor:'存储盘体检',plans:'版本与激活',types:'文件图标',tray:'托盘菜单',settings:'设置',history:'版本历史',mount:'桌面文件夹',files:'文件'})[page];
const navNames = [['home','工作区','LayoutGrid'],['history','版本历史','History'],['mount','桌面文件夹','HardDrive'],['doctor','存储盘体检','ShieldCheck']];
function folder(w) {
  const [,tab,face]=folderPaints[w.paint] || folderPaints[0];
  let mark='';
  if(w.tone!=null){
    const [line,points] = branch;
    mark=`<g transform="translate(17.75 21.38) scale(.75)" stroke="#414B56" stroke-width="2.7" stroke-linejoin="round">
      <path d="${line}"/>
      ${points.map(([x,y])=>`<circle cx="${x}" cy="${y}" r="3.25"/>`).join('')}
    </g>`;
  }
  return `<svg class="folder" aria-hidden="true" viewBox="0 0 64 55" fill="none">
  <path fill="${tab}" d="M2 12a6 6 0 0 1 6-6h14c3 0 4 1 6 3l3 3h25a6 6 0 0 1 6 6v26a6 6 0 0 1-6 6H8a6 6 0 0 1-6-6Z"/>
  <path fill="${face}" d="M2 19h22c3 0 4-1 6-3l2-2h24a6 6 0 0 1 6 6v24a6 6 0 0 1-6 6H8a6 6 0 0 1-6-6Z"/>
    ${mark}
  </svg>`;
}
function travelButtons() {
  return `<div class="row">${tool('back','后退','ChevronLeft',15,'',navStack.length||page!=='home'?'':'disabled')}${tool('forward','前进','ChevronRight',15,'',forwardStack.length?'':'disabled')}</div>`;
}
function sidebar(history=false) {
  return `<aside class="column">
    <button type="button" class="brand" data-do="app-menu" title="时光小口袋 · 切换平台">
      <img src="assets/pocket-folder.png" alt=""><span><strong>时光小口袋</strong><small>PocketFolder</small></span>
    </button>
    ${history?'':`
    <div class="caption between">
      <button class="volume-hint" data-do="volume-help" title="每个 .strata 文件都是一个存储盘">存储盘${icon('CircleHelp',13)}</button>
      ${tool('add-volume','添加存储盘','Plus',17)}</div>
    ${volumes.map((v,i)=>v.closed?'':button('disk:'+i,`<span class="clip">${escapeHtml(v.name)}</span>${i===volumeIndex?icon('Check',15):''}`,'HardDrive','nav disk '+(i===volumeIndex?'active':''),17)).join('')}
    ${button('open-volume','打开存储盘','FolderOpen','nav open-disk',17)}
    <hr>`}
    ${navNames.map(([p,title,sym])=>p==='mount'
      ? '<div class="desktop-access">'+button('mount:0',volume().mounted?'打开桌面文件夹':'在桌面显示','FolderOpen','nav',17)+(volume().mounted?tool('unmount:0','断开桌面连接','Power',14):'')+'</div>'
      : button('page:'+p,title,sym,'nav '+(p===page||page==='files'&&p==='home'?'chosen':''),18)).join('')}
    ${history?'<hr>':''}
    <div class="aside-tail"></div>
    <button class="storage" data-do="storage">
      <div class="between"><span class="row">${icon('Database',15)}本机存储</span>${icon('ChevronRight',14)}</div>
      <span class="meter"><span style="width:62.8%"></span></span><small>已用 321.6 GB / 512 GB</small>
    </button>
    ${button('page:plans','版本与激活<span class="badge">Free</span>','Sparkles','nav plans-nav '+(page==='plans'?'chosen':''),18)}
    <div class="side-bottom">
      ${button('page:settings','设置','Settings','nav '+(page==='settings'?'chosen':''),18)}
      ${tool('help','使用帮助与平台切换','CircleHelp',17)}
    </div>
  </aside>`;
}
function topbar() {
  const title = page==='files' ? current()?.name : pageName();
  const text = page==='files'?'文件':page==='history'?'历史版本':'工作区';
  return `<div class="bar">
    ${win?tool('fold','切换侧栏','PanelLeft'):''}
    ${win?travelButtons()+'<div class="sep"></div>':'<div class="narrow-only">'+travelButtons()+'</div>'}<div class="crumb">
      ${button('disk-menu',`<span class="clip">${escapeHtml(volume().name)}</span>`+icon('ChevronDown',13),'HardDrive','',16)}
      ${icon('ChevronRight',13)}<b class="clip">${escapeHtml(page==='history'?current()?.name||'版本历史':title||'工作区')}</b></div>
    <div class="grow"></div>
    ${['settings','doctor','plans','tray','types','mount'].includes(page)?button('home','返回工作区','ArrowLeft','btn quiet',15):`
      <label class="search">${icon('Search',16)}<input type="search" id="search" aria-label="搜索${text}" placeholder="搜索${text}" value="${escapeHtml(query)}" autocomplete="off">
        ${query?'':`<kbd>${win?'Ctrl F':'⌘ F'}</kbd>`}
      </label>
      ${page==='home'||page==='files'?tool('inspect','切换详情栏','PanelRight',18,inspect?'picked':''):tool('help','帮助','CircleHelp',18)}`}
  </div>`;
}
function tools() {
  return `<div class="switcher row">${[['list','列表视图','List'],['grid','网格视图','Grid2X2']].map(([action,title,glyph],i)=>
    button(action,'',glyph,'segment '+(grid===!!i?'chosen':''),16,`title="${title}" aria-label="${title}"`)).join('')}</div>`;
}
function empty(title,sub='',action='',symbol='FolderOpen') {
  return `<div class="empty"><span class="dim">${icon(symbol,38)}</span><h2>${title}</h2><p>${sub}</p>${action}</div>`;
}
function status(text,right='') {
  return `<div class="status between"><span class="clip">${text}</span>
    ${right||`<div class="row"><span class="ok">${icon('CircleCheck',14)}</span>已写入本机</div>`}
  </div>`;
}
function heading(name,count,actions='') {
  return `<div class="title between"><div class="group"><h1>${escapeHtml(name)}</h1>${count===null?'':`<span class="count">${count}</span>`}</div><div class="tools row">${actions}</div></div>`;
}
function tableHeader() {
  return `<div class="line head">${[['name','工作区名称'],['changed','改动'],['gb','大小'],['versions','版本'],['date','最近保存']].map(([key,text])=>
    button('sort:'+key,text+((sortKey||'date')===key?icon(ascending&&sortKey?'ArrowUp':'ArrowDown',13):''),'','')).join('')}</div>`;
}
function saveControl(w,compact=false){
  return button('save','保存版本',compact?'CirclePlus':'Plus',w.changed?'btn primary':'btn',16,w.changed?'':'disabled title="当前没有新改动"');
}
function recent(w) {
  const base=w.baseline?' · 基于 v'+w.baseline:'';
  return `<div class="between recent-head"><h3>最近版本</h3>${button('page:history','查看全部'+icon('ChevronRight',13),'','link')}</div>
    <div class="timeline mini-graph">
      ${button('files',`<span class="pin"></span><span><span class="clip">当前工作区</span><small>${w.changed?'有改动':'无改动'}${base}</small></span>${icon('ChevronRight',14)}`,'','event now')}
      ${w.versions.slice(0,3).map(v=>button('revision:'+v.id,
        `<span class="pin"></span><span style="min-width:0"><span class="clip">${escapeHtml(v.title)}</span><small>v${v.id}　${v.date}</small></span>${icon('ChevronRight',14)}`,'','event'+(v.id===w.baseline?' base':''),16,'style="--ink:'+versionInk(v.id)+'"')).join('')||'<p class="small">有改动后，点「保存版本」即可留下记录。</p>'}
    </div>`;
}
function inspector(w) {
  return `<section class="inspector column space-preview">
    <div class="inspector-top between">工作区详情${tool('inspect','关闭详情','X',16)}</div>
    <div class="showcase">${folder(w)}</div>
    <div class="detail-name"><h2 class="clip">${escapeHtml(w.name)}</h2></div>
    <div class="detail-meta">${bytes(w)}<span>·</span>${total(w)} 个版本</div>
    ${button('reveal','在'+osTool()+'中打开','ArrowUpRight','btn full reveal-btn')}
    <div class="detail-actions">${button('files','浏览文件','FolderOpen','btn')}${saveControl(w,true)}</div>
    <hr>${recent(w)}
    <div class="shelf"><div class="manage">${button('rename','重命名','Pencil')+button('delete','删除','Trash2','btn red')}</div></div>
  </section>`;
}
function workspaceList() {
  const items = spaces().filter(w=>matching(w.name));
  const sorted = w => sortKey==='versions'?total(w):sortKey==='date'?w.order ?? -w.id:w[sortKey];
  if(sortKey)items.sort((a,b)=>(ascending?1:-1)*(sortKey==='name'?a.name.localeCompare(b.name,'zh-CN'):sorted(a)-sorted(b)));
  const selected = items.find(w=>w.id===activeId)||items[0];
  if(selected)activeId=selected.id;
  const list = items.map(w=>{
    const rowMenu=tool('more:'+w.id,'管理「'+escapeHtml(w.name)+'」','Ellipsis',18);
    const attr=`data-do="select:${w.id}" data-id="${w.id}" tabindex="0" role="button" aria-label="${escapeHtml(w.name)}"`;
    const cls = w===selected?'selected':'';
    return grid?`<div class="tile ${cls}" ${attr}>${folder(w)}<b class="clip">${escapeHtml(w.name)}</b><small>${bytes(w)} · ${total(w)} 个版本</small>${editState(w)}${rowMenu}</div>`
    :`<div class="line item ${cls}" ${attr}><div class="group">${folder(w)}
      <div class="name clip">${escapeHtml(w.name)}</div></div>${editState(w)}
      <span>${bytes(w)}</span><span>${total(w)}</span><span>${w.date}</span>${rowMenu}</div>`;
  }).join('');
  return `<div class="body"><div class="column pad content">
    ${heading('工作区',items.length,tools()+
      button('save-all','保存全部版本','Layers3','btn',16,spaces().some(s=>s.changed)?'':'disabled')+
      button('add','新建工作区','Plus','btn primary',17))}
    ${!selected?empty(query?'未找到工作区':'创建第一个工作区',query?'请尝试其他名称。':'每个工作区都有独立的文件和版本历史。',query?button('clear','清除搜索'):button('add','新建工作区','Plus','btn primary')):
      grid?`<div class="grid">${list}</div>`:`<div class="table">${tableHeader()}<div class="rows">${list}</div></div>`}
    </div>${selected?inspector(selected):''}</div>
    ${status(`${items.length} 个工作区<span class="circle">·</span>${items.filter(w=>w.changed).length} 个有改动`) }`;
}
function render() {
  document.documentElement.className = win?'win':'mac';
  const frame = win?`<div class="titlebar between"><span class="row"><img width="19" height="19" src="assets/pocket-folder.png" alt="">${volume().closed?'时光小口袋':escapeHtml(volume().name)+'.strata'}</span><div class="frames"><span>${icon('Minus',15)}</span><span>${icon('Square',12)}</span><span>${icon('X',16)}</span></div></div>`:'';
  const views = {home:workspaceList,settings:settingsPage,files:filePage,history:historyPage,mount:mountPage,doctor:doctorPage,plans:plansPage,types:fileTypesPage,tray:workspaceList};
  host.classList.toggle('onboard',!!volume().closed);
  host.classList.toggle('history-mode',page==='history'&&!volume().closed);
  if(volume().closed){
    host.innerHTML=frame+welcome();
    return;
  }
  const navigation=win?'':`<div class="mac-head between"><div class="lights"><i></i><i></i><i></i></div>${tool('fold','切换侧栏','PanelLeft',15)}<div class="grow"></div>${travelButtons()}</div>`;
  host.innerHTML=frame+`<div class="shell${compact?' folded':''}${inspect?'':' no-inspector'}">${navigation}${page==="history"?historySidebar():sidebar()}<main>${topbar()}<section class="scene">${views[page]()}</section></main></div>${page==='tray'?trayPreview():''}`;
  updatePanes();
}

// Preserve text selection, scroll offsets and the current edge during a reversal.
function updatePanes(){
  const shell=host.querySelector('.shell');
  if(!shell)return;
  shell.classList.toggle('folded',compact);
  shell.classList.toggle('no-inspector',!inspect);
  shell.querySelector('aside').inert=compact;
  const panel=shell.querySelector('.inspector');
  if(panel)panel.inert=!inspect;
  const toggle=shell.querySelector('.bar [data-do="inspect"]');
  if(toggle){
    toggle.classList.toggle('picked',inspect);
    toggle.setAttribute('aria-expanded',String(inspect));
  }
  shell.querySelector('[data-do="fold"]')?.setAttribute('aria-expanded',String(!compact));
}
// Workspace preferences only mutate the selected workspace. Device preferences are shared.
function switchControl(target,key,text) {
  return `<button class="sw" role="switch" aria-label="${text}" aria-checked="${target[key]}" data-do="toggle:${key}"><i></i></button>`;
}
function setting(glyph,color,title,subtitle,control) {
  return `<div class="st-row"><span class="symbol" style="--sym:${color}">${icon(glyph,19)}</span>
    <div class="meta"><h3>${title}</h3><p>${subtitle}</p></div><div class="control">${control}</div>
  </div>`;
}
const section = (title,body) => `<div class="st-heading"><h3>${title}</h3></div><div class="box">${body}</div>`;
const selector = (key,values,value,title) => `<select id="${key}" aria-label="${title}">${values.map(v=>`<option ${value===v?'selected':''}>${v}</option>`).join('')}</select>`;
function chooseSpace(w) {
  return w?button('choose',folder(w)+`<span class="clip">${escapeHtml(w.name)}</span>`+icon('ChevronDown',14),'','btn w-selector'):'';
}
function settingsPage() {
  const w=current();
  const tabs=[['general','通用','SlidersHorizontal'],['workspace','工作区设置','FolderCog'],['storage','存储与维护','Database'],['about','关于','Info']];
  const tabBar=tabs.map(([id,name,sym])=>button('tab:'+id,name,sym,settingsTab===id?'chosen':'',16)).join('');
  let body='';
  if(settingsTab==='workspace') {
    body=w ? section('版本管理',
      setting('History','#387fef','版本保留上限','调低上限时，会立即移除超出上限的历史版本。',
        `<div class="stepper">${tool('adjust:-1','减少一个版本','Minus',14)}<input id="limit" type="number" min="1" step="1" aria-label="最多保留的版本数量" value="${w.limit}">${tool('adjust:1','增加一个版本','Plus',14)}</div><span class="less">个</span>`)
      +setting('ShieldCheck','#7764da','恢复前保存当前版本','有尚未存为版本的改动时，先保存再恢复。',switchControl(w,'before','恢复前保存当前版本')))
      +`<div class="st-note">${icon('Info',14)}<span>以上设置仅对「${escapeHtml(w.name)}」生效。${total(w)?'当前已保存 '+total(w)+' 个版本。':''}</span></div>`
      :empty('暂无工作区','新建后可以在这里设置版本保留上限。',button('add','新建工作区','Plus','btn primary'));
  } else if(settingsTab==='general') {
    body=section('启动与退出',
      setting('Power','#188e8f','登录时启动时光小口袋','登录系统后自动打开应用。',switchControl(options,'launch','登录时启动'))
      +setting('PanelRight','#427fe1','关闭窗口后继续运行','桌面文件夹仍可使用，可从'+(win?'托盘':'菜单栏')+'重新打开窗口。',switchControl(options,'tray','关闭窗口后继续运行')))
      +section('操作确认',setting('HardDrive','#7b65dc','断开连接前询问','避免在其他应用仍打开文件时误断开连接。',switchControl(options,'confirm','断开连接前询问')))
      +section('桌面预览',setting('Monitor','#5b769e','操作系统','切换界面样式和示例路径，不会更改本机设置。',selector('os',['macOS','Windows'],win?'Windows':'macOS','系统预览')));
  } else if(settingsTab==='storage') {
    body=section('「'+escapeHtml(volume().name)+'」的共享缓存',
      setting('Database','#357fdf','文件内容缓存','同一存储卷内的所有工作区共享此额度。',selector('cache',['自动','关闭','64 MiB','128 MiB','256 MiB','512 MiB'],volume().cache||'自动','内容缓存'))
      +setting('Layers3','#7b65dc','元数据页缓存','用于目录、索引和版本信息。',selector('metadata',['自动','关闭','32 MiB','64 MiB','94 MiB','128 MiB'],volume().metadata||'自动','元数据页缓存')))
      +section('空间回收',setting('RefreshCw','#188e8f','自动整理空闲空间','分批回收没有被当前文件和历史版本引用的数据。',switchControl({maintenance:volume().maintenance!==false},'maintenance','自动整理空闲空间'))
      +setting('HardDrive','#506b91','整理「'+escapeHtml(volume().name)+'」','将在后台分批整理，实际释放的空间取决于剩余引用。',button('maintain',volume().running?'正在整理…':'立即整理','','btn mini',16,volume().running?'disabled':'')));
  } else {
    body=`<div class="about"><img src="assets/pocket-folder.png" alt=""><h2>时光小口袋</h2><p>PocketFolder</p></div>
      <div class="box">${setting('Info','#317adf','交互原型','界面使用演示数据。刷新页面可恢复初始状态。',button('help','查看帮助','','btn mini'))}
      ${setting('Layers3','#7765db','版本与激活','Free · Plus · Pro',button('page:plans','查看版本','','btn mini'))}</div>`;
  }
  return `<div class="settings-scroll content"><div class="settings-wrap">
    ${heading('设置',null,settingsTab==='workspace'?chooseSpace(w):'')}
    <div class="subtabs">${tabBar}</div>${body}</div></div>`;
}
function mountPage(){
  const connected=volume().mounted;
  return `<div class="desktop-page column">${folder({})}<h2>${escapeHtml(volume().name)}</h2>
    <p>${connected?'已显示在桌面 · '+spaces().length+' 个工作区':'桌面上只显示一个文件夹，里面是这个盘的所有工作区。'}</p>
    <div class="row">${button('mount:0',connected?'在'+osTool()+'中打开':'在桌面显示','FolderOpen','btn primary')}
    ${connected?button('unmount:0','断开连接','Power'):''}</div></div>`;
}
function fileGraphic(file) {
  if (file[5]) return `<img class="file-img" alt="" src="${file[5]}">`;
  if (file[4]==='Folder') return folder({});
  const ext=file[0].toLowerCase().split('.').at(-1);
  const type=({pdf:'pdf',docx:'text',txt:'text',md:'text',xlsx:'sheet',csv:'sheet',zip:'archive',mp3:'audio',mov:'film',jpg:'photo',png:'photo',ts:'source'})[ext]|| (file[0].includes('.')?'unknown':'file');
  return `<div class="file-token"><img src="assets/files/${type}.svg" alt=""></div>`;
}
function getFiles() {
  const source = viewing?.entries || current().entries;
  if (!subfolder) return source;
  return source.filter(f=>f[4]!=='Folder').slice(0,2);
}
function filePage() {
  const w=current();
  if (!w) return empty('还没有工作区','创建工作区后再浏览文件。',button('add','新建工作区','Plus','btn primary'));
  const entries=getFiles(), shown=entries.filter(f=>matching(f[0]));
  if(!shown.includes(entries[fileIndex]))fileIndex=entries.indexOf(shown[0]);
  const chosen=entries[fileIndex];
  const contents = shown.map(f=>{
    const idx=entries.indexOf(f),cls=chosen===f?'selected':'';
    const attr=`data-do="file:${idx}" data-file="${idx}" role="button" tabindex="0"`;
    return grid ? `<div class="tile ${cls}" ${attr}>${fileGraphic(f)}<b class="clip">${escapeHtml(f[0])}</b><small>${f[2]}</small></div>` :
    `<div class="line item file ${cls}" ${attr}>
      <div class="group">${fileGraphic(f)}<span class="clip name">${escapeHtml(f[0])}</span></div>
      <span>${f[3]}</span><span>${f[2]}</span><small>${f[1]}</small>${tool('preview:'+idx,'打开预览','ChevronRight',15)}
    </div>`;
  }).join('');
  const isDir=chosen?.[4]==='Folder';
  const history=w.versions.filter(v=>v.entries.some(f=>f[0]===chosen?.[0]));
  const right=chosen?`<section class="inspector column">
    <div class="inspector-top between">文件详情${tool('inspect','关闭详情','X',16)}</div>
    <button class="preview" data-do="preview" title="预览">
      ${chosen[5]?`<img alt="" src="${chosen[5]}">`:isDir ? folder({}):icon(chosen[4],63)}
      <span class="inline expand">${icon('Expand',15)}</span>
    </button>
    <div class="file-meta"><h2>${escapeHtml(chosen[0])}</h2><div class="small">${chosen[1]} · ${chosen[2]}${chosen[5]?' · 6048 × 4032':''}</div></div>
    <div class="info-pairs"><div>所在位置</div><div class="clip">${escapeHtml(w.name+(subfolder?'/'+subfolder:''))}</div>
      <div>修改时间</div><div>${chosen[3]}</div></div>
    <hr>
    ${isDir?button('preview','进入文件夹','FolderOpen'):`<div class="recent-head between"><h3>版本历史</h3>${button('file-history','全部记录'+icon('ChevronRight',14),'','link')}</div>
      <div class="timeline mini-graph">${history.slice(0,3).map(v=>button('past-file:'+v.id,`<span class="pin"></span><span style="min-width:0"><span class="clip">${escapeHtml(v.title)}</span><small>v${v.id}　${v.date}</small></span>${icon('ChevronRight',15)}`,'','event'+(v.id===w.baseline?' base':''),16,'style="--ink:'+versionInk(v.id)+'"')).join('')||'<p>暂时没有历史版本</p>'}</div>
      <div class="shelf">${button('export','导出副本','Download','btn full')}</div>`}
    </section>`:'';
  const actions = viewing?button('leave-revision','返回当前','ArrowLeft'):button('sample','新建文件','Plus','btn')+saveControl(w);
  return `<div class="body"><div class="column content pad">
    ${heading(subfolder||w.name,null,tools()+actions)}
    ${viewing?`<div class="tip rev-banner">${icon('Lock',15)}<div class="clip">只读浏览　v${viewing.id} · ${escapeHtml(viewing.title)}</div>${button('page:history','查看版本历史','','link')}</div>`:''}
    ${subfolder?button('up',escapeHtml(w.name),'ArrowLeft','btn quiet file-up'):''}
    ${!shown.length?empty(query?'未找到文件':'这个工作区还是空的',query?'试试其他关键词。':'可直接用'+osTool()+'添加文件。',query?button('clear','清除搜索'):viewing?'':button('reveal','在'+osTool()+'中打开','FolderOpen')):grid?`<div class="grid">${contents}</div>`:
      `<div class="table"><div class="line head file"><span>名称</span><span>修改时间</span><span>大小</span><span>类型</span></div>${contents}</div>`}
    </div>${right}</div>${status(shown.length+' 个项目',viewing?'<span>历史版本 · 只读</span>':w.changed?'<span>当前改动尚未存为版本</span>':'')}`;
}
/* Forms, dialogs and local state. All paths shown here are examples. */
function toast(text) {
  const el=$('#toast');
  clearTimeout(toastId);
  el.innerHTML=icon('CircleCheck',17)+escapeHtml(text);
  el.hidden=false;
  toastId=setTimeout(()=>{el.hidden=true;},2600);
}
function closeDialog() {
  dialog.close();
  dialog.replaceChildren();
}
function invalid(text,target) {
  $('#error').textContent=text;
  if(target)$(target)?.focus();
}
function modal(title,body,commit='',callback=null,style='',extra='') {
  menu.hidden=true;
  $('#toast').hidden=true;
  dialog.className=extra;
  dialog.innerHTML=`<form id="form" autocomplete="off">
    <div class="dialog-title between"><h2 id="dialog-heading">${title}</h2>${tool('close','关闭','X',18)}</div>
    ${body}<div id="error" role="alert" class="error"></div>
    ${commit?`<div class="actions row">${button('close','取消','','btn')}
      <button type="submit" class="btn ${style==='danger'?'danger':'primary'}">${commit}</button></div>`:''}
  </form>`;
  dialog.setAttribute('aria-labelledby','dialog-heading');
  if(!dialog.open)dialog.showModal();
  const verify=$('#verify');
  if(verify){
    const confirm=dialog.querySelector('[type=submit]');
    confirm.disabled=true;
    verify.addEventListener('input',()=>{confirm.disabled=verify.value!==current()?.name;});
  }
  $('#form').onsubmit=e=>{e.preventDefault();if(callback)callback();};
  const first=dialog.querySelector('div:not([hidden]) > .field > input, textarea, #space-name, #disk-name, #verify, #export-name, #filename');
  const fieldToFocus=first||Array.from(dialog.querySelectorAll('input:not([type=checkbox])')).find(el=>el.offsetWidth);
  if(fieldToFocus){fieldToFocus.focus();fieldToFocus.select();}
  else dialog.querySelector('.ico')?.focus();
}
function finished(text) {
  closeDialog();
  render();
  if(text)toast(text);
}
function tip(text,mode='') {
  return `<div class="tip ${mode}">${icon(mode?'TriangleAlert':'Info',16)}<span>${text}</span></div>`;
}
function field(id,title,placeholder='',value='',suffix='') {
  return `<label for="${id}" class="lbl">${title}</label><div class="field">
    <input id="${id}" value="${escapeHtml(value)}" placeholder="${escapeHtml(placeholder)}" maxlength="128" spellcheck="false">${suffix?`<span>${suffix}</span>`:''}</div>`;
}
function checkbox(id,title,checked) {
  return `<label class="row"><input id="${id}" type="checkbox" ${checked?'checked':''}><span>${title}</span></label>`;
}
function summary(w) {
  return `<div class="dialog-preview">${folder(w)}<div class="flex"><b class="clip">${escapeHtml(w.name)}</b>
    <span>${bytes(w)} · ${total(w)} 个历史版本</span></div></div>`;
}
function validName(text,field,kind='工作区') {
  if(!text) {invalid('请输入'+kind+'名称。',field);return false;}
  if(/^[.]{1,2}$|[\\/\x00-\x1F]/.test(text) || (win && /[:*?"<>|]|[. ]$/.test(text))) {
    invalid('名称包含不支持的字符，请换一个名称。',field);return false;
  }
  if(new TextEncoder().encode(text).length>255){invalid('名称太长，请缩短到 255 字节以内。',field);return false;}
  return true;
}
function paintChoices() {
  return folderPaints.map(([title,,fill],i)=>button('paint:'+i,`<span style="background:${fill}"></span>`,'','',0,
    `aria-label="${title}" title="${title}" aria-pressed="${i===activePaint}"`)).join('');
}
function nextLetter() {
  const taken=volumes.flatMap(v=>[v.letter,...v.workspaces.map(w=>w.letter)]);
  return [...'PQRSTUVWXYZDEFGHIJKLMNO'].find(letter=>!taken.includes(letter)) || '';
}
function newSpace(name,tone,mount=false) {
  const w=workspace([name,0,0,'刚刚',tone,nextLetter(),false,[]]);
  w.tone=tone;
  if(!w.letter)w.drive=false;
  w.order=Date.now();
  spaces().unshift(w);
  activeId=w.id;
  query='';inspect=true;sortKey='';
  if(mount)showDesktop(w);
  return w;
}
function spaceDialog(edit=false) {
  const w=current();
  activePaint=edit?(w.paint||0):0;
  modal(edit?'重命名工作区':'新建工作区',`
    <div class="meta-hint">${icon('HardDrive',16)}${escapeHtml(volume().name)}.strata</div>
    <label class="lbl" for="space-name">工作区名称</label>
    <div class="field workspace-name"><div class="color-preview">${folder({tone:0,paint:activePaint})}</div>
      <input id="space-name" value="${edit?escapeHtml(w.name):''}" placeholder="例如，旅行摄影" maxlength="128" spellcheck="false"></div>
    <div class="lbl">工作区颜色</div><div class="folder-colors">${paintChoices()}</div>
    ${edit?tip('修改名称或颜色不会改变文件和历史版本。'):
      checkbox('connect-after','创建后打开文件夹',true)+'<p class="muted-note">工作区之间相互独立，默认保留最近 64 个版本。</p>'}`,
    edit?'保存更改':'创建工作区',()=>{
      const name=$('#space-name').value.trim();
      if(!validName(name,'#space-name'))return;
      if(spaces().some(other=>(!edit||other!==w)&&other.name===name))return invalid('这个卷中已有同名工作区。','#space-name');
      if(edit){
        w.name=name;w.paint=activePaint;
        query='';
        finished('工作区已更新');
      } else {
        const connect=$('#connect-after').checked;
        closeDialog();
        newSpace(name,0).paint=activePaint;
        navigate('home');
        if(connect)showDesktop(current());
        else toast('已创建「'+name+'」');
      }
    });
}
function driveArt() {
  return `<svg width="94" height="72" viewBox="0 0 94 72" aria-hidden="true">
    <defs>
      <linearGradient id="metal" x1="0" y1=".7" x2=".98" y2=".35"><stop stop-color="#a3b2cf"/><stop offset=".47" stop-color="#e0e8f5"/><stop offset="1" stop-color="#879aba"/></linearGradient>
      <linearGradient id="trim" x2="0" y2="1"><stop stop-color="#5b718f"/><stop offset="1" stop-color="#304259"/></linearGradient>
    </defs>
    <rect x="5" y="38" width="84" height="27" rx="10" fill="url(#trim)"/>
    <path d="M6 39L17 12Q19 6 26 6H68Q75 6 77 12L88 39Q92 51 79 51H15Q2 51 6 39Z" fill="url(#metal)" stroke="#c1cfe6"/>
    <path d="M18 57H48" stroke="#243248" stroke-width="3" stroke-linecap="round"/>
    <circle cx="76" cy="57" r="2" fill="#57f8bc"/>
    <image href="assets/pocket-folder.png" x="30" y="11" width="34" height="34"/>
  </svg>`;
}
const locationOptions = () => win?['D:\\PocketFolder','C:\\Users\\Lin\\Documents','E:\\项目资料']:['~/Documents/PocketFolder','~/Desktop','/Volumes/移动硬盘'];
function createVolume() {
  modal('新建存储卷',`<div class="volume-intro">${driveArt()}<div><h3>一个文件，多个独立工作区</h3><p>存储卷随内容增长，无需预先分配空间。</p></div></div>
    ${field('disk-name','存储卷名称','例如，设计项目','','.strata')}
    <label class="lbl" for="disk-location">保存位置</label>
    <div class="location">${icon('Folder',17)}${selector('disk-location',locationOptions(),locationOptions()[0],'保存位置')}</div>
    <div class="muted-note" id="free-hint">本机可用 190.4 GB</div>
    <hr style="margin-top:21px">
    ${checkbox('first','同时创建第一个工作区',true)}
    <div id="first-area">${field('first-name','工作区名称','例如，新项目','我的工作区')}
    </div>`,
    '创建存储卷',()=>{
      const name=$('#disk-name').value.trim().replace(/\.strata$/i,'');
      const folder=$('#disk-location').value;
      const first=$('#first').checked,child=$('#first-name').value.trim();
      if(!validName(name,'#disk-name','存储卷'))return;
      if(volumes.some(v=>v.name.toLowerCase()===name.toLowerCase()))return invalid('已添加同名的存储卷，请换一个名称。','#disk-name');
      if(first&&!validName(child,'#first-name'))return;
      closeDialog();remember();
      const letter=nextLetter();
      volumes.push({name,location:folder,workspaces:[],letter,mounted:false,drive:!!letter});
      volumeIndex=volumes.length-1;
      activeId=0;
      if(first)newSpace(child,0);
      navigate('home',false);
      toast('已创建「'+name+'.strata」');
    },'','disk-modal');
}
function openVolume() {
  const sample='旅行摄影';
  modal('打开已有卷',`<p>选择一个已有的 .strata 文件。重复打开时会切换到已添加的卷。</p>
    <div class="open-list">${volumes.map((v,i)=>button('open:'+i,
      `<span class="clip">${escapeHtml(v.name)}.strata</span><small>${v.closed?'已关闭':'已添加'}</small>`,'HardDrive','stretch')).join('')}
      ${volumes.some(v=>v.name===sample)?'':button('demo-volume',sample+'.strata<small>示例文件</small>','HardDrive','stretch')}</div>
    ${tip('原型仅演示打开流程，不读取电脑上的文件。')}`);
}
function volumeDetails() {
  const v=volume(),dir=v.location||locationOptions()[0];
  modal('存储卷详情',`<div class="volume-intro">${driveArt()}<div class="flex"><h3 class="clip">${escapeHtml(v.name)}.strata</h3><p>${v.workspaces.length} 个工作区 · ${mountedCount()} 个挂载点</p></div></div>
    <div class="lbl">存储卷文件</div><div class="path-label">${escapeHtml(dir+(win?'\\':'/')+v.name+'.strata')}</div>
    <div class="lbl">桌面文件夹</div><p>${v.mounted?escapeHtml(rootPath()):'未连接'}</p>
    <hr style="margin:21px 0 17px">
    <div class="cols">${button(v.mounted?'unmount:0':'mount:0',v.mounted?'断开桌面连接':'在桌面显示','HardDrive')+button('close-volume','关闭存储卷','Power')}</div>`);
}
function confirmDelete(w) {
  if(volume().mounted){
    modal('请先断开桌面连接',summary(w)+tip('请关闭其他应用正在编辑的文件。断开连接会保留所有文件和版本。'),'断开连接',()=>{volume().mounted=false;closeDialog();render();confirmDelete(w);});
    return;
  }
  modal('永久删除工作区？',summary(w)+tip('所有文件和 '+total(w)+' 个历史版本将一起删除。存储卷中的其他工作区不受影响。此操作无法撤销。','critical')+
    field('verify','输入「'+escapeHtml(w.name)+'」确认删除','工作区名称'),
    '永久删除',()=>{
      if($('#verify').value!==w.name)return invalid('名称不一致，未删除工作区。','#verify');
      const index=spaces().indexOf(w);
      if(index<0||volume().mounted)return invalid('工作区状态已变化，请重新检查。');
      spaces().splice(index,1);
      activeId=spaces()[Math.max(0,index-1)]?.id||0;
      query='';viewing=null;page='home';
      finished('已删除「'+w.name+'」');
    },'danger');
}
const totalSpaces = () => spaces().length;
function showDesktop(w) {
  volume().mounted=true;
  render();
  toast('已显示在桌面 · '+(w?mountPath(w):rootPath()));
}
function unmount() {
  function confirm(){
    volume().mounted=false;
    finished('已断开桌面连接，文件和版本仍保留');
  }
  if(!options.confirm){confirm();return;}
  modal('断开桌面连接？','<p>请先关闭正在编辑的文件。「'+escapeHtml(volume().name)+'」将从桌面消失，文件和版本都会保留。</p>','断开连接',confirm);
}
function reveal(w) {
  if(!volume().mounted)return showDesktop(w);
  toast('在'+osTool()+'中打开 · '+(w?mountPath(w):rootPath()));
}
function saveRevision(w,title,note='') {
  const v={id:w.next++,date:'刚刚',title,note,entries:w.entries.slice()};
  v.sourceId=w.restoreSource; delete w.restoreSource;
  w.versions.unshift(v);w.versions.length=Math.min(w.limit,total(w));w.changed=false;
  revision=v.id;w.baseline=v.id;
}
function saveDialog(w,all=false) {
  const targets=all?spaces().filter(s=>s.changed):[w].filter(s=>s?.changed);
  if(!targets.length){toast('当前没有新改动');return;}
  const pruned=targets.filter(s=>total(s)>=s.limit);
  const subject=all?`<div class="meta-hint">${icon('Layers3',20)}${escapeHtml(volume().name)} · ${targets.length} 个工作区有改动</div>`:summary(w);
  const scope=all?'仅保存当前盘中有改动的工作区，使用同一份日志。':'保存整个工作区的当前状态。';
  const warning=all?`${pruned.length} 个工作区已达上限，保存后各移除一个最早版本。`:`已达到保留上限，本次保存会移除最早的 v${w.versions.at(-1)?.id}。`;
  modal(all?'保存全部版本':'保存工作区版本',subject+
    '<label class="lbl between" for="note">版本日志（选填）<span id="log-count">0 / 2048</span></label><textarea id="note" rows="5" placeholder="记录这次修改的内容…"></textarea>'+
    (pruned.length?tip(warning,'warn'):`<p class="muted-note">${scope}</p>`),
    all?'保存全部版本':'保存版本',()=>{
      const log=$('#note').value;
      if([...log].length>2048)return;
      const title=log.trim().split(/\\r?\\n/)[0]||'已保存';
      for(const target of targets)saveRevision(target,title,log);
      if(all)revision=current()?.baseline;
      else query='';
      finished(all?`已保存 ${targets.length} 个工作区`:'已保存版本 v'+revision);
    });
}
function restoreDialog(w,v) {
  if(!v)return;
  const protect=w.changed&&w.before;
  if(protect&&total(w)>=w.limit){
    modal('请先提高版本上限',tip('恢复前需要为当前改动留一个备份位置。请先提高版本保留上限。','warn'),
      '调整上限',()=>{closeDialog();settingsTab='workspace';navigate('settings');});
    return;
  }
  if(volume().mounted&&!w.before){
    modal('断开桌面连接并继续？',summary(w)+tip('请先关闭正在使用的文件。断开后可以继续确认恢复。'),'断开并继续',()=>{volume().mounted=false;closeDialog();render();restoreDialog(w,v);});
    return;
  }
  modal('恢复整个工作区？',summary(w)+`<p>「${escapeHtml(w.name)}」的所有文件将恢复到 <strong>v${v.id} · ${escapeHtml(v.title)}</strong>。其他工作区不受影响。</p>`+
    (volume().mounted?'<p>请先关闭文件。整盘将暂时断开，恢复后自动重连。</p>':'')+
    (w.changed?tip(protect?'恢复前会先保存当前改动，之后可以再切回来。':'当前未存为版本的修改将丢失。',protect?'':'warn'):''),
    '确认恢复',()=>{
      if(protect)saveRevision(w,'恢复至 v'+v.id+' 前的版本');
      w.restoreSource=v.id;
      w.entries=v.entries.slice();w.date='刚刚';w.order=Date.now();w.changed=false;w.baseline=v.id;
      revision=v.id;
      finished('已恢复至 v'+v.id+' · '+v.title);
    });
}
function updateLimit(w,target) {
  if(!Number.isSafeInteger(target)||target<1||target>2147483647) {
    render();toast('请输入大于零的有效版本上限');return;
  }
  function applyLimit(){
    w.limit=target;
    w.versions.length=Math.min(target,total(w));
    if(dialog.open)closeDialog();
    render();
  }
  if(total(w)<=target){applyLimit();return;}
  $('#limit').value=w.limit;
  modal('减少版本保留数量？',summary(w)+tip('仅保留最近 '+target+' 个版本，较早的 '+(total(w)-target)+' 个版本将被移除。此操作无法撤销。','critical'),
    '仅保留 '+target+' 个',applyLimit,'danger');
}
function previewFile(f,v) {
  if(!f)return;
  if(f[4]==='Folder'){subfolder=f[0];query='';fileIndex=0;render();return;}
  const body=f[6]!==undefined?`<pre class="user-document">${escapeHtml(f[6])}</pre>`:f[5]?`<img class="hero-photo" src="${f[5]}" alt="${escapeHtml(f[0])}">`:
    `<div class="doc-preview">${icon(f[4],52)}<p>${f[1]} 文件</p></div>`;
  modal(escapeHtml(f[0]),body+`<div class="summary">${f[2]}　·　${v?'只读版本 v'+v.id+' · '+v.date:'当前工作区'}</div>`,
    '导出副本',()=>exportFile(f,v),'',f[5]?'image-dialog':'');
}
function exportFile(file,version) {
  if(!file)return;
  const suffix=version?' - v'+version.id:' - 副本';
  const name=file[0].replace(/\.[^.]+$/,suffix+'$&');
  modal('导出文件副本',`<p>保存独立副本，不会替换工作区当前文件。</p>
    ${field('export-name','文件名称','',name)}
    <label class="lbl" for="export-path">保存到</label>
    ${selector('export-path',['下载','桌面','文档'],'下载','导出目录')}
    ${tip('演示导出流程，不会实际写入磁盘。')}`,'模拟导出',()=>{
      if(validName($('#export-name').value,'#export-name','文件'))finished('导出预览完成');
    });
}
function fileHistory(w,f) {
  if(!f)return;
  modal('版本历史',`<p>${escapeHtml(f[0])}</p><div class="open-list file-graph">${w.versions.filter(v=>v.entries.some(e=>e[0]===f[0])).map(v=>
    button('past-file:'+v.id,`<span class="clip">v${v.id}　${escapeHtml(v.title)}</span><small>${v.date}</small>`,'','stretch',16,'style="--ink:'+versionInk(v.id)+'"')).join('')||'<p>没有对应的历史记录。</p>'}</div>
    ${tip('沿用「'+escapeHtml(w.name)+'」的版本号。点选预览，导出副本不会改变当前文件。')}`);
}
function help() {
  modal('时光小口袋',`<p>双击工作区打开文件夹。点「保存版本」留下记录，在版本历史中找回文件。</p>
    <div class="help-row">${icon('FolderPlus',18)}<span>单击查看工作区详情，双击浏览文件。右键打开管理菜单。</span></div>
    <div class="help-row">${icon('HardDrive',18)}<span>点击「在桌面显示」，整个盘的工作区会出现在同一个文件夹。</span></div>
    <div class="help-row">${icon('History',18)}<span>保存版本后可浏览旧文件，单独导出副本或恢复整个工作区。</span></div>
    <hr><div class="lbl">桌面预览</div>
    <div class="cols">${['macOS','Windows'].map((name,i)=>button('system:'+i,name,win===!!i?'Check':'Monitor','btn '+(win===!!i?'primary':''))).join('')}</div>
    <p class="muted-note">这是离线交互原型，不会访问实际磁盘。刷新会重置所有演示数据。</p>`);
}
function showMenu(anchor,items,position) {
  if(dialog.open)closeDialog();
  menu.innerHTML=items.map(item=>{
    if(!item)return '<hr>';
    const [action,title,glyph,extra='',style='']=item;
    return button(action,title+(extra?`<span class="key">${extra}</span>`:''),glyph,style,16,'role="menuitem"');
  }).join('');
  const rect=anchor.getBoundingClientRect();
  menu.hidden=false;
  const x=position?.x??rect.left,y=position?.y??(rect.bottom+5);
  const top=y+menu.offsetHeight<innerHeight-10?y:(position?.y??rect.top)-menu.offsetHeight-5;
  menu.style.left=Math.max(8,Math.min(x,innerWidth-menu.offsetWidth-12))+'px';
  menu.style.top=Math.max(8,Math.min(top,innerHeight-menu.offsetHeight-8))+'px';
  menu.querySelector('button')?.focus({preventScroll:true});
}
function more(w,anchor,position) {
  activeId=w.id;
  const rect=anchor.getBoundingClientRect();
  const savedPos=$('.content')?.scrollTop||0;
  render();
  if($('.content'))$('.content').scrollTop=savedPos;
  const replacement=host.querySelector(`[data-do="more:${w.id}"]`);
  showMenu(replacement||{getBoundingClientRect:()=>rect},[
    ['files','浏览文件','FolderOpen','↵'],['reveal','打开桌面文件夹','FolderOpen'],
    ['rename','重命名','Pencil','F2'],
    null,['save','保存版本','CirclePlus'],['page:history','版本历史','History'],null,
    ['settings-w','工作区设置','Settings2'],null,
    ['delete','删除工作区…','Trash2','','red']
  ],position);
}
function viewState() {
  return {page,volumeIndex,activeId,revision,viewing:viewing?.id,subfolder,fileIndex,settingsTab,query};
}
function remember() {
  navStack.push(viewState());forwardStack=[];
}
function navigate(next,save=true) {
  if(save&&page!==next)remember();
  page=next;query='';viewing=null;subfolder='';
  if(page==='files'){fileIndex=current()?.entries.length>3?3:0;inspect=true;}
  if(page==='history' && !current()?.versions.some(v=>v.id===revision))revision=current()?.versions[0]?.id;
  render();
}
function travel(back) {
  const from=back?navStack:forwardStack;
  let target;
  while(from.length){
    const t=from.pop(),v=volumes[t.volumeIndex];
    if(v&&!v.closed&&(!['files','history'].includes(t.page)||v.workspaces.some(w=>w.id===t.activeId))){
      target=t;break;
    }
  }
  if(!target){if(back)navigate('home',false);return;}
  (back?forwardStack:navStack).push(viewState());
  ({page,volumeIndex,activeId,revision,subfolder,fileIndex,settingsTab,query}=target);
  if(current()?.id!==activeId)activeId=current()?.id||0;
  viewing=current()?.versions.find(v=>v.id===target.viewing)||null;
  if(target.viewing&&!viewing){subfolder='';page='history';}
  render();
}
function openDisk(index) {
  if(dialog.open)closeDialog();
  if(volumeIndex!==index)remember();
  volumeIndex=index;volume().closed=false;activeId=spaces()[0]?.id||0;
  revision=current()?.versions[0]?.id;
  navigate('home',false);
}
function switchSystem(useWin) {
  if(dialog.open)closeDialog();
  if(win===useWin)return;
  // Preserve each platform's own mount targets when switching mock environments.
  for(const obj of volumes.flatMap(v=>[v,...v.workspaces])){
    obj[win?'winPath':'macPath']=obj.folder;
    obj.folder=obj[useWin?'winPath':'macPath']||'';
  }
  win=useWin;render();toast('已切换至 '+(win?'Windows':'macOS')+' 预览');
}
function diskMenu(el) {
  showMenu(el,[
    ['volume-info','存储卷详情','Info'],
    [volume().mounted?'unmount:0':'mount:0',volume().mounted?'断开桌面连接':'在桌面显示','HardDrive'],
    ['close-volume','关闭当前卷','Power'],null,
    ['new-volume','新建存储卷','Plus'],['open-volume','打开已有卷…','FolderOpen']
  ]);
}
function closeVolume() {
  if(mountedCount()){
    modal('存储卷仍在使用',tip('请先断开桌面连接。断开连接不会删除文件或历史版本。','warn'),'桌面文件夹',()=>{closeDialog();navigate('mount');});
    return;
  }
  modal('关闭存储卷？','<p>「'+escapeHtml(volume().name)+'」会从侧栏移除，原文件保留在保存位置。之后可以从「打开已有卷」重新添加。</p>','关闭存储卷',()=>{
    volume().closed=true;closeDialog();
    const next=volumes.findIndex(v=>!v.closed);
    if(next>=0)openDisk(next);else{page='home';render();}
  });
}
function dispatch(command,el) {
  const [action,arg]=command.split(':'),num=Number(arg);
  const w=current(),item=arg===undefined?w:num===0?null:spaces().find(s=>s.id===num);
  const v=w?.versions.find(r=>r.id===revision);
  const file=()=>getFiles()[fileIndex];
  const needed=['rename','delete','files','save','browse-version','preview','export','sample','file-history','restore'];
  if(!w&&needed.includes(action))return;
  switch(action) {
    case 'activate':activateDialog();break;
    case 'run-check':checkDialog();break;
    case 'check-reset':
      volume().report=false;
      if(volume().resumeDesktop)volume().mounted=true;
      volume().resumeDesktop=false;
      navigate('home');
      break;
    case 'close': closeDialog();break;
    case 'page':
      if(arg==='history'&&page!=='history')revision=w?.versions[0]?.id;
      if(arg==='settings')settingsTab=w?'workspace':'general';
      navigate(arg);break;
    case 'storage': settingsTab='storage';navigate('settings');break;
    case 'settings-w':settingsTab='workspace';navigate('settings');break;
    case 'tab':settingsTab=arg;render();break;
    case 'toggle': {
      const obj=arg==='maintenance'?volume():(w&&arg in w)?w:options;
      if(arg==='maintenance'&&obj[arg]===undefined)obj[arg]=true;
      obj[arg]=!obj[arg];render();break;
    }
    case 'maintain':
      if(volume().running){toast('此卷正在整理，无需重复提交');break;}
      {
        const disk=volume();disk.running=true;render();
        toast('已在后台开始分批整理「'+disk.name+'」');
        setTimeout(()=>{disk.running=false;if(volume()===disk&&page==='settings')render();toast('「'+disk.name+'」本轮整理完成（演示）');},3500);
      }break;
    case 'adjust':updateLimit(w,w.limit+num);break;
    case 'add-volume':
      showMenu(el,[['new-volume','新建存储卷','Plus'],['open-volume','打开已有卷…','FolderOpen']]);break;
    case 'volume-help':
      modal('存储卷是什么？',`<div class="volume-intro">${driveArt()}<div><h3>一个 .strata 文件就是一个卷</h3><p>可以同时打开多个卷，每个卷各自保存文件和历史。</p></div></div><p>选择左侧的存储卷就能看到它的工作区。打开后，在${osTool()}中出现对应入口。关闭存储卷会保留原文件。</p>`,'新建存储卷',createVolume);
      break;
    case 'new-volume':createVolume();break;
    case 'welcome-settings':
      modal('设置',`<div class="lbl">语言</div>${selector('first-language',['跟随系统','简体中文','English'],options.language||'跟随系统','语言')}`,
        '完成',()=>{options.language=$('#first-language').value;closeDialog();});break;
    case 'open-volume':openVolume();break;
    case 'volume-info':volumeDetails();break;
    case 'close-volume':closeVolume();break;
    case 'demo-volume':
      volumes.push({name:'旅行摄影',workspaces:[workspace(['海边假期',4.8,5,'12 月 12 日',0,nextLetter(),false,['海岸线定稿']])],letter:'X',mounted:false});
      openDisk(volumes.length-1);break;
    case 'open':openDisk(num);break;
    case 'disk':if(num===volumeIndex)diskMenu(el);else openDisk(num);break;
    case 'disk-menu':diskMenu(el);break;
    case 'choose':
      showMenu(el,spaces().map(s=>['choose-id:'+s.id,folder(s)+`<span class="clip">${escapeHtml(s.name)}</span>`,'',s.id===activeId?'✓':'']));break;
    case 'choose-id':activeId=num;query='';revision=current()?.versions[0]?.id;render();break;
    case 'app-menu':showMenu(el,[
      ['about','关于时光小口袋','Info'],['help','使用帮助','CircleHelp'],null,
      ['system:0','macOS 预览','Laptop',win?'':'✓'],['system:1','Windows 预览','Monitor',win?'✓':'']]);break;
    case 'about':settingsTab='about';navigate('settings');break;
    case 'system':switchSystem(!!num);break;
    case 'help':help();break;
    case 'more':more(item,el);break;
    case 'fold':compact=!compact;updatePanes();break;
    case 'inspect':inspect=!inspect;updatePanes();break;
    case 'back':travel(true);break;
    case 'home':navigate('home');break;
    case 'forward':travel(false);break;
    case 'list':case 'grid':grid=action==='grid';render();break;
    case 'sort':
      ascending=sortKey===arg?!ascending:(arg==='date'&&!sortKey)||arg==='name';
      sortKey=arg;render();break;
    case 'clear':query='';render();break;
    case 'select':if(activeId!==num){activeId=num;refreshSelection('data-id',num);}break;
    case 'add':spaceDialog();break;
    case 'paint':
      activePaint=num;
      $('.folder-colors').innerHTML=paintChoices();
      $('.color-preview').innerHTML=folder({tone:0,paint:activePaint});
      break;
    case 'rename':spaceDialog(true);break;
    case 'delete':confirmDelete(w);break;
    case 'save':saveDialog(w);break;
    case 'save-all':saveDialog(w,true);break;
    case 'mount':reveal(null);break;
    case 'unmount':unmount(item);break;
    case 'reveal':reveal(item);break;
    case 'files':case 'leave-revision':navigate('files');break;
    case 'file':fileIndex=num;inspect=true;refreshSelection('data-file',num);break;
    case 'preview':if(arg!==undefined)fileIndex=num;previewFile(file(),viewing);break;
    case 'up':subfolder='';fileIndex=0;render();break;
    case 'export':exportFile(file(),viewing);break;
    case 'sample': {
      if(viewing)return;
      modal('新建文本文件',field('filename','文件名','文件名','项目笔记.md')+
        '<label class="lbl" for="contents">文件内容</label><textarea id="contents" placeholder="写下项目笔记…" rows="5"></textarea><p class="muted-note">文件仅用于原型演示，刷新后会清空。</p>','新建文件',()=>{
        const name=$('#filename').value.trim(),body=$('#contents').value;
        if(!validName(name,'#filename','文件'))return;
        if(w.entries.some(f=>f[0]===name))return invalid('文件已存在，请更换名称。','#filename');
        w.entries.unshift([name,'文档',new TextEncoder().encode(body).length+' B','刚刚','NotebookPen','',body]);
        w.date='刚刚';w.changed=true;w.order=Date.now();
        subfolder='';query='';fileIndex=0;finished('已新建文件，可以保存新版本');
      });break;
    }
    case 'file-history':fileHistory(w,file());break;
    case 'past-file': {
      const record=w.versions.find(r=>r.id===num);
      previewFile(record.entries.find(f=>f[0]===file()?.[0]),record);break;
    }
    case 'revision':navigate('history');revision=num;render();break;
    case 'pick':pickVersion(num);break;
    case 'change-file':previewChange(w,v,num);break;
    case 'revision-image':previewFile(v.entries.find(f=>f[5]),v);break;
    case 'folder-timeline':activeId=num;query='';revision=current()?.versions[0]?.id;render();break;
    case 'restore':restoreDialog(w,v);break;
    case 'browse-version':
      if(!v)break;
      remember();page='files';viewing=v;fileIndex=v.entries.length>3?3:0;subfolder='';inspect=true;query='';render();break;
  }
}
// Keep the row in place, including focus and double-click targets, while updating the inspector.
function refreshSelection(attr,id) {
  const side=$('.inspector');
  if(!side&&attr!=='data-id'){render();return;}
  for(const row of host.querySelectorAll('['+attr+']'))row.classList.toggle('selected',row.getAttribute(attr)===String(id));
  if(attr==='data-id'){if(side)side.outerHTML=inspector(current());updatePanes();return;}
  const template=document.createElement('template');
  template.innerHTML=filePage();
  side.replaceWith(template.content.querySelector('.inspector'));
  updatePanes();
}
document.addEventListener('click',e=>{
  const el=e.target.closest('[data-do]');
  if(!el)return;
  const action=el.dataset.do;
  if(!menu.hidden)menu.hidden=true;
  if(e.detail===2 && (el.hasAttribute('data-id')||el.hasAttribute('data-file'))){
    dispatch(el.hasAttribute('data-id')?'files':'preview',el);return;
  }
  dispatch(action,el);
});
document.addEventListener('pointerdown',e=>{
  if(!menu.contains(e.target))menu.hidden=true;
});
host.addEventListener('contextmenu',e=>{
  const row=e.target.closest('[data-id]');
  if(!row||dialog.open)return;
  e.preventDefault();
  more(spaces().find(w=>w.id===Number(row.dataset.id)),row,{x:e.clientX,y:e.clientY});
});
document.addEventListener('change',e=>{
  const input=e.target;
  switch(input.id){
    case 'limit':updateLimit(current(),Number(input.value));break;
    case 'os':switchSystem(input.value==='Windows');break;
    case 'cache':case 'metadata':volume()[input.id]=input.value;toast('已更新缓存设置');break;
    case 'first':$('#first-area').hidden=!input.checked;break;
    case 'disk-location':$('#free-hint').textContent=input.selectedIndex===2?'示例磁盘可用 422.8 GB':'本机可用 190.4 GB';break;
  }
});
dialog.addEventListener('cancel',()=>{dialog.replaceChildren();});
function search(input){
  if(!input)return;
  const pos=input.selectionStart;
  query=input.value;render();
  const el=$('#search');
  el.focus();el.setSelectionRange(pos,pos);
}
let composing=false;
host.addEventListener('compositionstart',()=>{composing=true;});
host.addEventListener('compositionend',e=>{composing=false;if(e.target.id==='search')search(e.target);});
document.addEventListener('input',e=>{
  if(e.target.id==='first-title'){
    e.target.removeAttribute('aria-invalid');
    $('#first-hint').textContent='下一步选择 .strata 文件的保存位置。';
    return;
  }
  if(e.target.id==='search'&&!composing&&e.target.isConnected)search(e.target);
  if(dialog.open)$('#error').textContent='';
  if(e.target.id==='note'){
    const count=[...e.target.value].length;
    $('#log-count').textContent=count+' / 2048';
    $('#form [type=submit]').disabled=count>2048;
    if(count>2048)$('#error').textContent='版本日志最多 2048 个字，请精简后保存。';
  }
});
document.addEventListener('keydown',e=>{
  if(e.isComposing||composing)return;
  if(dialog.open)return;
  if(e.key==='Escape'){
    if(!menu.hidden){menu.hidden=true;return;}
    if(query){query='';render();return;}
    if(e.target.id==='search'){e.target.blur();return;}
    if(page!=='home')travel(true);
    return;
  }
  const command=e.metaKey||e.ctrlKey;
  if(command&&e.code==='KeyS'&&['home','history','files'].includes(page)&&menu.hidden){
    e.preventDefault();
    if(!e.target.matches('input,textarea,select')) $('.btn[data-do="save"]:not(:disabled)')?.click();
    return;
  }
  if(command&&e.code==='KeyF'&&$('#search')){e.preventDefault();$('#search').focus();$('#search').select();return;}
  if(command&&e.code==='KeyI'&&['home','files'].includes(page)){e.preventDefault();dispatch('inspect');return;}
  if(command&&['Digit1','Digit2'].includes(e.code)&&page==='home'){e.preventDefault();dispatch(e.code==='Digit1'?'grid':'list');return;}
  if(command&&e.code==='KeyB'){e.preventDefault();dispatch('fold');return;}
  if(command&&['BracketLeft','BracketRight'].includes(e.code)){e.preventDefault();travel(e.code==='BracketLeft');return;}
  if(page==='history' && menu.hidden && timelineKey(e))return;
  if(e.target.matches('input,textarea,select')&&!(e.target.id==='search'&&page==='home'&&['Enter','ArrowDown','ArrowUp'].includes(e.key))) {
    if(e.key==='Enter'&&e.target.id==='limit'){e.preventDefault();e.target.blur();}
    return;
  }
  if(!menu.hidden){
    if(['ArrowDown','ArrowUp'].includes(e.key)){
      e.preventDefault();const items=Array.from(menu.querySelectorAll('button'));
      items[(items.indexOf(document.activeElement)+(e.key==='ArrowDown'?1:-1)+items.length)%items.length].focus();
    }
    return;
  }
  if(e.altKey&&e.code==='KeyP'){e.preventDefault();switchSystem(!win);return;}
  if((e.metaKey||e.ctrlKey)&&e.code==='Comma'){e.preventDefault();navigate('settings');return;}
  if((e.metaKey||e.ctrlKey)&&e.shiftKey&&e.code==='KeyN'&&!volume().closed){e.preventDefault();spaceDialog();return;}
  if(e.target.closest('button')||volume().closed)return;
  if(page==='home'&&current()&&host.querySelector('[data-id]')){
    if(e.key==='F2')spaceDialog(true);
    if(e.key==='Enter'){e.preventDefault();navigate('files');return;}
    if(e.key==='Delete')confirmDelete(current());
  } else if(page==='files'&&(e.key==='Enter'||e.key===' ')){
    e.preventDefault();previewFile(getFiles()[fileIndex],viewing);
  }
  if(['ArrowUp','ArrowDown'].includes(e.key)){
    const rows=Array.from(host.querySelectorAll('[data-id],[data-file],.hist-row'));
    if(!rows.length)return;
    e.preventDefault();
    const index=rows.findIndex(r=>r.classList.contains('selected')||r.classList.contains('chosen'));
    const row=rows[Math.max(0,Math.min(rows.length-1,index+(e.key==='ArrowDown'?1:-1)))];
    row.click();
    host.querySelector(`[data-do="${row.dataset.do}"]`)?.scrollIntoView({block:'nearest'});
  }
});
function welcome(){
  return `<div class="welcome column">
    ${win?'':'<div class="lights"><i></i><i></i><i></i></div>'}
    ${button('welcome-settings','设置','Settings','link welcome-settings')}
    <img src="assets/pocket-folder.png" width="82" height="82" alt=""><h1>时光小口袋</h1>
    <p>文件和历史版本保存在同一个 .strata 文件中。</p>
    <form class="first-use" id="first-use" novalidate>
      <label for="first-title">工作区名称</label>
      <input id="first-title" required placeholder="例如，设计项目" aria-describedby="first-hint">
      <button type="submit" class="btn primary">${icon('FolderPlus')}新建工作区</button>
      ${button('open-volume','打开 .strata 文件','FolderOpen')}
      <small id="first-hint" role="status">下一步选择 .strata 文件的保存位置。</small>
    </form>
  </div>`;
}
host.addEventListener('submit',e=>{
  if(e.target.id!=='first-use')return;
  e.preventDefault();
  const input=$('#first-title'),name=input.value;
  const hint=$('#first-hint');
  if(!name.trim() || /^[.]{1,2}$|[\\/\x00-\x1F]/.test(name) || (win && /[:*?"<>|]|[. ]$/.test(name)) ||
      new TextEncoder().encode(name).length>248){
    hint.textContent='请输入有效的工作区名称。';
    input.setAttribute('aria-invalid','true');input.focus();return;
  }
  modal('选择保存位置',`<p class="clip">${escapeHtml(name)}.strata</p>
    <div class="location">${icon('Folder',17)}${selector('disk-location',locationOptions(),locationOptions()[0],'保存位置')}</div>`,
    '选择',()=>{
      const folder=$('#disk-location').value;
      if(volumes.some(v=>v.name.toLowerCase()===name.toLowerCase()&&(v.location||locationOptions()[0])===folder)){
        invalid('该位置已有同名文件。请更换名称或保存位置。','#disk-location');return;
      }
      closeDialog();
      const letter=nextLetter();
      volumes.push({name,location:folder,workspaces:[],letter,mounted:false,drive:!!letter});
      volumeIndex=volumes.length-1;
      newSpace(name,0);page='home';showDesktop(current());
    });
});
if(args.has('connected'))volume().mounted=true;
if(args.has('grid'))grid=true;
if(args.get('view')==='welcome')volumes.forEach(v=>v.closed=true);
render();
// Visual-only counterparts of the native disk and license windows.
function plansPage(){
  return `<div class="settings-scroll content"><div class="settings-wrap release">
    ${heading('版本与激活',null,'')}
    <div class="plan-hero"><img src="assets/pocket-folder.png" alt="">
      <div><h2>时光小口袋 <span>Free</span></h2><p>当前版本可使用全部功能。Plus 和 Pro 均为一次买断。</p></div>
      ${button('activate','输入激活码','LockKeyhole','btn primary')}</div>
    <h3>选择版本</h3>
    <div class="plan-list">${[['Free','免费','', 'Folder'],['Plus','¥65','US$9.90','Layers3'],['Pro','¥180','US$29.90','Sparkles']].map(([plan,cny,usd,sym],i)=>`
    <div class="tier"><div class="plan-mark">${icon(sym,22)}</div><div><b>${plan}</b><small>${i?'一次买断':'免费使用'}</small></div>
    <div class="price">${cny}${usd?`<span> / </span><em>${usd}</em>`:''}</div>
    ${i?button('store','前往购买','ArrowUpRight','btn',15,'disabled title="购买地址尚未配置"'):'<span class="current-tier">'+icon('Check',16)+'当前版本</span>'}</div>`).join('')}</div>
    <p class="footnote">购买链接尚未配置。</p>
  </div></div>`;
}
function activateDialog(){
  modal('激活时光小口袋',`<p class="muted-note">粘贴购买后收到的完整激活码。验证成功后将自动识别 Plus 或 Pro。</p>
    <label class="lbl" for="serial">激活码</label><textarea rows="5" id="serial" spellcheck="false" placeholder="在此粘贴激活码"></textarea>`,'激活',()=>{
      $('#error').textContent='设计预览不验证真实激活码。请在桌面应用内激活。';
    });
}
function doctorPage(){
  const v=volume(), complete=v.report;
  return `<div class="settings-scroll content"><div class="settings-wrap release">
    ${heading('存储盘体检',null,button('disk-menu',escapeHtml(v.name)+icon('ChevronDown',14),'HardDrive'))}
    <div class="health-hero ${complete?'ok':''}"><div class="check-symbol">${icon(complete?'ShieldCheck':'Scan',42)}</div>
    <div><h2>${complete?'体检已完成':'检查存储盘完整性'}</h2>
    <p>${complete?'未发现受损记录。重新打开存储盘后即可继续使用。':v.mounted?'体检期间，桌面文件夹将暂时断开。请先保存并关闭打开的文件。':'只读检查工作区、历史版本和文件内容。体检期间存储盘将离线。'}</p></div>
    ${complete?button('check-reset',v.resumeDesktop?'重新打开并连接':'重新打开','HardDrive','btn primary'):button('run-check','开始体检','ShieldCheck','btn primary')}</div>
    <h3>${complete?'体检报告 · 演示数据':'检查项目'}</h3>
    <div class="plan-list">${[['LayoutList','工作区目录','核对目录、文件属性和索引','7 个工作区'],['History','版本记录','核对历史版本和关联记录','96 个版本'],['FileText','文件内容','校验数据块和引用关系','114.1 GB 已校验'],['Database','空间回收','统计可复用的空间，不主动清理','1.8 GB 可复用']].map(([sym,title,note,result])=>
      `<div class="tier health-row">${icon(sym,21)}<div><b>${title}</b><small>${note}</small></div><span class="grow"></span><span class="${complete?'current-tier':''}">${complete?icon('CircleCheck',16)+result:'等待检查'}</span></div>`).join('')}</div>
  </div></div>`;
}
function checkDialog(){
  const v=volume(), connected=v.mounted;
  const note=connected
    ? '请先保存并关闭「'+escapeHtml(v.name)+'」中打开的文件。体检只读取数据，不会修复或删除文件。完成后点「重新打开并连接」即可恢复桌面文件夹。'
    : '将关闭「'+escapeHtml(v.name)+'」并只读检查文件与历史版本。不会自动修复或删除文件。';
  modal(connected?'暂时断开并体检':'开始离线体检',tip(note),connected?'断开并体检':'开始体检',()=>{
    v.resumeDesktop=connected;
    v.mounted=false;
    v.report=true;finished('体检预览已完成');
  });
}
function fileTypesPage(){
  const kinds=[['text','文档'],['pdf','PDF'],['sheet','表格'],['slides','演示文稿'],['photo','图像'],['film','视频'],['audio','音频'],['source','代码'],['archive','压缩包'],['file','无扩展名'],['unknown','未知类型'],['missing','文件缺失']];
  return `<div class="settings-scroll content"><div class="settings-wrap release">${heading('文件图标',null,button('files','打开工作区','FolderOpen'))}
    <div class="type-board">${kinds.map(([key,title])=>`<div><img src="assets/files/${key}.svg" alt="">${title}</div>`).join('')}</div>
    <h3>工作区</h3><div class="type-folders">${folderPaints.map((_,paint)=>folder({tone:0,paint})).join('')}</div>
  </div></div>`;
}
function trayPreview(){
  return `<div class="tray-preview"><div class="tray-pin">${icon('HardDrive',23)}<i></i></div><div class="tray-menu">
    ${button('home','打开主窗口','PanelsTopLeft') }<hr>
    ${volume().mounted?button('reveal:0','打开桌面文件夹','FolderOpen'):''}
    ${volume().mounted?'':button('mount:0','在桌面显示','FolderOpen')}<hr>${button('home','退出时光小口袋','Power')}
  </div></div>`;
}
// Track each independent viewport, including the dialog and the two side panes.
const scrollTimers=new WeakMap();
document.addEventListener('scroll',event=>{
  const el=event.target;
  if(!(el instanceof HTMLElement))return;
  el.classList.add('scrolling');
  clearTimeout(scrollTimers.get(el));
  scrollTimers.set(el,setTimeout(()=>{
    el.classList.remove('scrolling');
    scrollTimers.delete(el);
  },460));
},{capture:true,passive:true});
