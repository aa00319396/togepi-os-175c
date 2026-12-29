const fs=require('fs'),vm=require('vm');const store={},calls=[];
let mode='event';
const ctx={console,PropertiesService:{getScriptProperties:()=>({getProperty:k=>({GEMINI_API_KEY:'k',DEVICE_SECRET:'s'})[k]||null})},
CacheService:{getScriptCache:()=>({get:k=>k in store?store[k]:null,put:(k,v)=>{store[k]=v},remove:k=>{delete store[k]}})},
Session:{getScriptTimeZone:()=>'Asia/Taipei'},Utilities:{formatDate:(d,z,f)=>'2026-12-29 19:40',parseDate:(s)=>new Date(s.replace(' ','T')+':00+08:00')},
CalendarApp:{getDefaultCalendar:()=>({getEvents:()=>[{getId:()=>'1',getStartTime:()=>new Date(),getTitle:()=>'會議'}],createEvent:(...a)=>calls.push(['event',a[0],a[1].toISOString()])})},
ContentService:{MimeType:{JSON:'j',TEXT:'t'},createTextOutput:t=>({t,setMimeType(m){this.m=m;return this}})},
UrlFetchApp:{fetch:(u,o)=>{calls.push([u.split('?')[0]]);let r;
 if(u.includes('meteo'))r={current:{temperature_2m:18.2,weather_code:3},daily:{temperature_2m_min:[15,14,14],temperature_2m_max:[20,19,21],precipitation_probability_max:[30,60,10]}};
 else if(u.includes('interactions')){calls.push(JSON.parse(o.payload));r={steps:[{type:'model_output',content:[{type:'audio',data:'AAAA'}]}]}}
 else {calls.push(JSON.parse(o.payload).systemInstruction.parts[0].text.slice(0,700));
  const rep=mode=='event'?{heard:'明天三點開會',reply:'記好了',cmd:'add_event',arg:'2026-12-30T15:00|開會',follow:false}:{heard:'計時五分鐘',reply:'開始計時',cmd:'timer',arg:'300|泡麵',follow:false};
  r={candidates:[{content:{parts:[{text:'```json\n'+JSON.stringify(rep)+'\n```'}]}}]}}
 return{getContentText:()=>JSON.stringify(r),getResponseCode:()=>200}}}};
vm.createContext(ctx);vm.runInContext(fs.readFileSync(process.argv[2],'utf8'),ctx);
const post=o=>ctx.doPost({postData:{contents:JSON.stringify(o)},parameter:{}});
console.log(post({action:'voice',secret:'x',audio:'AA'}).t);
console.log(post({action:'voice',secret:'s',audio:'AA',context:'飽食80'}).t);mode='t';
console.log(post({action:'voice',secret:'s',audio:'AA'}).t);
console.log(post({action:'tts',secret:'s',text:'你好'}));
console.log(calls);
