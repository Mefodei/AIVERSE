"""Routing should select responsibilities/dependencies, not unrelated recipes."""
import copy
import json
import sys
import importlib.util
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2]
spec=importlib.util.spec_from_file_location('skills',ROOT/'tools/skills/catalog.py')
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
data=m.generate();entries=m.validate(data)
# Opt-in native ECS config storage is a registered gameplay recipe rather
# than a separate CMake library. It must stay discoverable and routable.
shared=entries['aiverse-ecs-shared-static']
assert shared['domain']=='gameplay'
assert shared['runtime']=='none'
assert shared['source']=='engine/sim/SharedStaticComponents.h'
assert shared['path']=='skills/gameplay/aiverse-ecs-shared-static/SKILL.md'
assert m.search(entries,'aiverse-ecs-shared-static')[0][1]['id']==shared['id']
shared_plan=m.plan(entries,[shared['id']],'both')
assert shared_plan['read']==[shared['path']]
assert shared_plan['cmake']==[]
roots=[e['id'] for score,e in m.search(entries,'магазин чат','meta') if score>=4]
assert set(roots)=={'meta-economy','meta-social'}
server=m.plan(entries,roots,'server')
assert set(e['id'] for e in server['selection'])=={'meta-economy','meta-social','meta-server'}
client=m.plan(entries,roots,'client')
assert [e['id'] for e in client['selection']]==['meta-client']
assert client['serverModules']==[]
war=m.plan(entries,['meta-wars'],'server')
assert set(war['serverModules'])=={'economy','social','clans','wars'}
assert all('rating' not in s and 'matchmaking' not in s for s in war['read'])
assert m.search(entries,'unrecognized-xyz-123')==[]
for bad in ('missing','cycle','client'):
    changed=copy.deepcopy(data)
    target=next(e for e in changed['skills'] if e['id']=='meta-client')
    target['dependencies']={'missing':['does-not-exist'],'cycle':['meta-client'],'client':['meta-server']}[bad]
    try:m.validate(changed)
    except ValueError:pass
    else:raise AssertionError('invalid dependency accepted: '+bad)
print('Skill routing, ownership and dependency validation passed')

both=m.plan(entries,roots,'both')
assert {e['id'] for e in both['selection']}=={'meta-economy','meta-social','meta-server','meta-client'}
assert both['serverModules']==server['serverModules']
assert both['clientFeatures']==['economy','social']
assert any('CLIENT)' in call for call in both['nativeCmake'])
assert m.plan(entries,['aiverse-card-runtime'],'both')['clientFeatures']==[]

# LENS authoring and host integration route to existing engine workflows.
for skill_id in ('aiverse-lens', 'aiverse-lens-native'):
    entry = entries[skill_id]
    assert entry['runtime'] == 'none' and entry['target'] is None
    assert m.search(entries, skill_id)[0][1]['id'] == skill_id
    assert m.plan(entries, [skill_id], 'both')['cmake'] == []

# Independent preview is an editor workflow, not a gameplay library.
preview = entries['aiverse-editor-extension']
assert preview['runtime']=='none' and preview['target'] is None
assert {'preview3d','viewport','offscreen','picking','session'} <= set(preview['keywords'])
assert m.search(entries,'aiverse-editor-extension')[0][1]['id']==preview['id']
assert any(e['id']==preview['id'] for _,e in m.search(entries,'preview3d'))
assert m.plan(entries,[preview['id']],'both')['cmake']==[]

# Setting recipes select their one existing library, never duplicate its target.
for name in ["aiverse-building-alien-civilization","aiverse-building-ancient-civilizations","aiverse-building-asian-historical","aiverse-building-cyberpunk","aiverse-building-dark-fantasy","aiverse-building-medieval-fantasy","aiverse-building-modern","aiverse-building-post-apocalypse","aiverse-building-scifi-space","aiverse-building-solarpunk","aiverse-building-steampunk","aiverse-building-underwater"]:
    entry=entries[name]
    assert entry['runtime']=='none' and entry['target'] is None
    selected=m.plan(entries,[name],'both')
    assert any(e['id']=='aiverse-building-style' for e in selected['selection'])
    assert sum(e['target']=='AIVERSE::lib_building_style' for e in selected['selection'])==1
for name in ('aiverse-persistent-world','aiverse-region-lifecycle'):
    assert entries[name]['runtime']=='none' and entries[name]['target'] is None

# A legitimate Workspace registration may place its name on the next line.
# Do not hide a missing MCP tool through a skill-specific exemption.
audit_spec=importlib.util.spec_from_file_location('skill_audit',ROOT/'tools/skills/audit.py')
audit_m=importlib.util.module_from_spec(audit_spec);audit_spec.loader.exec_module(audit_m)
assert audit_m.REG.findall('ws.registerOp({\n    "building_generate",\n')==['building_generate']
assert audit_m.REG.findall('ws.registerOp( { \n "building_list_styles",')==['building_list_styles']
assert audit_m.REG.findall('add("map_get", handler);')==['map_get']
assert audit_m.REG.findall('addForest(\n "forest_probe", handler);')==['forest_probe']
assert audit_m.REG.findall('registerNativeSimulationCheck(ws, {\n "sim_check",')==['sim_check']
assert audit_m.REG.findall('ws.registerOp({\n name,')==[]
assert {'building_generate','building_list_styles','studio_preview_session'} <= audit_m.mcp_tools(ROOT)
print('Skill audit multiline registration regression passed')

# Intent glossary (#443, #482): people's wording for a feature reaches its owner first, in Russian and English.
m.validate_intents(m.load_intents(),entries)
expected={
    'тени под предметами':'aiverse-look','contact shadows':'aiverse-look',
    'darken corners':'aiverse-prisma','затенение в углах':'aiverse-prisma',
    'мокрый пол':'aiverse-prisma','wet floor reflections':'aiverse-prisma',
    'golden hour':'aiverse-physical-sky','золотой час':'aiverse-physical-sky',
    'HDR in browser':'aiverse-prisma','процедурная сетка':'aiverse-building-gen',
    'кирпичная стена крупным планом':'aiverse-macro','brick wall close-up':'aiverse-macro',
    'global illumination':'aiverse-lighting','use AIVERSE from another project':'aiverse-orchestrator',
}
for query,owner in expected.items():
    top=[e['id'] for _,e in m.search(entries,query)[:3]]
    assert owner in top,(query,top)
assert [i['id'] for i in m.match_intents('first-person camera')]==['first-person-camera']
assert m.match_intents('unrecognized-xyz-123')==[]
assert m.match_intents('ao')[0]['id']=='ambient-occlusion' and not m.match_intents('aorta')
# Gameplay wordings (#443): Russian and English, one word or a sentence.
gameplay={'сохранение игры':'aiverse-save-migrations','save game':'aiverse-save-migrations','инвентарь':'aiverse-inventory',
    'монетка даёт золото':'aiverse-loot-tables','boss with two stages, rage at half health':'aiverse-boss-encounters',
    'weekly leaderboard':'meta-social','боты обходят сбоку':'aiverse-bots-configure','квест на поиск артефакта':'aiverse-quest-journal',
    'топот при ходьбе и саундтрек':'aiverse-audio','магазин скинов за донат':'meta-economy','behavior tree':'aiverse-behavior'}
for query,owner in gameplay.items():
    top=[e['id'] for _,e in m.search(entries,query)[:3]]
    assert owner in top,(query,top)
# A planet's flora and fauna, as game developers ask for it, finds GENESIS.
for query in ('планета с флорой и фауной','procedural planet with flora and fauna','сгенерировать животных и растения для планеты',
              'генерация животных','life on an exoplanet'):
    assert 'aiverse-genesis-world' in [e['id'] for _,e in m.search(entries,query)[:3]],query
# Walking words alone are not the first-person camera.
for query in ('анимация ходьбы для зомби','NPCs walk around the village','add a walkable bridge for units','ботинки для героя'):
    assert 'first-person-camera' not in [i['id'] for i in m.match_intents(query)] and 'bots-ai-opponents' not in [i['id'] for i in m.match_intents(query)],query
# Ties: more matched words rank first.
rows,count,named=m.search(entries,'loot tables',details=True)
assert count==2 and rows[0][1]>=rows[-1][1]
print('Skill intent glossary passed')

# plan from free text needs an intent or half of the request's words (#443): a stray alias is not a plan.
import subprocess as _sp
def _plan(q):
    return json.loads(_sp.run([sys.executable,str(ROOT/'tools/skills/catalog.py'),'plan',q,'--json'],capture_output=True,text=True).stdout)
assert 'error' in _plan('add a weather radar satellite network')
assert 'aiverse-inventory' in _plan('добавь инвентарь')['result']['requested']
print('Skill plan threshold passed')

# skill_list (#443): one short "id: first clause" line per skill, so a model can choose from the whole catalog.
assert m.short_summary('Telegraphed area attacks, statuses and boss phases; mobs')=='Telegraphed area attacks, statuses and boss phases'
assert m.short_summary('Deterministic bot policies: melee spacing, shooter aim; squads').startswith('Deterministic bot policies: melee')
assert len(m.short_summary('x'*300))==110
_short=json.loads(_sp.run([sys.executable,str(ROOT/'tools/skills/catalog.py'),'list','--short','--json'],capture_output=True,text=True).stdout)['result']
assert len(_short)==len(entries) and all(isinstance(x,str) and x.split(': ',1)[0] in entries for x in _short)
assert sum(len(x) for x in _short)<40000,sum(len(x) for x in _short)
print('Skill short list passed')

# #443 corpus v2 misses (word for word from the reporter): the expected skill comes back from skill_intent, and
# requests about an outside service (stock exchange, Discord bot) get no intent.
_v2={'чтобы когда зайду завтра всё моё было на месте, инвентарь, деньги, где стоял':'aiverse-save-migrations',
     'looks good so far but when i close it everything resets. can u make inventory and position stick for next time':'aiverse-save-migrations',
     'хочу чтоб игроки могли прикольно одеться или раскрасить ствол, за накопленные монетки или карту':'meta-economy',
     'i want people to dress up their guy and paint their gun, paid with coins they earned or just a card':'meta-economy',
     'town feels empty. add villagers who hand out jobs, a list of active tasks on screen and loot when i finish each':'aiverse-quest-journal'}
for query,skill in _v2.items():
    assert skill in [s for i in m.match_intents(query) for s in i['skills']],(query,[i['id'] for i in m.match_intents(query)])
for query in ('цены в игровом магазине пусть меняются по реальным котировкам акций с биржи','дискорд-бот, который постит результаты матчей нашего клана к нам на сервер'):
    assert m.match_intents(query)==[],query
assert [i['id'] for i in m.match_intents('магазин скинов за донат')]==['economy-shop']
print('Skill intent corpus v2 passed')

# #443: a presentation timeline cannot supply the simulated weather fields.
for query in ('want rain and snow and wind rolling through, changing things in the world over time',
              'хочу дождь, снег и ветер, которые меняют мир',
              'weather should affect the world', 'пусть погода влияет на мир',
              'weather changes the world', 'погода меняет мир',
              'simulate rain and snow', 'симуляция дождя и снега',
              'мир с дождём, снегом и ветром'):
    assert 'aiverse-physis' in [s for i in m.match_intents(query) for s in i['skills']],query
    assert m.search(entries,query)[0][1]['id']=='aiverse-physis',query
    assert _plan(query)['result']['requested']==['aiverse-physis'],query
for query in ('rain and snow particles', 'анимация ветра на деревьях', 'add a weather radar satellite network'):
    assert 'weather-simulation' not in [i['id'] for i in m.match_intents(query)],query
print('Weather simulation routing passed')

# The shared map workflow uses the existing module, without selecting another runtime.
project_skill='aiverse-project-mechanics'
project_recipe=entries[project_skill]
assert project_recipe['domain']=='workflow' and project_recipe['runtime']=='none'
assert not project_recipe['target'] and not m.plan(entries,[project_skill],'both')['cmake']
recipe_text=(ROOT/project_recipe['path']).read_text(encoding="utf-8")
workshop=ROOT/'examples/native/mechanics520'
workshop_map=json.loads((workshop/'maps/workshop.json').read_text(encoding="utf-8"))
components={key for entity in workshop_map['entities'] for key in entity.get('components',{})}
assert len(components)==11
commands=json.loads((workshop/'rules.json').read_text(encoding="utf-8"))['commands']
assert len(commands)==19 and all(c['native']=='project_mechanics' for c in commands.values())
assert all('`'+key+'`' in recipe_text for key in commands)
for component in components:
    assert '| '+component+' |' in recipe_text
    for query in ('edit the '+component+' component', 'настрой компонент '+component):
        assert m.search(entries,query)[0][1]['id']==project_skill,query
        assert [x for i in m.match_intents(query) for x in i['skills']]==[project_skill],query
for query in ('project_mechanics','mechanic_list','mechanic_get','mechanic_set',
              'перенос через шов FOLD','place the Parallax board','механический резонанс'):
    assert _plan(query)['result']['requested']==[project_skill],query
assert m.search(entries,'parallax wall detail')[0][1]['id']=='aiverse-macro'
assert not any(project_skill in i['skills'] for i in m.match_intents('create a component folder in Studio'))
print('Workshop authoring routes passed for 11 components and 19 native commands')
