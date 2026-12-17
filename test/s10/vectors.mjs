/* Synthetic inputs to both implementations. Times in a world are offsets. */
import { readFileSync } from 'node:fs';

const load = name => readFileSync('test/s10/'+name+'.world', 'utf8');
const row = (id, role, question, ms, answer) =>
  `turn ${id} ${role} ${question} 1\nat ${id} ${ms} ${answer}\n`;
const rows = (...xs) => xs.map((x,i) => row(i+1,...x)).join('');

export const examples = {
  audit: ['audit','http'],
  panel: ['GLSJ','build'],
  context: ['FVE','shards'],
  sections: ['SV','15','16'],
};

// Each vector also pins a result independently of the reference functions.
export function* reviews() {
  const test = (name,port,world,output,starts,finish,status = 0,args = examples[port]) =>
    ({name,port,world,output,starts,finish,status,args});
  const audit = load('audit');
  yield test('contested','audit',audit,'B-superseded',5,8);
  yield test('reverse','audit',audit.replace('2 4 good','2 2 good').replace('3 2 revise','3 4 revise'),
    'B-superseded',5,8);
  yield test('correction','audit',audit.replace('upheld','corrected'),'B-ready',5,8);
  yield test('other winner','audit',audit.replace('awardA','awardB').replace('verifyB','verifyA'),
    'A-superseded',5,8);
  yield test('other opinions','audit',audit.replace('good','revise').replace('2 revise\nturn 4','2 good\nturn 4')
    .replace('ruleAB','ruleBA'),'B-superseded',5,8);
  const discover = (answer,ms = 1) => ['clerk','discover',ms,answer];
  const a = ['primary','auditA',4,'good'], b = ['primary','auditB',2,'revise'];
  yield test('unopposed','audit',rows(discover('apart'),a,b),'unopposed',3,5);
  yield test('no items','audit',rows(discover('blank')),'empty',1,1);
  yield test('denied','audit',rows(discover('denied')),'Denied',1,1,1);
  yield test('deadline','audit',rows(discover('joined',10)),'TimedOut',1,10,1);
  yield test('malformed','audit',rows(discover('junk')),'Malformed',1,1,1);
  const missing = ['primary','auditB',1,'blank'];
  const again = ['reserve','auditB',1,'blank'];
  yield test('no second member','audit',rows(discover('joined'),a,missing,again),'unopposed',4,5);
  yield test('two explicit fallbacks','audit',rows(discover('joined'),
    ['primary','auditA',1,'thrown'],['reserve','auditA',3,'good'],missing,
    ['reserve','auditB',1,'revise'],['clerk','ruleAB',1,'awardA'],['clerk','verifyB',2,'corrected']),
    'B-ready',7,8);
  yield test('no ruling reply','audit',rows(discover('joined'),a,b,['clerk','ruleAB',1,'blank']),
    'unruled',4,6);
  yield test('no verifier reply','audit',audit.replace('upheld','blank'),'B-superseded',5,8);
  yield test('ruling fault','audit',rows(discover('joined'),a,b,['clerk','ruleAB',1,'denied']),
    'Denied',4,6,1);
  yield test('same positive','audit',audit.replace('revise','good').replace('ruleAB','ruleAA'),
    'B-superseded',5,8);
  yield test('same negative','audit',audit.replace('good','revise').replace('ruleAB','ruleBB'),
    'B-superseded',5,8);
  yield test('malformed verification','audit',audit.replace('upheld','junk'),'Malformed',5,8,1);

  const panel = load('panel');
  yield test('contested ABC','panel',panel,'fix',4,6);
  const lenses = (x,y,z,ms = [3,4,1]) =>
    rows(['a','checkA',ms[0],x],['b','checkB',ms[1],y],['c','checkC',ms[2],z]);
  for (const times of [[1,3,4],[1,4,3],[3,1,4],[4,1,3],[4,3,1],[2,2,2]]) {
    const w = lenses('gateOK','finding','dispute',times)+row(4,'judge','full',2,'decline');
    yield test('order '+times,'panel',w,'reject',4,Math.max(...times)+2);
  }
  yield test('all empty','panel',lenses('blank','blank','blank'),'blocked-verify',3,4,1);
  yield test('scan alone','panel',lenses('blank','blank','dispute'),'blocked-verify',3,4,1);
  yield test('missing gate','panel',lenses('blank','finding','dispute')+
    row(4,'judge','noA',2,'accept'),'fix',4,6);
  yield test('judge empty','panel',panel.replace('accept','blank'),'blocked-judge',4,6,1);
  yield test('judge malformed','panel',panel.replace('accept','junk'),'Malformed',4,6,1);
  yield test('judge fault','panel',panel.replace('accept','denied'),'Denied',4,6,1);
  for (const [key,x,y,z] of [
    ['noB','gateOK','blank','dispute'],['noC','gateOK','finding','blank'],
    ['onlyA','gateOK','blank','blank'],['onlyB','blank','finding','blank'],
  ]) yield test(key,'panel',lenses(x,y,z)+row(4,'judge',key,2,'accept'),'fix',4,6);
  yield test('bad shape','panel',lenses('gateOK','junk','dispute'),'Malformed',3,4,1);
  yield test('panel fault','panel',lenses('gateOK','denied','dispute'),'Denied',3,4,1);

  const context = load('context');
  yield test('duplicate','context',context,'0',4,7);
  yield test('reversed','context',context.replace('1 3 lowKey','1 1 lowKey')
    .replace('2 1 highKey','2 3 highKey'),'0',4,7);
  yield test('not refuted','context',context.replace('rejected','survives'),'1',4,7);
  const both = (x,y) => rows(['finder','left',3,x],['finder','right',1,y]);
  const verify = (p,answer) => row(3,'skeptic',p,2,answer);
  const merge = both('lowKey','highKey');
  yield test('not upheld','context',merge+verify('merged','no'),'0',3,5);
  yield test('corrected severity','context',merge+verify('merged','reduce'),'1',3,5);
  yield test('verification empty','context',merge+verify('merged','blank'),'0',3,5);
  yield test('medium','context',both('lowKey','blank')+verify('singleMedium','yes'),'1',3,5);
  yield test('two keys','context',both('lowKey','otherKey')+verify('different','no'),'0',3,5);
  yield test('two upheld','context',both('lowKey','otherKey')+verify('different','yes')+
    row(4,'critic','refuteOther',2,'rejected'),'1',4,7);
  yield test('one high','context',both('blank','highKey')+verify('singleHigh','yes')+
    row(4,'critic','refute',2,'blank'),'1',4,7);
  yield test('other file','context',both('blank','otherKey')+verify('singleOther','reduce'),'1',3,5);
  yield test('bad reply','context',both('junk','highKey'),'Malformed',2,3,1);
  yield test('empty','context',both('blank','blank'),'0',2,3);
  yield test('denied','context',both('lowKey','denied'),'Denied',2,3,1);
  yield test('escalation denied','context',context.replace('rejected','denied'),'Denied',4,7,1);
  yield test('verification malformed','context',merge+verify('merged','junk'),'Malformed',3,5,1);

  for (const [port,[roles,data]] of Object.entries(examples)) {
    if (port === 'sections') continue;
    const partial = port === 'audit' ? ['review'] :
      [...roles].map((_,i) => roles.slice(0,i)+roles.slice(i+1));
    for (const args of [[],[data],...partial.map(x => [x,data])])
      yield test('missing role',port,'','NoRole',0,0,1,args);
    for (const args of [[roles],[roles,'']])
      yield test('missing data',port,'',port === 'audit' ? 'NoHTTP' : 'NoFile',0,0,1,args);
  }
}

export const ids = Array.from({length:16},(_,i) => String(i+1).padStart(2,'0'));
export function* rounds() {
  yield {name:'round',world:load('sections'),outcomes:'SSSSSSSSSSSSSSSD',starts:34,finish:6};
  // Swap which simultaneous occurrence is delivered first.
  const flipped = load('sections').replace(/^(turn|at) (\d+) /gm,
    (_,tag,id) => tag+' '+(35-Number(id))+' ');
  yield {name:'reverse ties',world:flipped,outcomes:'SSSSSSSSSSSSSSSD',starts:34,finish:6};
  let slow = '';
  for (const id of ids) {
    const base = (Number(id)-1)*6;
    for (const [n,agent,result] of [[1,'scout','blank'],[2,'scout','blank'],[3,'scout','c'+id],
      [4,'verify','blank'],[5,'verify','blank'],[6,'verify',id === '02' ? 'hold' : 'ship']])
      slow += row(base+n,agent,'p'+id,9,result);
  }
  yield {name:'all attempts',world:slow,outcomes:'SHSSSSSSSSSSSSSS',starts:96,finish:54};
  // The whole group fails. Every started scout still needs cleanup.
  yield {name:'cleanup',world:rows(...ids.map(id => ['scout','p'+id,10,'c'+id])),
    outcomes:'TimedOut',status:1,starts:16,finish:10};
}

export function* pairs() {
  const make = (name,world,output,starts,finish,status = 0,args = examples.sections) =>
    ({name,port:'sections',args,world,output,starts,finish,status});
  const s = (id,t,answer) => ['scout','p'+id,t,answer];
  const v = (id,t,answer) => ['verify','p'+id,t,answer];
  const held = [s('16',1,'c16'),v('16',2,'hold')];
  const empty = v('15',2,'blank');
  yield make('verify exhausts',rows(s('15',2,'c15'),empty,empty,empty,...held),'VH',6,8);
  yield make('verify retry',rows(s('15',1,'c15'),empty,v('15',2,'ship'),...held),'SH',5,5);
  yield make('fault stops',rows(s('15',2,'denied'),...held),'Denied',3,3,1);
  yield make('deadline',rows(s('15',10,'c15'),...held),'TimedOut',3,10,1);
  yield make('wrong candidate',rows(s('15',1,'c16'),...held),'Malformed',3,3,1);
  yield make('bad verdict',rows(s('15',1,'c15'),v('15',1,'junk'),...held),'Malformed',4,3,1);
  yield make('no scout role','','NoRole',0,0,1,['V','15','16']);
  yield make('no verify role','','NoRole',0,0,1,['S','15','16']);
  yield make('missing section','','NoFile',0,0,1,['SV','15']);
  yield make('empty section','','NoFile',0,0,1,['SV','','16']);
}

export const controls = [
  // Entry, world, output, status, starts, ends at, settled at, events, reuse, cancellations
  ['follow',load('dialog'),'C',0,2,3,3,0,1,0],
  ['exhaust',load('dialog'),'B',0,1,1,1,0,0,0],
  ['follow',load('dialog').replace('2 2 okB','2 2 lost'),'LostSession',1,2,3,3,0,1,0],
  ['race',load('race'),'B',0,2,2,3,0,0,1],
  ['race',load('race').replace('2 9 denied','2 1 denied'),'Denied',1,2,1,2,0,0,1],
  ['stream',load('stream'),'AB:Denied',1,1,3,3,2,0,0],
  ['stream',load('stream').replace('chunkB','chunkA'),'invalid',1,1,3,3,2,0,0],
  ['stream','turn 1 bot a 1\nat 1 1 chunkB\nat 1 2 reset\nat 1 3 tool\nat 1 4 okA\n',
    'B',0,1,4,4,3,0,0],
];
