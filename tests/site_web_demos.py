"""Verify first deployment and reuse of published binary and mixed-newline assets."""
import hashlib
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/site'))
from web_demos import check_portable, portable_loader, copy_web_demos, unversioned_index, versioned_index
from render import catalog_nav, catalog_systems, core_html, system_entries, Ctx, SITE_LANGS, esc, roadmap_lines, sorted_roadmap


class LiveFeed(unittest.TestCase):
    def test_every_roadmap_row_has_its_own_line(self):
        from build import _systems_lines
        systems = [{'id': 'render', 'roadmap': [{'id': 'a', 'title': 'x'}, {'id': 'b', 'title': 'y'}], 'relatedEntries': ['e']},
                   {'id': 'meta', 'roadmap': []}, {'id': 'ui'}]
        text = _systems_lines(systems)
        self.assertEqual(json.loads(text), systems)
        for row in systems[0]['roadmap']:
            self.assertIn(json.dumps(row, separators=(',', ':')), [line.rstrip(',') for line in text.split('\n')])


class MobileSky(unittest.TestCase):
    @unittest.skipUnless(os.environ.get("AIVERSE_SKY_WEB_DIR"), "requires a built mobile sky demo")
    def test_webgl_pixels(self):
        script = Path(__file__).resolve().parent / "render" / "physical_sky_web.cjs"
        subprocess.run(["node", str(script)], check=True, timeout=180)


class WebDemoPublication(unittest.TestCase):
    def test_theme_before_styles_and_localized_header(self):
        from build import with_theme
        from render import fill_tokens
        site = Path(__file__).resolve().parents[1] / 'site'
        layout = (site / '_layout.html').read_text(encoding='utf-8')
        script = (site / 'theme.js').read_text(encoding='utf-8')
        for lang in SITE_LANGS:
            labels = json.loads((site / 'i18n' / f'{lang}.json').read_text(encoding='utf-8'))
            header = fill_tokens(layout, Ctx(lang, labels, SITE_LANGS), 'docs.html')
            self.assertEqual(header.count('id="site-theme"'), 1)
            for key in ('themeLabel', 'themeSystem', 'themeLight', 'themeDark'):
                self.assertIn(labels[key], header)
            folder = site if lang == 'en' else site / lang
            for source in (layout, *(folder.joinpath(name).read_text(encoding='utf-8')
                                     for name in ('index.html', 'devlog.html'))):
                page = with_theme(source, script)
                self.assertLess(page.index(script), page.index('rel="stylesheet"'))

    def test_portable_preload(self):
        folder = b'/' + b'Volumes' + b'/example/output/'
        source = b'var PACKAGE_NAME="' + folder + b'index.data";add("datafile_' + folder + b'index.data");remove("datafile_' + folder + b'index.data")'
        with self.assertRaisesRegex(ValueError, 'local build path'):
            check_portable(b'\0asm\0' + folder, 'player.wasm')
        for local in [rb'C:\Users\example\index.data', rb'C:\\Users\\example\\index.data', b'/home/example/index.data']:
            with self.assertRaises(ValueError):
                check_portable(local, 'index.js')
        result = portable_loader(source)
        self.assertEqual(result, b'var PACKAGE_NAME="index.data";add("datafile_index.data");remove("datafile_index.data")')
        self.assertEqual(portable_loader(result), result)
        check_portable(result, 'index.js')
        check_portable(b'/home/web_user', 'index.js')

    def test_verified_local_and_published_assets(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            root = base / 'bundles'
            repo = base / 'pages'
            repo.mkdir()
            (root / 'range').mkdir(parents=True)
            files = {'index.html': b'<html>\r\n', 'bin/game.wasm': b'\x00asm\x00\xff'}
            manifest = {'range': {}}
            for name, contents in files.items():
                path = root / 'range' / name
                path.parent.mkdir(exist_ok=True)
                path.write_bytes(contents)
                manifest['range'][name] = hashlib.sha256(contents).hexdigest()
            copy_web_demos(manifest, repo, root, repo)
            subprocess.run(['git', 'init', '-q'], cwd=repo, check=True)
            subprocess.run(['git', '-c', 'core.autocrlf=true', 'add', '.'], cwd=repo, check=True)
            # An isolated fixture ref can point directly to a tree. No identity or commit required.
            tree = subprocess.check_output(['git', 'write-tree'], cwd=repo, text=True).strip()
            subprocess.run(['git', 'update-ref', 'refs/remotes/origin/gh-pages', tree], cwd=repo, check=True)
            out = base / 'rebuilt'
            copy_web_demos(manifest, out, None, repo)
            for name, data in files.items():
                self.assertEqual((out / 'demos/range' / name).read_bytes(), data)
            # A matching source page can ship on its own with the pinned Pages runtime.
            page = b'<script src="index.js"></script>'
            (repo / 'demos/range/index.html').write_bytes(page)
            manifest['range']['index.html'] = hashlib.sha256(page).hexdigest()
            (repo / 'demos/range/bin/game.wasm').unlink()
            copy_web_demos(manifest, out, None, repo)
            self.assertEqual((out / 'demos/range/index.html').read_bytes(), versioned_index(page, manifest['range']))
            self.assertEqual((out / 'demos/range/bin/game.wasm').read_bytes(), files['bin/game.wasm'])
            # Unbuilt templates must not replace matching published pages.
            manifest['range']['index.html'] = hashlib.sha256(files['index.html']).hexdigest()
            copy_web_demos(manifest, out, None, repo)
            self.assertEqual((out / 'demos/range/index.html').read_bytes(), files['index.html'])
            (root / 'range/index.html').write_bytes(b'changed')
            with self.assertRaisesRegex(ValueError, 'checksum mismatch'):
                copy_web_demos(manifest, out, root, repo)
            manifest['range']['index.html'] = '0' * 64
            with self.assertRaisesRegex(ValueError, 'checksum mismatch'):
                copy_web_demos(manifest, out, None, repo)
            with self.assertRaisesRegex(ValueError, 'invalid demo asset'):
                copy_web_demos({'range': {'../escape': '0' * 64, 'index.html': '0' * 64}}, out, root, repo)

    def test_preflight_does_not_allocate_a_second_webgl_context(self):
        page = (b'<script>document.createElement("canvas").getContext("webgl2")||fail();'
                b'var Module={arguments:[]};</script><script async src=index.js></script>')
        files = {'index.html': 'a' * 64, 'index.js': 'b' * 64}
        published = versioned_index(page, files)
        self.assertNotIn(b'createElement("canvas").getContext("webgl2")', published)
        self.assertIn(b'aiv-webgl-interface', published)
        self.assertEqual(unversioned_index(published), page)

    def test_index_pins_its_runtime_and_reports_errors(self):
        page = (b'<script>var Module={arguments:[]};'
                b'window.onerror=function(){Module.setStatus("Error: see the browser console")}</script>'
                b'<script async src=index.js></script>')
        files = {'index.html': 'a' * 64, 'index.js': 'b' * 64, 'index.wasm': 'c' * 64}
        text = versioned_index(page, files).decode()
        version = hashlib.sha256(''.join(files[k] for k in sorted(files)).encode()).hexdigest()[:12]
        self.assertIn(f'src=index.js?v={version}>', text)
        self.assertIn(f'var Module={{locateFile:function(p){{return p+"?v={version}"}},arguments:[]', text)
        self.assertIn('Module.setStatus("Error: "+(m||', text)
        self.assertEqual(versioned_index(page, files), versioned_index(page, files))
        self.assertEqual(unversioned_index(versioned_index(page, files)), page)


class SystemDirectory(unittest.TestCase):
    def test_catalog_links_and_counts(self):
        root = Path(__file__).resolve().parents[1]
        systems = json.loads((root / 'docs/devlog/systems.json').read_text(encoding='utf-8'))['systems']
        demos = json.loads((root / 'site/manifest.json').read_text(encoding='utf-8'))['webDemos']
        core = [s for s in systems if s.get('core')]
        for system in core:
            if system.get('webDemo'):
                self.assertIn(system['webDemo'], demos)
            for part in system['includes']:
                self.assertTrue(part.get('name') and part.get('nameEn'), system['id'])
        for lang in SITE_LANGS:
            strings = json.loads((root / 'site/i18n' / (lang + '.json')).read_text(encoding='utf-8'))
            ctx = Ctx(lang, strings, SITE_LANGS)
            nav = catalog_nav(systems, ctx)
            grid = core_html(systems, ctx)
            self.assertCountEqual(re.findall(r'id="sys-([^"]+)"', grid), [s['id'] for s in core])
            self.assertCountEqual(re.findall(r'href="#group-([^"]+)"', nav), re.findall(r'id="group-([^"]+)"', grid))
            self.assertEqual(sum(map(int, re.findall(r'<span>([0-9]+)</span>', nav))),
                             sum(bool(s.get('flagship') or s.get('core')) for s in systems))

    def test_roadmap_has_one_public_row_per_item(self):
        item = {'displaySystem': 'child', 'title': 'A'}
        systems = [{'id': 'parent', 'roadmap': [item]}, {'id': 'child'}]
        parent, child = catalog_systems(systems)
        self.assertEqual(parent['roadmap'], [])
        self.assertEqual(child['roadmap'], [item])
        self.assertEqual(systems[0]['roadmap'], [item])

    def test_related_posts_keep_order_and_original_topic(self):
        posts = [{'id': 'new', 'system': 'child'}, {'id': 'old', 'system': 'parent'}]
        self.assertEqual(system_entries({'id': 'child', 'relatedEntries': ['old', 'new']}, posts), posts)
        self.assertEqual(system_entries({'id': 'parent'}, posts), posts[1:])


class RoadmapSummary(unittest.TestCase):
    def test_acceptance_and_stage_links_preserve_their_parent(self):
        root = Path(__file__).resolve().parents[1]
        systems = json.loads((root / 'docs/devlog/systems.json').read_text(encoding='utf-8'))['systems']
        policies = json.loads((root / 'docs/agents/feature-policy.json').read_text(encoding='utf-8'))['features']
        links = [(p['roadmap']['system'], p['roadmap']['id']) for p in policies.values() if p.get('roadmap')]
        self.assertEqual(len(links), len(set(links)))
        for system in systems:
            rows = {r['id']: r for r in system.get('roadmap', []) if 'id' in r}
            for row in rows.values():
                keys = [k for k in ('acceptanceOf', 'partOf') if k in row]
                if not keys:
                    continue
                with self.subTest(system=system['id'], item=row['id']):
                    self.assertEqual(len(keys), 1)
                    parent = rows[row[keys[0]]]
                    self.assertNotEqual(row['id'], parent['id'])
                    self.assertIn((system['id'], row['id']), links)
                    self.assertEqual(row.get('displaySystem'), parent.get('displaySystem'))
                    if keys[0] == 'acceptanceOf':
                        self.assertEqual(parent['status'], 'done')
                        self.assertTrue(parent.get('date'))
                    for key in ('title', 'titleEn', 'text', 'textEn'):
                        self.assertTrue(row[key].strip())

    def test_all_locales_keep_every_station_and_independent_captions(self):
        root = Path(__file__).resolve().parents[1]
        registry = json.loads((root / 'docs/devlog/systems.json').read_text(encoding='utf-8'))
        systems = [s for s in registry['systems'] if s.get('flagship') and s.get('roadmap')]
        self.assertTrue(systems)
        for lang in SITE_LANGS:
            with self.subTest(lang=lang):
                strings = json.loads((root / 'site/i18n' / (lang + '.json')).read_text(encoding='utf-8'))
                ctx = Ctx(lang, strings, SITE_LANGS)
                result = roadmap_lines(systems, ctx)
                rows = re.findall(r'<a class="ln" .*?</a>', result, re.S)
                self.assertEqual(len(rows), len(systems))
                for system, row in zip(systems, rows):
                    items = sorted_roadmap(system['roadmap'])
                    self.assertIn(f'href="roadmap.html#{esc(system["id"])}"', row)
                    self.assertIn(f'--intervals:{max(len(items) - 1, 1)}', row)
                    self.assertEqual(row.count('class="ln-st ln-'), len(items))
                    self.assertEqual(row.count('class="ln-st ln-done"'), sum(it['status'] == 'done' for it in items))
                    self.assertNotIn('class="ln-l"', row)
                    self.assertNotIn('ln-now-m', row)
                    self.assertIn('class="ln-labels"', row)
                    # No summary label is a child of a station.
                    self.assertNotRegex(row, r'class="ln-st [^"]+"[^>]*><i></i><span')
                    for item in items:
                        self.assertIn(f'title="{esc(ctx.loc(item, "title"))}"', row)
                    current = next((it for it in items if it['status'] != 'done'), None)
                    if current:
                        self.assertIn('class="ln-caption ln-caption-current"', row)
                        self.assertIn(esc(ctx.loc(current, 'title')), row)


if __name__ == '__main__':
    unittest.main()
