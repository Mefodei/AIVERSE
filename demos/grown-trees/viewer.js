"use strict";
const $=id=>document.getElementById(id),url=new URL(location.href);
const ru=(url.searchParams.get("lang")||navigator.language).startsWith("ru"),t=(a,b)=>ru?a:b;
document.documentElement.lang=t("ru","en");url.searchParams.set("lang",t("en","ru"));$("lang").href=url;$("lang").textContent=t("EN","RU");
for(const [id,a,b] of [["title","Деревья, выросшие к свету","Trees grown towards light"],["lHeight","Высота","Height"],["lCrown","Ширина кроны","Crown width"],["lWind","Ветер","Wind"],["lSun","Высота солнца","Sun height"],["next","Другое дерево","Another tree"],["reset","Сбросить","Reset"],["licence","Лицензии","Licences"]])$(id).textContent=t(a,b);
const names={oak:["Дуб","Oak"],"umbrella-acacia":["Зонтичная акация","Umbrella acacia"],"fever-tree":["Жёлтая акация","Fever tree"],spruce:["Ель","Spruce"],"thorn-bush":["Колючий куст","Thorn bush"],shrub:["Кустарник","Shrub"],pine:["Сосна","Pine"],birch:["Берёза","Birch"]};
// Linear leaf colours: spring, summer, autumn.
const leaf={oak:[[.20,.30,.05],[.085,.165,.030],[.42,.17,.035]],birch:[[.24,.34,.06],[.13,.22,.040],[.62,.38,.04]],shrub:[[.20,.30,.06],[.10,.18,.035],[.45,.12,.05]],
 spruce:[[.07,.14,.045],[.040,.095,.036],[.040,.095,.036]],pine:[[.09,.17,.055],[.065,.13,.048],[.065,.13,.048]],acacia:[[.17,.25,.06],[.115,.18,.045],[.24,.21,.06]]};
const evergreen=new Set(["spruce","pine"]);
const start={species:0,season:1,height:100,crown:100,wind:30,sun:38,level:-1,seed:1};
let state={...start},list=[],tree=null,bark={},pictures={},eye={yaw:.7,pitch:.10,distance:1},shown=-1,pending=false,asked=0;

const canvas=$("view"),gl=canvas.getContext("webgl2",{antialias:true,powerPreference:"high-performance"});
if(!gl){$("busy").textContent=t("Нужен браузер с WebGL2.","This page needs a browser with WebGL2.");throw new Error("WebGL2")}
const program=(vs,fs)=>{const p=gl.createProgram();for(const [type,src] of [[gl.VERTEX_SHADER,vs],[gl.FRAGMENT_SHADER,fs]]){const s=gl.createShader(type);gl.shaderSource(s,"#version 300 es\nprecision highp float;\nprecision highp sampler2DShadow;\n"+src);gl.compileShader(s);if(!gl.getShaderParameter(s,gl.COMPILE_STATUS))throw new Error(gl.getShaderInfoLog(s));gl.attachShader(p,s)}
 gl.linkProgram(p);if(!gl.getProgramParameter(p,gl.LINK_STATUS))throw new Error(gl.getProgramInfoLog(p));const u={};for(let i=0;i<gl.getProgramParameter(p,gl.ACTIVE_UNIFORMS);i++){const n=gl.getActiveUniform(p,i).name;u[n]=gl.getUniformLocation(p,n)}return{p,u}};
const common=`uniform mat4 view,light;uniform float time,wind;
vec3 blow(vec3 p,float s,float k){float w=wind*s*s*k;return p+w*vec3(sin(time*1.3+p.x*.35+p.z*.2)+.4*sin(time*4.1+p.y*2.+p.x*3.),-.25*abs(sin(time*2.2+p.z)),.6*cos(time*1.1+p.z*.4)+.35*sin(time*4.7+p.z*3.));}`;
const shade=`uniform vec3 toSun,sunColour,eye;uniform sampler2DShadow shadow;
float lit(vec3 q){vec3 s=q*.5+.5;if(any(lessThan(s,vec3(0)))||any(greaterThan(s,vec3(1))))return 1.;float a=0.;for(int y=-1;y<=1;y++)for(int x=-1;x<=1;x++)a+=texture(shadow,vec3(s.xy+vec2(x,y)/2048.*1.3,s.z-.0016));return a/9.;}
vec3 sky(vec3 d){float h=max(d.y,0.);vec3 c=mix(vec3(.50,.64,.80),vec3(.10,.24,.55),pow(h,.6));return c+sunColour*(.05*pow(max(dot(d,toSun),0.),12.));}
vec3 finish(vec3 c,float d){c=mix(sky(vec3(0,.02,0)),c,exp(-d*.0011));c*=.82;c=c*(2.51*c+.03)/(c*(2.43*c+.59)+.14);return pow(clamp(c,0.,1.),vec3(1./2.2));}`;
const plant=program(`layout(location=0)in vec3 pos;layout(location=1)in vec3 nrm;layout(location=2)in vec2 uv;layout(location=3)in vec2 extra;layout(location=4)in vec4 place;
uniform float tuft;${common}out vec3 vp,vn;out vec2 vt;out float open;out vec4 vl;
void main(){vec3 p=pos,n=nrm;if(tuft>.5){float c=cos(place.w*40.),s=sin(place.w*40.);mat3 r=mat3(c,0,-s,0,1,0,s,0,c);p=r*p*(.8+.7*fract(place.w*7.))*place.y;n=r*n;p+=vec3(place.x,0,place.z);}
p=blow(p,extra.y,tuft>.5?.10:.16);vp=p;vn=n;vt=uv;open=extra.x;vl=light*vec4(p,1);gl_Position=view*vec4(p,1);}`,
`uniform sampler2D colour,normalMap,surface;uniform vec3 tint;uniform float kind;${shade}
in vec3 vp,vn;in vec2 vt;in float open;in vec4 vl;out vec4 o;
void main(){vec3 v=normalize(eye-vp),n=normalize(vn),albedo;float through=0.;
 vec3 dx=dFdx(vp),dy=dFdy(vp);vec2 ux=dFdx(vt),uy=dFdy(vt);
 if(kind<1.5){vec4 c=texture(colour,vt);float a=c.a;if(kind>.5){vec2 s=vec2(textureSize(colour,0));float l=max(0.,.5*log2(max(dot(ux*s,ux*s),dot(uy*s,uy*s))));a*=1.+l*.07;if(a<.4)discard;}
  vec3 m=texture(normalMap,vt).xyz*2.-1.;float det=ux.x*uy.y-uy.x*ux.y;vec3 T=(dx*uy.y-dy*ux.y)*sign(det),B=(dy*ux.x-dx*uy.x)*sign(det);
  if(kind>.5)B=-B;T=normalize(T-n*dot(n,T)+1e-6);B=normalize(B-n*dot(n,B)+1e-6);
  n=normalize(n*m.z+(T*m.x+B*m.y)*(kind>.5?.7:1.));
  if(kind>.5){vec4 s=texture(surface,vt);vec3 g=c.rgb*c.rgb/.36;albedo=mix(tint*g,vec3(.16,.12,.085)*g,s.b);through=s.r*(1.-s.b);}
  else{float q=c.r/.54;albedo=mix(mix(tint,vec3(.060,.085,.022),.7*c.g),vec3(.19,.21,.16),.8*c.b)*q*q;}}
 else{albedo=mix(tint,vec3(.40,.32,.15),vt.x)*(.55+.6*open);if(dot(n,v)<0.)n=-n;through=.6;}
 float shadowed=lit(vl.xyz),d=dot(n,toSun),front=max(d,0.),wrap=kind>.5?max((d+.35)/1.35,0.):front;
 vec3 ambient=mix(vec3(.12,.13,.08),vec3(.26,.34,.46),n.y*.5+.5)*open;
 vec3 back=albedo*vec3(1.25,1.45,.5)*through*pow(max(dot(-v,toSun),0.)*.6+.4*max(-d,0.),1.3)*1.6;
 vec3 h=normalize(toSun+v);float spec=(kind>.5?.05:.02)*pow(max(dot(n,h),0.),24.)*front;
 vec3 c=albedo*ambient+(albedo*wrap+back+spec)*sunColour*shadowed*(kind>.5?.45+.55*open:1.);
 o=vec4(finish(c,distance(eye,vp)),1);}`);
const depth=program(`layout(location=0)in vec3 pos;layout(location=2)in vec2 uv;layout(location=3)in vec2 extra;${common}out vec2 vt;void main(){vt=uv;gl_Position=light*vec4(blow(pos,extra.y,.16),1);}`,
`uniform sampler2D colour;uniform float kind;in vec2 vt;void main(){if(kind>.5&&texture(colour,vt).a<.4)discard;}`);
const ground=program(`out vec3 vp;out vec4 vl;uniform mat4 view,light;void main(){vec2 q=vec2(gl_VertexID%3==1||gl_VertexID==5||gl_VertexID==4?1:-1,gl_VertexID==2||gl_VertexID==4||gl_VertexID==5?1:-1);if(gl_VertexID==3)q=vec2(-1,1);if(gl_VertexID==4)q=vec2(1,-1);vp=vec3(q.x,0,q.y)*400.;vl=light*vec4(vp,1);gl_Position=view*vec4(vp,1);}`,
`uniform vec3 tint;${shade}in vec3 vp;in vec4 vl;out vec4 o;
float h2(vec2 p){return fract(sin(dot(p,vec2(127.1,311.7)))*43758.5453);}float no(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h2(i),h2(i+vec2(1,0)),f.x),mix(h2(i+vec2(0,1)),h2(i+1.),f.x),f.y);}
void main(){float d=distance(eye,vp),fine=no(vp.xz*9.)*.5+no(vp.xz*31.)*.5,k=no(vp.xz*.35)*.6+no(vp.xz*1.7)*.4;vec3 a=mix(tint*.62,vec3(.17,.135,.075),k*.55);a*=mix(1.,.55+.9*fine,exp(-d*.03));
 vec3 c=a*(vec3(.26,.34,.46)+sunColour*toSun.y*lit(vl.xyz));o=vec4(finish(c,d),1);}`);
const sky=program(`out vec2 q;void main(){q=vec2(gl_VertexID==1?3:-1,gl_VertexID==2?3:-1);gl_Position=vec4(q,.99999,1);}`,`uniform mat4 inverse;in vec2 q;${shade}out vec4 o;void main(){vec4 a=inverse*vec4(q,1,1);vec3 d=normalize(a.xyz/a.w-eye);float disc=smoothstep(.99985,.99993,dot(d,toSun));o=vec4(finish(sky(d)+sunColour*disc*3.,0.),1);}`);

const shadowSize=2048,shadowTexture=gl.createTexture();gl.bindTexture(gl.TEXTURE_2D,shadowTexture);gl.texStorage2D(gl.TEXTURE_2D,1,gl.DEPTH_COMPONENT24,shadowSize,shadowSize);
for(const [k,v] of [[gl.TEXTURE_COMPARE_MODE,gl.COMPARE_REF_TO_TEXTURE],[gl.TEXTURE_COMPARE_FUNC,gl.LEQUAL],[gl.TEXTURE_MIN_FILTER,gl.LINEAR],[gl.TEXTURE_MAG_FILTER,gl.LINEAR],[gl.TEXTURE_WRAP_S,gl.CLAMP_TO_EDGE],[gl.TEXTURE_WRAP_T,gl.CLAMP_TO_EDGE]])gl.texParameteri(gl.TEXTURE_2D,k,v);
const shadowTarget=gl.createFramebuffer();gl.bindFramebuffer(gl.FRAMEBUFFER,shadowTarget);gl.framebufferTexture2D(gl.FRAMEBUFFER,gl.DEPTH_ATTACHMENT,gl.TEXTURE_2D,shadowTexture,0);gl.drawBuffers([gl.NONE]);gl.bindFramebuffer(gl.FRAMEBUFFER,null);
const empty=gl.createVertexArray();
function mesh(p,places){if(!p.indices.length)return null;const vao=gl.createVertexArray(),buffers=[];gl.bindVertexArray(vao);
 const fill=(target,data)=>{const b=gl.createBuffer();buffers.push(b);gl.bindBuffer(target,b);gl.bufferData(target,data,gl.STATIC_DRAW)};
 fill(gl.ARRAY_BUFFER,p.vertices);[[3,0],[3,12],[2,24],[2,32]].forEach(([n,o],i)=>{gl.enableVertexAttribArray(i);gl.vertexAttribPointer(i,n,gl.FLOAT,false,40,o)});
 if(places){fill(gl.ARRAY_BUFFER,places);gl.enableVertexAttribArray(4);gl.vertexAttribPointer(4,4,gl.FLOAT,false,16,0);gl.vertexAttribDivisor(4,1)}
 fill(gl.ELEMENT_ARRAY_BUFFER,p.indices);gl.bindVertexArray(null);return{vao,buffers,count:p.indices.length,places:places?places.length/4:0}}
const drop=m=>{if(m){m.buffers.forEach(b=>gl.deleteBuffer(b));gl.deleteVertexArray(m.vao)}};
const anisotropic=gl.getExtension("EXT_texture_filter_anisotropic");
function texture(data,size,repeat){const x=gl.createTexture();gl.bindTexture(gl.TEXTURE_2D,x);gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA8,size,size,0,gl.RGBA,gl.UNSIGNED_BYTE,data);gl.generateMipmap(gl.TEXTURE_2D);
 gl.texParameteri(gl.TEXTURE_2D,gl.TEXTURE_MIN_FILTER,gl.LINEAR_MIPMAP_LINEAR);for(const w of [gl.TEXTURE_WRAP_S,gl.TEXTURE_WRAP_T])gl.texParameteri(gl.TEXTURE_2D,w,repeat?gl.REPEAT:gl.CLAMP_TO_EDGE);if(anisotropic)gl.texParameterf(gl.TEXTURE_2D,anisotropic.TEXTURE_MAX_ANISOTROPY_EXT,4);return x}

// The first tree comes with small leaf pictures, the sharp ones follow. The engine works in a worker, so the picture never stops while a tree grows.
const host=`let m;const copy=(p,n,f)=>f?m.HEAPF32.slice(p>>2,(p>>2)+n):m.HEAPU32.slice(p>>2,(p>>2)+n);
const pics=n=>[0,1,2].map(k=>m.HEAPU8.slice(m._picture(k),m._picture(k)+n*n*4));
createTerra().then(x=>{m=x;m._growTuft(3);const list=[];for(let i=0;i<m._speciesCount();i++)list.push({name:m.UTF8ToString(m._speciesName(i)),height:m._speciesSize(i,0),crown:m._speciesSize(i,1),tint:[0,1,2].map(k=>m._speciesTint(i,k)),smooth:m._speciesSmoothBark(i)});
postMessage({list,tuft:{vertices:copy(m._tuft(0),m._tuftSize(0),1),indices:copy(m._tuft(1),m._tuftSize(1),0)}})}).catch(e=>postMessage({error:String(e)}));
onmessage=({data:q})=>{try{const begin=performance.now();m._grow(q.species,q.seed,q.height,q.crown);const took=performance.now()-begin,parts=[];
for(let l=0;l<6;l++)parts.push([0,1].map(k=>({vertices:copy(m._part(l,k,0),m._partSize(l,k,0),1),indices:copy(m._part(l,k,1),m._partSize(l,k,1),0)})));
const out={id:q.id,q,parts,took,info:[0,1,2,3].map(k=>m._info(k))};if(q.leaves){m._paintLeaves(q.species,512);out.leaves=pics(512)}if(q.bark>=0){m._paintBark(q.bark,512);out.bark=pics(512)}postMessage(out);if(q.leaves){m._paintLeaves(q.species,1024);postMessage({sharp:q.species,leaves:pics(1024)})}}catch(e){postMessage({error:String(e)})}};`;
const worker=new Worker(URL.createObjectURL(new Blob([$("engine").textContent,"\n",host],{type:"text/javascript"})));
let tufts=null,tuftPart=null;
function ask(){if(!list.length)return;if(pending){pending="again";return}pending=true;$("busy").hidden=false;$("busy").textContent=t("Дерево растёт…","The tree is growing…");
 const s=list[state.species];worker.postMessage({id:++asked,species:state.species,seed:state.seed,height:state.height,crown:state.crown,leaves:!pictures[s.name],bark:bark[s.smooth]?-1:s.smooth})}
worker.onerror=e=>{$("busy").hidden=false;$("busy").textContent=t("Ошибка: ","Error: ")+e.message};
worker.onmessage=({data:d})=>{
 if(d.error){worker.onerror({message:d.error});return}
 if(d.list){list=d.list;tuftPart=d.tuft;controls();ask();return}
 if("sharp" in d){const n=list[d.sharp].name;pictures[n].forEach(x=>gl.deleteTexture(x));pictures[n]=d.leaves.map(x=>texture(x,1024,false));return}
 const s=list[d.q.species];if(d.leaves)pictures[s.name]=d.leaves.map(x=>texture(x,512,false));if(d.bark)bark[s.smooth]=d.bark.map(x=>texture(x,512,true));
 if(tree)tree.parts.flat().forEach(drop);
 tree={species:s,info:d.info,took:d.took,parts:d.parts.map(l=>l.map(p=>mesh(p)))};meadow();
 const again=pending==="again";pending=false;$("busy").hidden=true;document.body.dataset.ready="true";document.body.dataset.grown=d.id;if(again)ask()};
function meadow(){drop(tufts);let x=9;const r=()=>(x=Math.imul(x,1664525)+1013904223>>>0)/4294967296,small=tree.info[0]<4,reach=small?7:22,n=innerWidth<700?2200:5200,a=new Float32Array(n*4);
 for(let i=0;i<n;i++){const k=Math.sqrt(r())*reach+.25,w=r()*6.2832;a.set([Math.cos(w)*k,Math.min(1,1.7*(1.02-k/(reach+.25))),Math.sin(w)*k,r()],i*4)}tufts=mesh(tuftPart,a)}

function segment(id,items,key){const box=$(id);box.replaceChildren();for(const [value,text] of items){const b=document.createElement("button");b.textContent=text;b.dataset.value=value;b.onclick=()=>{state[key]=value;if(key==="species"){state.height=state.crown=100;ask()}sync()};box.append(b)}}
function controls(){segment("species",list.map((s,i)=>[i,t(...names[s.name])]),"species");segment("season",[[0,t("Весна","Spring")],[1,t("Лето","Summer")],[2,t("Осень","Autumn")],[3,t("Зима","Winter")]],"season");
 segment("level",[[-1,t("Уровень сам","Auto level")],[0,"0"],[1,"1"],[2,"2"]],"level");sync()}
function sync(){for(const k of ["species","season","level"])for(const b of $(k).children)b.setAttribute("aria-pressed",String(+b.dataset.value===state[k]));
 const s=list[state.species];if(!s)return;for(const k of ["height","crown","wind","sun"])$(k).value=state[k];
 $("oHeight").textContent=(s.height*state.height/100).toFixed(1)+t(" м"," m");$("oCrown").textContent=(2*s.crown*state.crown/100).toFixed(1)+t(" м"," m");$("oWind").textContent=state.wind+"%";$("oSun").textContent=state.sun+"°"}
for(const k of ["height","crown","wind","sun"]){$(k).oninput=()=>{state[k]=+$(k).value;sync()};$(k).onchange=()=>{if(k==="height"||k==="crown")ask()}}
$("next").onclick=()=>{state.seed=state.seed%999+1;ask()};$("reset").onclick=()=>{state={...start};eye={yaw:.7,pitch:.10,distance:1};sync();ask()};

const pointers=new Map();let pinch=0;
canvas.onpointerdown=e=>{canvas.setPointerCapture(e.pointerId);pointers.set(e.pointerId,[e.clientX,e.clientY]);pinch=0};
canvas.onpointerup=canvas.onpointercancel=e=>{pointers.delete(e.pointerId);pinch=0};
const zoom=k=>eye.distance=Math.min(4.5,Math.max(.22,eye.distance*k));
canvas.onpointermove=e=>{const p=pointers.get(e.pointerId);if(!p)return;const dx=e.clientX-p[0],dy=e.clientY-p[1];pointers.set(e.pointerId,[e.clientX,e.clientY]);
 if(pointers.size===1){eye.yaw-=dx*.006;eye.pitch=Math.min(1.2,Math.max(-.05,eye.pitch+dy*.005))}else{const [a,b]=[...pointers.values()],d=Math.hypot(a[0]-b[0],a[1]-b[1]);if(pinch)zoom(pinch/d);pinch=d}};
canvas.addEventListener("wheel",e=>{e.preventDefault();zoom(Math.exp(e.deltaY*.0012))},{passive:false});
addEventListener("keydown",e=>{if(e.target.matches?.("input"))return;const k={ArrowLeft:()=>eye.yaw+=.1,ArrowRight:()=>eye.yaw-=.1,ArrowUp:()=>zoom(.9),ArrowDown:()=>zoom(1.1)}[e.key];if(k){k();e.preventDefault()}});

const mul=(a,b)=>{const o=new Float32Array(16);for(let c=0;c<4;c++)for(let r=0;r<4;r++)for(let k=0;k<4;k++)o[c*4+r]+=a[k*4+r]*b[c*4+k];return o};
const norm=v=>{const l=Math.hypot(...v)||1;return v.map(x=>x/l)},cross=(a,b)=>[a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]],dot=(a,b)=>a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
const look=(e,c)=>{const z=norm(e.map((v,i)=>v-c[i])),x=norm(cross([0,1,0],z)),y=cross(z,x);return new Float32Array([x[0],y[0],z[0],0,x[1],y[1],z[1],0,x[2],y[2],z[2],0,-dot(x,e),-dot(y,e),-dot(z,e),1])};
function invert(m){const a=[...Array(4)].map((_,r)=>[...Array(8)].map((_,c)=>c<4?m[c*4+r]:+(c-4===r)));for(let i=0;i<4;i++){let p=i;for(let r=i;r<4;r++)if(Math.abs(a[r][i])>Math.abs(a[p][i]))p=r;[a[i],a[p]]=[a[p],a[i]];const d=a[i][i];a[i]=a[i].map(v=>v/d);for(let r=0;r<4;r++)if(r!==i){const f=a[r][i];a[r]=a[r].map((v,c)=>v-f*a[i][c])}}return new Float32Array([...Array(16)].map((_,i)=>a[i%4][4+(i>>2)]))}
const bind=(unit,x)=>{gl.activeTexture(gl.TEXTURE0+unit);gl.bindTexture(gl.TEXTURE_2D,x)};
const drawMesh=m=>{if(!m)return;gl.bindVertexArray(m.vao);m.places?gl.drawElementsInstanced(gl.TRIANGLES,m.count,gl.UNSIGNED_INT,0,m.places):gl.drawElements(gl.TRIANGLES,m.count,gl.UNSIGNED_INT,0)};
function frame(now){
 requestAnimationFrame(frame);const ratio=Math.min(devicePixelRatio||1,2),w=Math.round(innerWidth*ratio),h=Math.round(innerHeight*ratio);if(canvas.width!==w||canvas.height!==h){canvas.width=w;canvas.height=h}
 if(!tree)return;
 const [H,R]=tree.info,phone=innerWidth<700,fov=.72,aspect=w/h,size=Math.max(H*.62,R*1.15/Math.min(aspect,1.3)),far=size/Math.tan(fov/2)*1.12*eye.distance,near=eye.distance<1?eye.distance:1;
 const centre=[0,H*(.47+.12*(1-near)),0],e=[centre[0]+Math.sin(eye.yaw)*Math.cos(eye.pitch)*far,Math.max(.4,centre[1]+Math.sin(eye.pitch)*far),centre[2]+Math.cos(eye.yaw)*Math.cos(eye.pitch)*far];
 const f=1/Math.tan(fov/2),n=.1,z=900,projection=new Float32Array([f/aspect,0,0,0,0,f,0,0,phone?0:-Math.min(.42,350/innerWidth),phone?-.30:0,(z+n)/(n-z),-1,0,0,2*z*n/(n-z),0]),view=mul(projection,look(e,centre));
 const s=state.sun*Math.PI/180,sun=norm([Math.cos(s)*.75,Math.sin(s),Math.cos(s)*.66]),span=Math.max(H*.75,R*1.6)+1,middle=[0,H*.45,0],light=mul(new Float32Array([1/span,0,0,0,0,1/span,0,0,0,0,-1/(span*2.2),0,0,0,0,1]),look(sun.map((v,i)=>middle[i]+v*.01),middle));
 const low=Math.min(1,state.sun/40),sunColour=[3.3,2.55+.45*low,1.7+1.1*low],time=now/1000,wind=state.wind/100;
 const winter=state.season===3,bare=winter&&!evergreen.has(tree.species.name),height=H/far*f*h/2;
 const level=state.level>=0?state.level:height>420*ratio?0:height>130*ratio?1:2,parts=tree.parts[bare?level+3:level],key=tree.species.name in leaf?tree.species.name:"acacia",colour=leaf[key][Math.min(state.season,2)];
 const pics=pictures[tree.species.name],wood=bark[tree.species.smooth],barkColour=(tree.species.smooth?[.30,.27,.21]:[.135,.106,.078]).map((v,i)=>v*tree.species.tint[i]);
 gl.enable(gl.DEPTH_TEST);gl.disable(gl.CULL_FACE);
 gl.bindFramebuffer(gl.FRAMEBUFFER,shadowTarget);gl.viewport(0,0,shadowSize,shadowSize);gl.clear(gl.DEPTH_BUFFER_BIT);gl.useProgram(depth.p);gl.enable(gl.POLYGON_OFFSET_FILL);gl.polygonOffset(1.5,3);
 gl.uniformMatrix4fv(depth.u.light,false,light);gl.uniform1f(depth.u.time,time);gl.uniform1f(depth.u.wind,wind);gl.uniform1i(depth.u.colour,0);bind(0,pics[0]);
 gl.uniform1f(depth.u.kind,0);drawMesh(parts[0]);if(!bare){gl.uniform1f(depth.u.kind,1);drawMesh(parts[1])}
 gl.disable(gl.POLYGON_OFFSET_FILL);gl.bindFramebuffer(gl.FRAMEBUFFER,null);gl.viewport(0,0,w,h);gl.clear(gl.COLOR_BUFFER_BIT|gl.DEPTH_BUFFER_BIT);bind(3,shadowTexture);
 const lights=q=>{gl.useProgram(q.p);gl.uniform3fv(q.u.toSun,sun);gl.uniform3fv(q.u.sunColour,sunColour);gl.uniform3fv(q.u.eye,e);if(q.u.shadow)gl.uniform1i(q.u.shadow,3);if(q.u.view)gl.uniformMatrix4fv(q.u.view,false,view);if(q.u.light)gl.uniformMatrix4fv(q.u.light,false,light)};
 const grass=[[.13,.21,.045],[.095,.155,.038],[.17,.15,.05],[.19,.165,.095]][state.season];
 lights(plant);const u=plant.u;gl.uniform1f(u.time,time);gl.uniform1f(u.wind,wind);gl.uniform1i(u.colour,0);gl.uniform1i(u.normalMap,1);gl.uniform1i(u.surface,2);
 const kind=(k,x,c)=>{gl.uniform1f(u.kind,k);gl.uniform1f(u.tuft,k===2?1:0);gl.uniform3fv(u.tint,c);x.forEach((v,i)=>bind(i,v))};
 kind(0,wood,barkColour);drawMesh(parts[0]);if(!bare){kind(1,pics,colour);drawMesh(parts[1])}kind(2,pics,grass);drawMesh(tufts);
 lights(ground);gl.uniform3fv(ground.u.tint,grass);gl.bindVertexArray(empty);gl.drawArrays(gl.TRIANGLES,0,6);
 lights(sky);gl.uniformMatrix4fv(sky.u.inverse,false,invert(view));gl.depthFunc(gl.LEQUAL);gl.drawArrays(gl.TRIANGLES,0,3);gl.depthFunc(gl.LESS);
 const triangles=parts.reduce((a,p,i)=>a+(p&&!(bare&&i)?p.count/3:0),0),text=t(`Уровень ${level}, треугольников: ${triangles.toLocaleString("ru")}. Ветвей: ${tree.info[2].toLocaleString("ru")}, побегов с листьями: ${tree.info[3].toLocaleString("ru")}. Выросло за ${(tree.took/1000).toFixed(1)} с.`,`Level ${level}, ${triangles.toLocaleString("en")} triangles. ${tree.info[2].toLocaleString("en")} branches, ${tree.info[3].toLocaleString("en")} leafy shoots. Grown in ${(tree.took/1000).toFixed(1)} s.`);
 if(text!==shown){shown=text;$("facts").textContent=text}
 canvas.dataset.level=level;canvas.dataset.triangles=triangles;
}
$("busy").textContent=t("Загрузка…","Loading…");requestAnimationFrame(frame);
