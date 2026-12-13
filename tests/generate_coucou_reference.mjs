// Run with Node >= 22: numerical reference from the unmodified, MIT upstream module.
import {Spring,Tracked,Ease,closeCurve} from '../third_party/coucou/anim.ts';
const result={easing:[],springs:[],tracked:[]};
for(const t of [0,.03,.1,.25,.5,.75,.9,1])result.easing.push({t,out:Ease.out(t),inOut:Ease.inOut(t),back:Ease.back(t),lin:Ease.lin(t),easeIn:Ease.easeIn(t),close:closeCurve(t)});
for(const fps of [30,60,120]){const s=new Spring(184);s.target=640;for(let i=1;i<=fps*2;i++){s.step(1/fps);if(i%Math.max(1,fps/10)===0)result.springs.push({fps,frame:i,value:s.value,velocity:s.velocity});}}
const tracked=new Tracked(184);tracked.springTo(640);let now=0;
for(let i=0;i<55;i++){if(i===7)tracked.curveTowards(184,340,now);if(i===14)tracked.springTo(640);if(i===32)tracked.curveTowards(184,340,now);now+=17;tracked.step(.017,now);result.tracked.push({frame:i,now,value:tracked.value,animating:tracked.animating});}
process.stdout.write(JSON.stringify(result,null,2)+'\n');
