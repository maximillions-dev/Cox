'use strict';
const $ = id => document.getElementById(id);
const source = $('code'), stdin = $('stdin'), args = $('args'), sample = $('sample'), mode = $('mode');
const actions = [...document.querySelectorAll('[data-action]')];
const drafts = samples.map(x => ({...x}));
let terminal = "";
let index = 0, active = 'run', task, timer, messageTimer, errorLine = 0;
const runner = URL.createObjectURL(new Blob([engine, `
self.onmessage = async event => {
  try { self.postMessage(await coxRun(event.data)) }
  catch (e) { self.postMessage({code:1,stdout:'',stderr:e.message}) }
};`], {type:'text/javascript'}));

function notify(s) {
  clearTimeout(messageTimer);
  $('notice').textContent = s;
  $('notice').hidden = false;
  messageTimer = setTimeout(() => $('notice').hidden = true, 2400);
}
function escapeHtml(s) {
  return s.replaceAll('&','&amp;').replaceAll('<','&lt;').replaceAll('>','&gt;');
}
const keyword = /^(export|fn|struct|let|var|enum|match|if|else|for|in|while|test|const|break|continue|return|use|or)$/;
const namespace = /^(math|stats|lists|strings|utf8|path)$/;
function highlight(s) {
  if (s.length > 200000) return escapeHtml(s);
  const token = /\/\/[^\n]*|\/\*|"(?:\\[^\n]|[^"\\\n])*"?|[a-zA-Z_]\w*|\b(?:0[xX][\da-fA-F_]+|\d[\d_]*(?:\.\d[\d_]*)?(?:[eE][+-]?\d[\d_]*)?)|\|>|=>|->|\.\.|&&|\|\||[<>!?=+\-*/%]/g;
  let out='', pos=0, m;
  while ((m=token.exec(s))) {
    out += escapeHtml(s.slice(pos,m.index));
    let word=m[0], cls='';
    if (word==='/*') {
      let depth=1, i=token.lastIndex;
      while (i<s.length && depth) {
        const pair=s.slice(i,i+2);
        if (pair==='/*') { depth++; i+=2 }
        else if (pair==='*/') { depth--; i+=2 }
        else i++;
      }
      token.lastIndex=i;
      word=s.slice(m.index,i);
      cls='comment';
    } else if (word.startsWith('//')) cls='comment';
    else if (word.startsWith('"')) cls='str';
    else if (keyword.test(word)) cls='kw';
    else if (/^(\d|none$|true$|false$)/.test(word)) cls='num';
    else if (!/^\w/.test(word)) cls='op';
    else if (s[token.lastIndex]==='(') cls='fn';
    else if (/^(?:int|float|map|str|bool|unit)$|^[A-Z]/.test(word)) cls='type';
    else if (s[token.lastIndex]==='.' && namespace.test(word)) cls='type';
    word=escapeHtml(word);
    out += cls ? '<span class="'+cls+'">'+word+'</span>' : word;
    pos=token.lastIndex;
  }
  return out + escapeHtml(s.slice(pos));
}
function syncScroll() {
  $('paint').style.transform='translate('+-source.scrollLeft+'px,'+-source.scrollTop+'px)';
  $('lines').style.transform='translateY('+-source.scrollTop+'px)';
}
function cursor() {
  const left=source.value.slice(0,source.selectionStart);
  $('cursor').textContent='Ln '+left.split('\n').length+', Col '+(left.length-left.lastIndexOf('\n'));
}
function paint() {
  const s=source.value;
  $('paint').innerHTML=highlight(s)+'\n';
  const count=s.split('\n').length;
  $('lines').innerHTML=Array.from({length:count}, (_,n) =>
    n+1===errorLine ? '<span class="bad">'+(n+1)+'</span>' : n+1).join('\n');
  syncScroll();
  cursor();
}
source.addEventListener('scroll',syncScroll);
document.addEventListener('selectionchange',()=>{ if(document.activeElement===source) cursor() });
source.addEventListener('keydown',event=>{
  if (event.key!=='Tab' || event.shiftKey) return;
  event.preventDefault();
  insert('    ');
});
function insert(s) {
  if (!document.execCommand('insertText',false,s)) {
    source.setRangeText(s, source.selectionStart, source.selectionEnd, 'end');
    changed(true);
  }
}
function commandArgs() {
  const words=[];
  let part='', started=false, quote='', slash=false;
  for (const c of args.value) {
    if (slash) { part+=c; slash=false; continue }
    if (c==='\\' && quote!=="'") { slash=true; started=true; continue }
    if (quote) { if (c===quote) quote=''; else part+=c; continue }
    if (/\s/.test(c)) {
      if (started) words.push(part);
      part=''; started=false;
    } else {
      started=true;
      if (c==="'" || c==='"') quote=c;
      else part+=c;
    }
  }
  if (slash || quote) throw new Error('Finish the quote or escape in Arguments.');
  if (started) words.push(part);
  return words;
}
function shell(s) {
  return /^[A-Za-z0-9_+.:/@-]+$/.test(s) ? s : "'" + s.replaceAll("'","'\\''") + "'";
}
function command() {
  const what = mode.value==='run' ? shell(drafts[index].name) : shell(source.value);
  let list=[];
  if (active==='run') {
    try { list=commandArgs() } catch { terminal=''; $('command').textContent='Check arguments'; return }
  }
  const cmd=['cox',active==='run'?mode.value:active,what,...list.map(shell)].join(' ');
  terminal = (active==='run' && stdin.value ? "printf '%s' "+shell(stdin.value)+' | ' : '') + cmd;
  $('command').textContent=cmd.replaceAll('\n',' ') + (active==='run' && stdin.value?'   ·   stdin':'');
  $('command').title=terminal;
}
function bar() {
  for (const el of actions) {
    el.hidden=el.dataset.action!=='run' && mode.value!=='run';
    el.setAttribute('aria-pressed',String(el.dataset.action===active));
  }
  $('draft').hidden=['source','stdin','args','mode'].every(k=>drafts[index][k]===samples[index][k]);
  $('run').classList.toggle('busy',!!task);
  $('run').querySelector('span').textContent=task?'Stop':'Run';
  $('runGlyph').setAttribute('href',task?'#stopIcon':'#runIcon');
  $('run').title=task?'Stop (Esc)':'Run (Ctrl+Enter)';
  $('run').querySelector('kbd').textContent=task?'Esc':/Mac/i.test(navigator.platform)?'⌘ ↵':'Ctrl ↵';
  command();
}
function state(label,style='') {
  $('status').textContent=label;
  $('status').className=style;
}
function changed(code) {
  Object.assign(drafts[index],{source:source.value,stdin:stdin.value,args:args.value,mode:mode.value});
  if (task) cancel();
  if (mode.value!=='run') active='run';
  state('Edited · run again');
  $('time').textContent='';
  $('jump').hidden=true;
  const wasError=errorLine;
  errorLine=0;
  if (code || wasError) paint();
  bar();
}
source.oninput=()=>changed(true);
stdin.oninput=args.oninput=mode.onchange=()=>changed(false);
function cancel(label='Stopped') {
  clearTimeout(timer);
  if (task) task.terminate();
  task=null;
  state(label);
  bar();
}
function run(action='run', reveal=true) {
  cancel();
  active=action;
  errorLine=0;
  $('jump').hidden=true;
  $('console').scrollTop=$('console').scrollLeft=0;
  $('out').textContent=$('err').textContent=$('hint').textContent=$('time').textContent='';
  paint();
  const begin=performance.now();
  const done=({code,stdout,stderr})=>{
    cancel();
    $('out').textContent=action==='exports' && code===0 ? JSON.stringify(JSON.parse(stdout),null,2) : stdout;
    $('err').textContent=stderr;
    if (code===0 && !stdout && !stderr) $('hint').textContent=action==='check'?'Type check passed.':'No output.';
    state('Exit '+code,code===0?'ok':'error');
    $('time').textContent=(performance.now()-begin).toFixed(1)+' ms';
    const spot = stderr.match(/:(\d+):\d+: error:|line (\d+)/);
    if (spot) {
      errorLine=Number(spot[1]||spot[2]);
      $('jump').hidden=false;
      paint();
    }
  };
  if (reveal && matchMedia('(max-width:800px)').matches) {
    document.activeElement.blur();
    document.querySelector('.output').scrollIntoView({block:'nearest'});
  }
  try {
    const argv=action==='run'?commandArgs():[];
    const worker=new Worker(runner);
    task=worker;
    state('Running');
    bar();
    worker.onmessage=e=>{ if (task===worker) done(e.data) };
    worker.onerror=e=>{ if (task===worker) done({code:1,stdout:'',stderr:e.message||'This browser blocked the local worker.'}) };
    timer=setTimeout(()=>{ if(task===worker) cancel('Stopped after 5 s') },5000);
    worker.postMessage({mode:action==='run'?mode.value:action,source:source.value,stdin:stdin.value,args:argv,filename:drafts[index].name});
  } catch (e) { done({code:1,stdout:'',stderr:e.message}) }
}
$('jump').onclick=()=>{
  const rows=source.value.split('\n');
  if (!rows[errorLine-1]) return source.focus();
  const offset=rows.slice(0,errorLine-1).reduce((n,row)=>n+row.length+1,0);
  source.focus();
  source.setSelectionRange(offset,offset+rows[errorLine-1].length);
  source.scrollTop=Math.max(0,(errorLine-4)*parseFloat(getComputedStyle(source).lineHeight));
  source.scrollLeft=0;
  source.scrollIntoView({block:'center'});
};
function choose(i, execute=false) {
  cancel();
  index=i;
  sample.value=String(i);
  const d=drafts[i];
  source.value=d.source;
  source.setSelectionRange(0,0);
  stdin.value=d.stdin;
  args.value=d.args;
  mode.value=d.mode;
  source.scrollTop=source.scrollLeft=stdin.scrollTop=stdin.scrollLeft=0;
  active='run';
  errorLine=0;
  paint();
  bar();
  if (execute) return run('run',false);
  $('out').textContent=$('err').textContent=$('time').textContent='';
  $('hint').textContent='Press Run to execute this '+(d.mode==='run'?'program.':'expression.');
  $('jump').hidden=true;
  state('Ready');
}
const groups={};
function addOption(i,group) {
  if (!groups[group]) {
    const g=document.createElement('optgroup');
    g.label=group;
    sample.append(g);
    groups[group]=g;
  }
  groups[group].append(new Option(samples[i].name,String(i)));
}
samples.forEach((d,i)=>addOption(i,d.mode==='run'?'Examples':'Quick commands'));
sample.onchange=()=>choose(Number(sample.value));
$('run').onclick=()=>task?cancel():run();
for (const el of actions) el.onclick=()=>run(el.dataset.action);
$('reset').onclick=()=>{
  if (!$('draft').hidden && !confirm('Discard edits to this example and its inputs?')) return;
  drafts[index]={...samples[index]};
  choose(index);
};
$('open').onclick=()=>$('file').click();
$('file').onchange=async()=>{
  const file=$('file').files[0];
  $('file').value='';
  if (!file) return;
  if (file.size>1<<20) return notify('Editor limit is 1 MiB per file');
  try {
    const name=file.name.replace(/[^A-Za-z0-9_.-]/g,'_');
    const d={name:/^[A-Za-z0-9_].*\.cox$/.test(name)?name:'main.cox',source:await file.text(),stdin:'',args:'',mode:'run'};
    samples.push(d);
    drafts.push({...d});
    addOption(samples.length-1,'Opened files');
    choose(samples.length-1);
  } catch { notify('Could not read that file') }
};
function save() {
  const link=document.createElement('a');
  const filename=drafts[index].name;
  link.download=mode.value==='run'?(filename.endsWith('.cox')?filename:'main.cox'):'cox-'+mode.value+'.txt';
  link.href=URL.createObjectURL(new Blob([source.value],{type:'text/plain;charset=utf-8'}));
  link.click();
  setTimeout(()=>URL.revokeObjectURL(link.href),2000);
}
$('save').onclick=save;
async function copy(text) {
  try { await navigator.clipboard.writeText(text) }
  catch {
    const field=document.createElement('textarea');
    field.value=text;
    document.body.append(field);
    field.select();
    const ok=document.execCommand('copy');
    field.remove();
    if (!ok) return notify('Clipboard blocked by browser');
  }
  notify('Copied');
}
$('copy').onclick=()=>copy(source.value);
$('copyOut').onclick=()=>copy($('out').textContent+$('err').textContent);
$('copyCmd').onclick=()=>terminal?copy(terminal):notify('Check arguments');
document.addEventListener('keydown',event=>{
  if (event.key==='Escape' && task) cancel();
  if (!event.ctrlKey && !event.metaKey) return;
  if (event.key==='Enter') { event.preventDefault(); if (!task) run() }
  if (event.key.toLowerCase()==='s') { event.preventDefault(); save() }
});
// The narrow end of the two-column layout also benefits from shorter lines.
const narrow = matchMedia('(max-width:550px), (min-width:801px) and (max-width:960px)').matches;
choose(narrow ? samples.findIndex(s=>s.name==='tally.cox') : 0,true);
