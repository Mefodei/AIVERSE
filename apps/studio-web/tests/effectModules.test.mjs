import test from 'node:test';
import assert from 'node:assert/strict';
import {parse} from 'jsonc-parser';
import {changeInheritance,editModule} from '../src/panels/effectModuleEdit.ts';

function read(text){
  const errors=[];
  const data=parse(text,errors,{allowTrailingComma:true});
  assert.deepEqual(errors,[]);
  return data.emitters[0];
}
const fixture='// effects\r\n{"emitters":[{"burst":1,/* sibling */"collision":{"scene":true,"height":3,},},{"burst":2},]}';

test('leaf changes preserve other modules, comments, line endings and the other emitter',()=>{
  const edited=editModule(fixture,0,[[['collision','height'],5]]);
  assert.equal(edited,fixture.replace('"height":3','"height":5'));
  const added=editModule(edited,0,[[['noise'],{strength:1}],[['noise','octaves'],4]]);
  assert.equal(read(added).noise.octaves,4);
  assert.equal(read(added).collision.scene,true);
  assert.ok(added.includes('/* sibling */'));
  assert.ok(!/(^|[^\r])\n/.test(added));
});

test('remove only the requested object, list entry or trailing item',()=>{
  const source='{"emitters":[{"burst":1,"sprites":["a",/* keep */"b","c",],"trail":{},/* marker */}]}';
  const next=editModule(source,0,[[['sprites',0],undefined],[['sprites',1],undefined],[['trail'],undefined]]);
  assert.deepEqual(read(next),{burst:1,sprites:['b']});
  assert.ok(next.includes('/* keep */')&&next.includes('/* marker */'));
  assert.deepEqual(read(editModule(next,0,[[['sprites'],undefined]])),{burst:1});
  assert.deepEqual(read(editModule('{"emitters":[{"trail":{},}]}',0,[[['trail'],undefined]])),{});
});

test('legacy color inheritance and duplicate flags switch off together',()=>{
  const source='{"emitters":[{"subEmitters":[{"effect":"fire","inheritColor":true,"inherit":["color",/* note */"size","color"]}]}]}';
  const next=editModule(source,0,changeInheritance(0,read(source).subEmitters[0],'color',false));
  assert.deepEqual(read(next).subEmitters,[{effect:'fire',inheritColor:false,inherit:['size']}]);
  assert.ok(next.includes('/* note */'));
  const birth='{"emitters":[{"subEmitters":[{"effect":"fire"}]}]}';
  const add=editModule(birth,0,changeInheritance(0,read(birth).subEmitters[0],'duration',true));
  assert.deepEqual(read(add).subEmitters[0].inherit,['duration']);
});

test('boolean collision upgrades without touching the rest of the emitter',()=>{
  const source='{"emitters":[{"collision":true, /* other */ "rate":3}]}';
  const edited=editModule(source,0,[[['collision'],{}],[['collision','bounce'],1.2]]);
  assert.deepEqual(read(edited),{collision:{bounce:1.2},rate:3});
  assert.ok(edited.includes('/* other */'));
});

test('malformed drafts and missing selections cannot redirect edits',()=>{
  const bad='{"emitters":[{"trail":{} "rate":1}]}';
  assert.equal(editModule(bad,0,[[['trail'],undefined]]),bad);
  assert.equal(editModule(fixture,5,[[['trail'],{}]]),fixture);
});
