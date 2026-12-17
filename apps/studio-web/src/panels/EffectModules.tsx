import type {ReactNode} from 'react';
import {useLocale} from '../locale';
import {StudioAlert,StudioButton,StudioCheckbox,StudioInput,StudioSelect} from '../ui';
import {CurveKeys,EffectNumber,EffectRangeValue} from './EffectRangeEditor';
import {ColorFields,Gradient,isColor,type Patch} from './EffectLifetimeColor';
import EffectVector from './EffectVector';
import {changeInheritance,type Change,type Path} from './effectModuleEdit';

type Data=Record<string,unknown>;
const object=(value:unknown):value is Data=>!!value&&typeof value==='object'&&!Array.isArray(value);
const xyz:[number,number,number]=[0,0,0];
const plane={point:xyz,normal:[0,1,0]};
const volume={center:xyz,radius:1};
const blend=['alpha','additive','premultiplied','multiply','subtract','opaque'];

export default function EffectModules({emitter,change}:{emitter:Data;change:(changes:Change[])=>void}){
  const ru=useLocale()==='ru';
  const t=(en:string,translated:string)=>ru?translated:en;
  const invalid=<StudioAlert tone="warning">{t('Correct this module in Effect source.','Исправьте модуль в исходном тексте эффекта.')}</StudioAlert>;
  const patch:Patch=(path,value)=>{
    if(path[0]==='collision'&&path.length>1&&emitter.collision===true)
      change([[['collision'],{}],[path,value]]);
    else change([[path,value]]);
  };
  function toggle(label:string,checked:boolean,set:(next:boolean)=>void){
    return <StudioCheckbox className="effects-emitter-loop" label={label} checked={checked} onChange={event=>set(event.target.checked)}/>;
  }
  function section(label:string,body:ReactNode){
    return <details className="effects-range"><summary>{label}</summary>{body}</details>;
  }
  function module(key:string,label:string,initial:Data,render:(data:Data)=>ReactNode){
    const value=emitter[key];
    const enabled=value!==undefined&&!(key==='collision'&&value===false);
    const data=key==='collision'&&value===true?{}:value;
    return section(label,<>{enabled&&(object(data)?render(data):invalid)}
      <div className="au-row"><StudioButton onClick={()=>patch([key],enabled?undefined:initial)}>
        {enabled?t('Remove module','Удалить модуль'):t('Add module','Добавить модуль')}
      </StudioButton></div></>);
  }
  function fields(data:Data,path:Path){
    const set:Patch=(suffix,next)=>patch([...path,...suffix],next);
    return {
      number(key:string,label:string,initial:number,min:number,max:number,step:number|'any'='any'){
        return <EffectNumber label={label} value={Number(data[key]??initial)} min={min} max={max} step={step} change={v=>set([key],v)}/>;
      },
      check(key:string,label:string,initial=false){
        return toggle(label,(data[key]??initial)===true,v=>set([key],v));
      },
      text(key:string,label:string,initial:string){
        return <label>{label}<StudioInput value={String(data[key]??initial)} onChange={e=>set([key],e.target.value)}/></label>;
      },
      select(key:string,label:string,values:string[],initial=values[0],labels?:string[]){
        return <label>{label}<StudioSelect value={String(data[key]??initial)} onChange={e=>set([key],e.target.value)}>
          {values.map((name,i)=><option value={name} key={name}>{labels?.[i]??name}</option>)}
        </StudioSelect></label>;
      },
      vector(key:string,label:string,initial:[number,number,number],min:number,max:number){
        return <EffectVector label={label} initial={initial} min={min} max={max} value={data[key]}
          change={(axis,v)=>set(axis===null?[key]:[key,axis],v)}/>;
      },
      range(key:string,label:string,initial:number,max:number){
        return <fieldset className="effects-key-list"><legend>{label}</legend>
          <EffectRangeValue emitter={data} p={{key,label,initial,min:0,max}} patch={set}/>
        </fieldset>;
      },
      curve(key:string,label:string,min:number,max:number,initial:number[][]=[[0,1],[1,1]]){
        const enabled=data[key]!==undefined;
        return <>{toggle(label,enabled,on=>set([key],on?initial:undefined))}
          {enabled&&<CurveKeys label={label} curve={data[key]} min={min} max={max} path={[key]} patch={set}/>}</>;
      },
      list(key:string,label:string,initial:unknown,limit:number,render:(entry:unknown,i:number)=>ReactNode,min=0){
        const list=data[key]===undefined?[]:data[key];
        if(!Array.isArray(list))return invalid;
        return <>{list.map((entry,i)=><fieldset className="effects-key-list" key={i}>
          <legend>{label} {i+1}</legend>{render(entry,i)}
          <div className="au-row"><StudioButton disabled={list.length<=min} onClick={()=>
            set(list.length===1?[key]:[key,i],undefined)}>{t('Remove','Удалить')}</StudioButton></div>
        </fieldset>)}
          <div className="au-row"><StudioButton disabled={list.length>=limit}
            onClick={()=>set(data[key]===undefined?[key]:[key,list.length],data[key]===undefined?[initial]:initial)}>
            {t('Add','Добавить')} · {label} ({list.length}/{limit})
          </StudioButton></div></>;
      },
      set
    };
  }
  const main=fields(emitter,[]);
  const frames=Array.isArray(emitter.frames)&&emitter.frames.length===2&&emitter.frames.every(v=>Number.isInteger(v)&&v>0)?emitter.frames:[1,1];
  const flip=Array.isArray(emitter.flip)&&emitter.flip.length===2&&emitter.flip.every(Number.isFinite)?emitter.flip:[0,0];
  const row=emitter.row;
  const mode=row===undefined?'all':row==='random'?'random':'fixed';
  function pair(key:string,values:unknown[],axis:number,value:number){
    if(emitter[key]===values)patch([key,axis],value);
    else patch([key],values.map((n,i)=>i===axis?value:n));
  }
  return <>
    {module('noise',t('Noise','Шум'),{strength:1},n=>{
      const f=fields(n,['noise']);
      return <>
        {f.range('strength',t('Strength','Сила'),0,100)}
        {f.vector('axes',t('Axis multipliers','Множители по осям'),[1,1,1],0,10)}
        <div className="effects-emitter-fields">
          {f.number('frequency',t('Frequency','Частота'),.5,.001,100)}
          {f.number('scroll',t('Scroll','Прокрутка'),0,-100,100)}
          {f.number('octaves',t('Octaves','Октавы'),1,1,4,1)}
          {Number(n.octaves)>1&&<>{f.number('octaveMultiplier',t('Octave multiplier','Множитель октавы'),.5,0,1)}
            {f.number('octaveScale',t('Octave scale','Масштаб октавы'),2,1,4)}</>}
          {f.number('position',t('Position influence','Влияние на позицию'),1,0,10)}
          {f.number('rotation',t('Rotation (°/s)','Поворот (°/с)'),0,-3600,3600)}
          {f.number('size',t('Size influence','Влияние на размер'),0,0,10)}
        </div>
        {f.check('damping',t('Damping','Демпфирование'))}
        {f.curve('remap',t('Remap','Переназначение'),-1,1,[[0,-1],[1,1]])}
      </>;
    })}
    {module('collision',t('Collision','Столкновения'),{},c=>{
      const f=fields(c,['collision']);
      return <>
        {f.check('ground',t('Ground','Земля'),true)}
        <div className="effects-emitter-fields">
          {c.ground!==false&&f.number('height',t('Ground height','Высота земли'),0,-100,100)}
          {f.number('bounce',t('Bounce','Отскок'),.5,0,2)}
          {f.number('dampen',t('Dampening','Гашение'),0,0,1)}
          {f.number('lifeLoss',t('Life loss','Потеря жизни'),0,0,1)}
          {f.number('radius',t('Radius / size','Радиус / размер'),0,0,2)}
          {f.number('minKillSpeed',t('Kill below speed','Удалять медленнее'),0,0,1000)}
          {f.number('maxKillSpeed',t('Kill above speed','Удалять быстрее'),0,0,100000)}
        </div>
        {f.list('planes',t('Plane','Плоскость'),plane,6,(entry,i)=>{
          if(!object(entry))return invalid;
          const p=fields(entry,['collision','planes',i]);
          return <>{p.vector('point',t('Point','Точка'),xyz,-1000,1000)}
            {p.vector('normal',t('Normal','Нормаль'),[0,1,0],-1,1)}</>;
        })}
      </>;
    })}
    {module('trigger',t('Trigger','Триггер'),{volumes:[volume]},data=>{
      const f=fields(data,['trigger']);
      const actions=['ignore','kill','callback'];
      const labels=ru?['Игнорировать','Удалить','Под-эмиттеры']:['Ignore','Kill','Sub-emitters'];
      return <>
        <div className="effects-emitter-fields">
          {f.select('inside',t('Inside','Внутри'),actions,'ignore',labels)}
          {f.select('outside',t('Outside','Снаружи'),actions,'ignore',labels)}
          {f.select('enter',t('Enter','Вход'),actions,'ignore',labels)}
          {f.select('exit',t('Exit','Выход'),actions,'ignore',labels)}
          {f.number('radius',t('Particle radius / size','Радиус частицы / размер'),0,0,2)}
        </div>
        {f.list('volumes',t('Volume','Объём'),volume,8,(entry,i)=>{
          if(!object(entry))return invalid;
          const v=fields(entry,['trigger','volumes',i]);
          return <>{v.vector('center',t('Center','Центр'),xyz,-1000,1000)}
            {v.number('radius',t('Radius','Радиус'),1,0,1000)}</>;
        },1)}
      </>;
    })}
    {section(t('Sub-emitters','Под-эмиттеры'),main.list('subEmitters',t('Sub-emitter','Под-эмиттер'),{effect:'sparks',on:'death'},8,(entry,i)=>{
      if(!object(entry))return invalid;
      const f=fields(entry,['subEmitters',i]);
      const inherited=entry.inherit;
      const labels=ru?['Цвет','Размер','Поворот','Время жизни','Длительность']:['Color','Size','Rotation','Lifetime','Duration'];
      return <>
        <div className="effects-emitter-fields">
          {f.text('effect',t('Effect','Эффект'),'')}
          {f.select('on',t('Event','Событие'),['birth','death','collision','trigger','manual'],'death',
            ru?['Рождение','Смерть','Столкновение','Триггер','Вручную']:['Birth','Death','Collision','Trigger','Manual'])}
          {f.number('chance',t('Chance','Вероятность'),1,0,1)}
        </div>
        <fieldset className="effects-key-list"><legend>{t('Inherit','Наследовать')}</legend>
          {inherited!==undefined&&!Array.isArray(inherited)?invalid:
            ['color','size','rotation','lifetime','duration'].map((key,j)=><div key={key}>
              {toggle(labels[j],(key==='color'&&entry.inheritColor===true)||!!inherited?.includes(key),
                on=>change(changeInheritance(i,entry,key,on)))}
            </div>)}
        </fieldset>
      </>;
    }))}
    {section(t('Flipbook','Флипбук'),<>
      <div className="effects-emitter-fields">
        <EffectNumber label={t('Columns','Столбцы')} value={frames[0]} min={1} max={Math.floor(256/frames[1])} step={1}
          change={v=>pair('frames',frames,0,v)}/>
        <EffectNumber label={t('Rows','Строки')} value={frames[1]} min={typeof row==='number'?row+1:1} max={Math.floor(256/frames[0])} step={1}
          change={v=>pair('frames',frames,1,v)}/>
        {main.number('fps',t('Frames per second','Кадров в секунду'),0,0,120)}
        {main.number('cycles',t('Cycles','Циклы'),1,.01,1000)}
        <label>{t('Row selection','Выбор строки')}<StudioSelect value={mode}
          onChange={e=>patch(['row'],e.target.value==='all'?undefined:e.target.value==='random'?'random':0)}>
          <option value="all">{t('Whole sheet','Весь лист')}</option>
          <option value="random">{t('Random row','Случайная строка')}</option>
          <option value="fixed">{t('One row','Одна строка')}</option>
        </StudioSelect></label>
        {mode==='fixed'&&main.number('row',t('Row index','Номер строки'),0,0,frames[1]-1,1)}
        {['U','V'].map((axis,i)=><EffectNumber key={axis} label={t('Flip chance ','Вероятность отражения ')+axis}
          min={0} max={1} value={flip[i]} change={v=>pair('flip',flip,i,v)}/>)}
      </div>
      {main.range('startFrame',t('Start frame','Первый кадр'),0,255)}
      {main.range('frameOverTime',t('Frame over lifetime','Кадр за жизнь'),0,1)}
      {main.range('framesBySpeed',t('Frames by speed','Кадры по скорости'),0,100000)}
      {main.list('sprites',t('Sprite','Спрайт'),'builtin:soft',64,(sprite,i)=>typeof sprite==='string'?
        <label>{t('Texture','Текстура')}<StudioInput value={sprite} onChange={e=>patch(['sprites',i],e.target.value)}/></label>:invalid)}
    </>)}
    {module('light',t('Light','Свет'),{},l=>{
      const f=fields(l,['light']);
      const color=l.color??'#ffcc99';
      return <>
        <div className="effects-emitter-fields">
          {isColor(color)?<ColorFields color={color} change={v=>f.set(['color'],v)}/>:invalid}
          {f.number('radius',t('Light radius','Радиус света'),3,.01,100)}
          {f.number('intensity',t('Intensity','Яркость'),1,0,20)}
          {f.number('ratio',t('Particle ratio','Доля частиц'),1,0,1)}
          {f.number('max',t('Light limit','Предел источников'),8,0,64,1)}
        </div>
        {f.check('useParticleColor',t('Use particle color','Цвет частицы'),true)}
        {f.check('sizeAffectsRadius',t('Size affects radius','Размер влияет на радиус'))}
        {f.check('alphaAffectsIntensity',t('Opacity affects intensity','Прозрачность влияет на яркость'),true)}
        {f.curve('radiusOverLife',t('Radius over lifetime','Радиус за жизнь'),0,10)}
        {f.curve('intensityOverLife',t('Intensity over lifetime','Яркость за жизнь'),0,10)}
      </>;
    })}
    {module('trail',t('Trail','Шлейф'),{},trail=>{
      const f=fields(trail,['trail']);
      return <>
        <div className="effects-emitter-fields">
          {f.select('mode',t('Trail mode','Режим шлейфа'),['particle','ribbon'],'particle',
            ru?['У каждой частицы','Лента']:['Per particle','Ribbon'])}
          {trail.mode==='ribbon'?f.number('ribbons',t('Ribbons','Ленты'),1,1,16,1):f.number('ratio',t('Particle ratio','Доля частиц'),1,0,1)}
          {f.number('time',t('Duration (s)','Длительность (с)'),.3,.01,10)}
          {f.number('lifeFraction',t('Lifetime fraction','Доля жизни'),0,0,1)}
          {f.number('minDistance',t('Minimum distance','Мин. расстояние'),0,0,100)}
          {f.text('texture',t('Trail texture','Текстура шлейфа'),'builtin:soft')}
          {f.select('blend',t('Blending','Смешивание'),blend,'additive',ru?
            ['Альфа','Сложение','Предумножение','Умножение','Вычитание','Непрозрачный']:undefined)}
          {f.select('textureMode',t('Texture mode','Режим текстуры'),['stretch','tile','distribute'],'stretch',
            ru?['Растянуть','Повторять','По точкам']:['Stretch','Tile','Distribute'])}
          {f.select('minQuality',t('Minimum quality','Мин. качество'),['off','low','medium','high'],'medium',
            ru?['Выключено','Низкое','Среднее','Высокое']:undefined)}
        </div>
        {f.check('inheritColor',t('Inherit color','Наследовать цвет'),true)}
        {f.check('sizeAffectsWidth',t('Size affects width','Размер влияет на ширину'),true)}
        {f.check('sizeAffectsLifetime',t('Size affects lifetime','Размер влияет на время'))}
        {f.check('dieWithParticles',t('Die with particles','Исчезает с частицей'),true)}
        <CurveKeys label={t('Width along trail','Ширина вдоль шлейфа')} curve={trail.width??[[0,1],[1,0]]} path={['width']} min={0} max={10}
          patch={(path,value)=>trail.width===undefined?change([[['trail','width'],[[0,1],[1,0]]],[['trail',...path],value]]):f.set(path,value)}/>
        <Gradient label={t('Color along trail','Цвет вдоль шлейфа')} name="color" value={trail.color}
          positionLabel={t('Distance','Расстояние')} patch={f.set}/>
        <Gradient label={t('Color over lifetime','Цвет за жизнь')} name="lifeColor" value={trail.lifeColor??'#ffffffff'}
          positionLabel={t('Particle age','Возраст частицы')} patch={f.set}/>
      </>;
    })}
  </>;
}
