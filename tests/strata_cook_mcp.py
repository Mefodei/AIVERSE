"""Save a geometry scene and verify its archive and mode survive reopening via MCP."""
import json,subprocess,sys,tempfile
from pathlib import Path
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp)
 (p/'maps').mkdir()
 (p/'game.json').write_text('{"module":"game","rules":"rules.json","geometryScene":"geometry.json","maps":[{"file":"maps/map.json"}]}')
 (p/'rules.json').write_text('{"types":{"tree":{"health":{"max":100}}}}')
 (p/'maps/map.json').write_text('{"size":[16,16],"entities":[]}')
 (p/'quad.obj').write_text("v -1 -1 0\nv 1 -1 0\nv -1 1 0\nv 1 1 0\nf 1 2 3\nf 2 4 3\n")
 scene={"version":1,"instances":[{"id":"one","model":"quad.obj","strata":True}]}
 (p/'geometry.json').write_text(json.dumps(scene))
 requests=[dict(jsonrpc='2.0',id=0,method='initialize',params=dict(protocolVersion='2024-11-05',capabilities={},clientInfo=dict(name='strata-check',version='1'))),dict(jsonrpc='2.0',id=1,method='tools/list',params={})]
 ops=[('mcp_registry',{}),('open_game',{'game':str(p)}),('strata_capabilities',{}),('geometry_scene_set',{'scene':scene}),('geometry_scene_get',{}),('geometry_strata_set',{'vertexBudgetMB':16}),('geometry_strata_set',{'id':'one','mode':'lod'}),('open_game',{'game':str(p)}),('geometry_instances_list',{})]
 for i,(n,a) in enumerate(ops,2):requests.append(dict(jsonrpc='2.0',id=i,method='tools/call',params=dict(name=n,arguments=a)))
 proc=subprocess.run([sys.argv[1],'--engine',sys.argv[2],'--no-editor','--port','0'],input=''.join(json.dumps(x)+'\n' for x in requests),text=True,capture_output=True,check=True,timeout=100)
 replies={r['id']:r for l in proc.stdout.splitlines() if l.startswith('{') for r in [json.loads(l)] if 'id' in r}
 assert 'geometry_scene_set' in [t['name'] for t in replies[1]['result']['tools']]
 for i,(op,_) in enumerate(ops,2):
  reply=replies[i]['result']
  data=json.loads(reply['content'][0]['text'])
  assert not reply.get('isError') and 'error' not in data,(op,str(data)[:300])
  if op=='strata_capabilities':assert data['cookOnSave'] and data['meshletTables'],data
  if op=='geometry_scene_get':
   assert data['scene']['strata']=={'enabled':True,'cooked':'strata-cooked'},data
  if op=='geometry_instances_list':assert data['instances'][0]['mode']=='lod' and data['vertexBudgetMB']==16,data
  print(op,'PASS')
 archives=list((p/'strata-cooked').glob('*.stratack'))
 assert len(archives)==1 and int.from_bytes(archives[0].read_bytes()[8:12],"little")==3
 assert len(list((p/'strata-cooked').glob('mesh-*.strataidx')))==1
 print('Cooked bytes',archives[0].stat().st_size)
