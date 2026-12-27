#!/usr/bin/env python3
"""What .github/workflows/nexus-upload.yml sends to Nexus Mods along with the zip, taken from nexus/: python nexus_release.py <tag> [--page]

  Without --page: writes changelog and description to $GITHUB_OUTPUT (or prints them). The changelog is the release's section of nexus/changelog.md
  as plain text, the description what nexus/zip-description.txt begins with, as far as Nexus allows (255 characters, whole sentences).
  --page: the API cannot change the page's own text (2026-12), but it can read it: says what is still the old text there.
"""
import html, json, os, re, subprocess, sys

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
read = lambda n: open(os.path.join(root, 'nexus', n), encoding='utf-8').read().replace('\r\n', '\n')
MOD = 'https://api.nexusmods.com/v3/games/callofdutymodernwarfare3/mods/29'

def section(tag):
    m = re.search(r'^## ' + re.escape(tag) + r'\b[^\n]*\n(.*?)(?=^## v|\Z)', read('changelog.md'), re.S | re.M)
    if not m: sys.exit('nexus/changelog.md has no section for ' + tag)
    t = re.sub(r'\[([^\]]+)\]\((https?://[^)]+)\)', r'\1 (\2)', m.group(1)); t = re.sub(r'\*\*(.+?)\*\*', r'\1', t); return re.sub(r'`([^`]*)`', r'\1', t).strip()

def short(tag, most=255):
    t = ' '.join(read('zip-description.txt').split())
    if not t.startswith(tag): sys.exit('nexus/zip-description.txt is not about ' + tag)
    if len(t) <= most: return t
    cut = max(t.rfind('. ', 0, most), t.rfind('), ', 0, most), t.rfind(', ', 0, most)); return t[:cut if cut > 100 else most - 3].rstrip(' ,.') + '...'

def plain(t): # both sides without what Nexus rewrites (line breaks, entities)
    return re.sub(r'\s+', ' ', html.unescape(re.sub(r'<br ?/?>', ' ', t))).strip()

def page():
    d = json.loads(subprocess.run(['curl', '-sf', '-m', '30', '-A', 'MW32011NCP-release-check', MOD], capture_output=True, check=True).stdout)['data']; todo = []
    if plain(d.get('description') or '') != plain(read('description.bbcode.txt')): todo.append('**Description**: paste `nexus/description.bbcode.txt`')
    if 'summary' in d and plain(d['summary'] or '') != plain(read('summary.txt')): todo.append('**Summary**: paste `nexus/summary.txt`')
    return '### Nexus page\n' + ('Still the old text there (the API cannot change it):\n' + '\n'.join('- ' + x for x in todo) + '\n\nhttps://www.nexusmods.com/callofdutymodernwarfare3/mods/29\n' if todo else 'Its text is up to date.\n')

if __name__ == '__main__':
    if '--page' in sys.argv:
        s = page(); print(s)
        if os.environ.get('GITHUB_STEP_SUMMARY'): open(os.environ['GITHUB_STEP_SUMMARY'], 'a', encoding='utf-8').write(s)
    else:
        out = {'changelog': section(sys.argv[1]), 'description': short(sys.argv[1])}
        if os.environ.get('GITHUB_OUTPUT'):
            with open(os.environ['GITHUB_OUTPUT'], 'a', encoding='utf-8') as f:
                for k, v in out.items(): f.write('%s<<NEXUS_TEXT_END\n%s\nNEXUS_TEXT_END\n' % (k, v))
        else: print(json.dumps(out, indent=1, ensure_ascii=False))
