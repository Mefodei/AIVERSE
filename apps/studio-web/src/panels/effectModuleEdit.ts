import {applyEdits,createScanner,findNodeAtLocation,modify,parseTree,type ParseError} from 'jsonc-parser';

export type Path=(string|number)[];
export type Change=[Path,unknown];

// One draft change may touch two leaves, e.g. legacy inheritColor and the new inherit list.
// Never re-serialize the emitter or drop comments on adjacent entries.
export function editModule(source:string,index:number,changes:Change[]):string {
  let draft=source;
  for(const [suffix,value] of changes){
    const errors:ParseError[]=[];
    const tree=parseTree(draft,errors,{allowTrailingComma:true});
    const base=['emitters',index];
    if(!tree||errors.length||findNodeAtLocation(tree,base)?.type!=='object')return source;
    const path=[...base,...suffix];
    const node=findNodeAtLocation(tree,path);
    if(value!==undefined){
      if(node)draft=applyEdits(draft,[{offset:node.offset,length:node.length,content:JSON.stringify(value)}]);
      else draft=applyEdits(draft,modify(draft,path,value,{formattingOptions:{
        tabSize:2,insertSpaces:true,eol:draft.includes('\r\n')?'\r\n':'\n'
      }}));
      continue;
    }
    if(!node)continue;
    const item=node.parent?.type==='property'?node.parent:node;
    const siblings=item.parent?.children??[];
    const previous=siblings[siblings.indexOf(item)-1];
    const scanner=createScanner(draft,true);
    const edits=[{offset:item.offset,length:item.length,content:''}];
    scanner.setPosition(item.offset+item.length);
    scanner.scan();
    if(draft[scanner.getTokenOffset()]!==','&&previous){
      scanner.setPosition(previous.offset+previous.length);
      scanner.scan();
    }
    if(draft[scanner.getTokenOffset()]===',')edits.push({offset:scanner.getTokenOffset(),length:1,content:''});
    draft=applyEdits(draft,edits);
  }
  return draft;
}

export function changeInheritance(index:number,entry:Record<string,unknown>,key:string,on:boolean):Change[]{
  const path=['subEmitters',index];
  const list=Array.isArray(entry.inherit)?entry.inherit:[];
  if(on)return [[[...path,'inherit',list.length],key]];
  const changes:Change[]=[];
  if(key==='color'&&entry.inheritColor===true)changes.push([[...path,'inheritColor'],false]);
  for(let i=list.length-1;i>=0;i--)if(list[i]===key)changes.push([[...path,'inherit',i],undefined]);
  return changes;
}
