#pragma once

// phoneZone(), for the setup page and the phone page: the browser's own time
// zone as Pip keeps it (pip/state/zone.h): its name, a POSIX rule worked out
// from this year's offset changes, and whether its clocks are 12-hour.
#define PIP_PHONE_ZONE_JS \
    R"JS(function phoneZone(){
 const y=new Date().getFullYear(),day=864e5,off=t=>-new Date(t).getTimezoneOffset(),tr=[];
 const hm=(m,neg)=>{const a=Math.abs(m);return(neg?(m>0?'-':'+'):'')+Math.floor(a/60)+(a%60?':'+String(a%60).padStart(2,'0'):'')};
 let prev=off(Date.UTC(y,0,1));
 for(let t=Date.UTC(y,0,1)+day;t<=Date.UTC(y+1,0,1);t+=day){const o=off(t);if(o==prev)continue;
  let lo=t-day,hi=t;while(hi-lo>6e4){const m=lo+Math.floor((hi-lo)/12e4)*6e4;if(off(m)==prev)lo=m;else hi=m}
  tr.push({at:hi,from:prev,to:o});prev=o}
 const when=x=>{const d=new Date(x.at+x.from*6e4),mo=d.getUTCMonth()+1,dom=d.getUTCDate(),len=new Date(Date.UTC(y,mo,0)).getUTCDate();
  return 'M'+mo+'.'+(dom+7>len?5:Math.ceil(dom/7))+'.'+d.getUTCDay()+'/'+hm(d.getUTCHours()*60+d.getUTCMinutes(),false)};
 const up=tr.find(x=>x.to>x.from),down=tr.find(x=>x.to<x.from);
 const rule=tr.length==2&&up&&down?'STD'+hm(down.to,true)+'DST'+hm(up.to,true)+','+when(up)+','+when(down):'STD'+hm(off(Date.now()),true);
 const hc=new Intl.DateTimeFormat([],{hour:'numeric'}).resolvedOptions().hourCycle;
 return{name:Intl.DateTimeFormat().resolvedOptions().timeZone||'Local',rule,twelve_hour:hc?hc=='h12'||hc=='h11':/[ap]m/i.test(new Date(2020,0,1,13).toLocaleTimeString())}}
)JS"
