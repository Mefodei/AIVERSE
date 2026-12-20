import {StudioInput,StudioSelect} from '../ui';

export type MeshBody={
  box3dMeshCCD?:boolean;
  box3dMeshImpactLimit?:number;
  box3dMeshImpactPolicy?:'hold'|'stop'|'continue';
  box3dRestitution?:number;
  box3dMeshPairs?:boolean;
  box3dDynamic?:boolean;
  box3dMass?:number;
  box3dInertia?:number;
  box3dGravity?:number;
};

const parameters=[
  ['box3dMass','Mass (kg)',.001,1000000,1],
  ['box3dInertia','Inertia (kg·m²)',.001,1000000,1],
  ['box3dGravity','Gravity scale',-100,100,0],
] as const;

function validRestitution(body:MeshBody){
  const value=body.box3dRestitution??0;
  return Number.isFinite(value)&&value>=0&&value<=1;
}

function validImpactLimit(body:MeshBody){
  const limit=body.box3dMeshImpactLimit??16;
  return Number.isInteger(limit)&&limit>=1&&limit<=256;
}

function validPolicy(body:MeshBody){
  const value=body.box3dMeshImpactPolicy;
  return value===undefined||value==='hold'||value==='stop'||value==='continue';
}

export function validBody(body:MeshBody){
  if(!validRestitution(body)||!validImpactLimit(body)||!validPolicy(body))return false;
  return !body.box3dDynamic||parameters.every(([key,,min,max,initial])=>{
    const value=body[key]??initial;
    return Number.isFinite(value)&&value>=min&&value<=max;
  });
}

export function DeformationBody({body,change}:{body:MeshBody;change:(patch:MeshBody)=>void}){
  return <>
    <label><input type="checkbox" checked={body.box3dMeshPairs??true}
      onChange={event=>change({box3dMeshPairs:event.target.checked})}/>Collide with triangle meshes</label>
    <small>Enable on both surfaces. At least one body must be dynamic.</small>
    {(body.box3dMeshPairs??true)&&<>
      <label><input type="checkbox" checked={body.box3dMeshCCD??false}
        onChange={event=>change({box3dMeshCCD:event.target.checked})}/>Continuous mesh collision (CCD)</label>
      <small>Enable on both surfaces to catch fast motion between ticks. Vertex sweeps require unchanged topology.</small>
    </>}
    {!validPolicy(body)&&<small role="alert">Choose a valid action at the impact limit.</small>}
    {!validImpactLimit(body)&&<small role="alert">Max impacts per tick must be an integer from 1 to 256. Enable dynamic mesh CCD to edit it.</small>}
    <label>Restitution
      <StudioInput type="number" step="any" min={0} max={1} value={String(body.box3dRestitution??0)}
        onChange={e=>{const n=e.target.valueAsNumber;if(Number.isFinite(n))change({box3dRestitution:n});}}/>
    </label>
    {!validRestitution(body)&&<small role="alert">Restitution must be between 0 and 1.</small>}
    {body.box3dMeshCCD&&(body.box3dMeshPairs??true)&&<small>CCD resolves multiple impacts per tick. The higher restitution controls bounce. Use 0 for no bounce or 1 for an elastic impact.</small>}
    <label><input type="checkbox" checked={body.box3dDynamic??false}
      onChange={event=>change({box3dDynamic:event.target.checked})}/>Dynamic Box3D body</label>
    {body.box3dDynamic&&<>
      {body.box3dMeshCCD&&(body.box3dMeshPairs??true)&&<>
        <label>Max impacts per tick
          <StudioInput type="number" step="1" min={1} max={256} value={String(body.box3dMeshImpactLimit??16)}
            onChange={e=>{const n=e.target.valueAsNumber;if(Number.isFinite(n))change({box3dMeshImpactLimit:n});}}/>
        </label>
        <small>Per body, 1–256. Higher limits cost more in dense collisions.</small>
        <label>At impact limit
          <StudioSelect value={body.box3dMeshImpactPolicy??'hold'}
            onChange={event=>change({box3dMeshImpactPolicy:event.target.value as MeshBody['box3dMeshImpactPolicy']})}>
            <option value="hold">Hold until next tick</option>
            <option value="stop">Stop and clear velocity</option>
            <option value="continue">Continue safely</option>
          </StudioSelect>
        </label>
        <small>{body.box3dMeshImpactPolicy==='continue'
          ?'Check the remaining path against CCD meshes and static or moving convex colliders. With eligible dynamic convex bodies, Box3D runs four solver intervals per substep for the whole scene to track turns. This increases physics cost. Curved sweeps account for sliding after impulses and the time when native CCD stops a collider. Both moving bodies stop at contact without another impulse and keep their velocities for the next tick.'
          :body.box3dMeshImpactPolicy==='stop'
          ?'Stay at the last hit and zero linear and angular velocity. Later forces can move the body.'
          :'Stay at the last hit and keep the resulting velocity for the next tick.'}</small>
      </>}
      {parameters.map(([key,title,min,max,initial])=><label key={key}>{title}
        <StudioInput type="number" step="any" min={min} max={max} value={String(body[key]??initial)}
          onChange={e=>{const n=e.target.valueAsNumber;if(Number.isFinite(n))change({[key]:n});}}/>
      </label>)}
      {validPolicy(body)&&validImpactLimit(body)&&validRestitution(body)&&!validBody(body)&&<small role="alert">Mass and inertia must be 0.001–1,000,000. Gravity scale must be −100 to 100.</small>}
      <small>Motion comes from Box3D.</small>
    </>}
  </>;
}
