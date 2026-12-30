"""Generate the README files and docs/web site from strings.py.

    python3 -S scripts/site/build.py

Build without site packages so Chinese prose uses native browser line breaking.
Keep short technical terms together and allow paths to wrap in narrow columns.
"""
import hashlib
import html
import os
import re
import sys
from pathlib import Path
from urllib.parse import urljoin

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from strings import BASE, LANGS, S, URLS  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
DOCS = os.path.join(ROOT, 'docs', 'web')
STYLE_VERSION = hashlib.sha256(Path(DOCS, 'style.css').read_bytes()).hexdigest()[:12]

try:
    import budoux
    PARSERS = {'zh-Hans': budoux.load_default_simplified_chinese_parser(),
               'zh-Hant': budoux.load_default_traditional_chinese_parser()}
except ImportError:
    PARSERS = {}

CJK = re.compile(r'[\u3400-\u9fff\uff00-\uffef\u3000-\u303f]')
ASCII_ALNUM = re.compile(r'[A-Za-z0-9]')
TAG = re.compile(r'(<[^>]+>)')

# Keep short Chinese terms, hyphenated compounds, standards and paired model names together.
NOWRAP_TOKENS = re.compile(r'(根目[录錄]|固件|韌體|BE\d+ / BE\d+|\w+(?:-\w+)+(?:\u00a0\d)?|802\.11[a-z]+|Tahoe/Sequoia)')
# A number keeps its unit and a product name keeps its version number (the space becomes a no-break space).
NBSP_PAIRS = [
    re.compile(r'(\d) (GHz|MHz|ГГц|МГц|Mbit/s|Gbit/s)'),
    re.compile(r'\b(Wi-Fi|macOS|Darwin|API|Tahoe|Sequoia|WPA|AX|BE) (\d)'),
]


def md(s, lang):
    """Mini markup to HTML, then line-break care."""
    s = html.escape(s, quote=False)
    s = re.sub(r'`([^`]+)`', r'<code>\1</code>', s)
    s = re.sub(r'\*\*([^*]+)\*\*', r'<strong>\1</strong>', s)

    def link(m):
        key = m.group(2)
        href = key if key.startswith('#') else URLS[key]
        return '<a href="%s">%s</a>' % (href, m.group(1))
    s = re.sub(r'\[([^\]]+)\]\(([^)]+)\)', link, s)
    return breaks(s, lang)


def breaks(s, lang):
    out = []
    in_code = False
    for part in TAG.split(s):
        if TAG.fullmatch(part):
            in_code = part == '<code>' or (in_code and part != '</code>')
            out.append(part)
            continue
        if in_code:
            out.append(part)
            continue
        for rx in NBSP_PAIRS:
            part = rx.sub(lambda m: m.group(1) + chr(0xa0) + m.group(2), part)
        # The no-break words are set aside while BudouX looks at the text, so no hint can land inside them.
        kept = []

        def keep(m):
            kept.append(m.group(0))
            return chr(0xE100 + len(kept) - 1)
        part = NOWRAP_TOKENS.sub(keep, part)
        parser = PARSERS.get(lang)
        if parser and CJK.search(part):
            part = wbr(part, parser)
        part = re.sub('[-]', lambda m: '<span class="nw">%s</span>' % kept[ord(m.group(0)) - 0xE100], part)
        out.append(part)
    return ''.join(out)


def wbr(text, parser):
    """BudouX phrase boundaries as <wbr>, never inside a run of ASCII letters or digits."""
    phrases = parser.parse(text)
    res = phrases[0]
    for ph in phrases[1:]:
        if ASCII_ALNUM.fullmatch(res[-1]) and ASCII_ALNUM.fullmatch(ph[0]):
            res += ph
        else:
            res += '<wbr>' + ph
    return res


def attr(s):
    return html.escape(s, quote=True)


BOOT_CODES = ('-itlawdl', '-itlawdlcoex', '-itlrangingrssi')
BADGES = {
    'ok': ('ok', '✅'), 'dev': ('dev', '🧪'),
    'implemented': ('ok', '✅'), 'developing': ('dev', '🚧'),
}
WFD_CARDS = 'iwn (PAN) / iwm (DQA) / iwx (AX, BE)'
TEST_CODES = ('itlwm_cc=XX', 'itlwm_log=1', 'itlwm_he=0', '-itlwpa2transition',
              'itlrangingrssi=-60', '-itlawdlibssfirst', '-itlawdlindoor', '-noitlwfd')
BUILD_COMMANDS = """git clone https://github.com/acidanthera/MacKernelSDK.git MacKernelSDK
git -C MacKernelSDK checkout 3f750085caa17ec3a7880f11c11bf4f48cd6a164
python3 scripts/prepare_tahoe_sdk.py
scripts/build.sh"""


def flags(codes, descriptions):
    if len(codes) != len(descriptions):
        raise ValueError("Each boot argument needs a description")
    return zip(codes, descriptions)


def hardware_rows(t, md_):
    def code_list(ids):
        return ' '.join('<code>%s</code>' % i for i in ids.split())
    cards_rows = [
        ('Wi-Fi 7', 'BE200, BE202, Killer BE1750 x/w', code_list('272B'), 'iwx GL · c110'),
        ('Wi-Fi 7', 'BE201, Killer BE1750 i/s', code_list('A840 7740 4D40'), 'iwx BZ · FM c107 · GF / HR 100 · WH c110'),
        ('Wi-Fi 7', 'BE211, BE213', code_list('6E70 D240 D340 E340 E440 9327'), 'iwx SC · FM / WH c110 · GF 100 · SC2 WH c110'),
        ('Wi-Fi 6E', 'AX210, Killer AX1675x/w', code_list('2725'), 'iwx Ty · API 89'),
        ('Wi-Fi 6E', 'AX211, AX411', code_list('7A70 7AF0 51F0 51F1 54F0 7F70'), 'iwx SO · GF / GF4 / HR 89 · JF 77'),
        ('Wi-Fi 6 / 6E', 'AX201 (HR2), AX211 (GF), AX411 (GF4)', code_list('2729 7E40'), 'iwx MA-B0 · API 89 (β)'),
        ('Wi-Fi 6', 'AX200, AX201, AX1650', code_list('2723 02F0 06F0 34F0 3DF0 4DF0 43F0 A0F0'), 'iwx, API 77'),
        ('Wi-Fi 5', '9260, 9461, 9462, 9560, 8265, 8260, 7265, 7260, 3168, 3165, 3160', md_(t['see_plist']), 'iwm'),
        ('Wi-Fi 4', '6xxx, 5xxx, 4965, 2200, 2230, 1000, 1030, 100, 105, 130, 135', md_(t['see_plist']), 'iwn'),
    ]
    return cards_rows


def page(code, folder, native, hl):
    t = S[code]
    md_ = lambda x: md(x, code)           # noqa: E731
    up = '' if not folder else '../'
    def badge(status):
        style, icon = BADGES[status]
        return '<span class="pill %s"><span aria-hidden="true">%s</span> %s</span>' % (style, icon, t[status])

    ok = badge('ok')
    cardtxt = {'awdl': t['cards_awdl'], 'all': t['cards_all'], 'ac': t['cards_ac'], 'axbe': t['cards_axbe'], 'ax210': t['cards_ax210'],
               'be': t['cards_be'], 'sap': 'iwm (DQA) / iwx', 'test': t['selected'],
               'wfd': WFD_CARDS}
    ids = ['works', 'cards', 'install', 'continuity', 'report', 'build', 'lineage', 'license']
    nav = '\n'.join('<a href="#%s">%s</a>' % (i, attr(n)) for i, n in zip(ids, t['nav']))

    def href_to(c, f):
        if c == code:
            return './'
        return (up + f + '/') if f else (up or './')
    langs = '\n'.join(
        '<li><a href="%s" hreflang="%s" lang="%s" data-lang="%s"%s>%s<span>%s</span></a></li>' % (
            href_to(c, f), h, h, c.lower(), ' aria-current="true"' if c == code else '', c, n)
        for c, f, n, h in LANGS)
    alternates = '\n'.join(
        '<link rel="alternate" hreflang="%s" href="%s">' % (h, BASE + (f + '/' if f else ''))
        for c, f, n, h in LANGS) + '\n<link rel="alternate" hreflang="x-default" href="%s">' % BASE

    works_rows = []
    for feat, cards, status, note in t['works']:
        cell = badge(status)
        if note:
            cell += ' <span class="snote">%s</span>' % md_(note)
        works_rows.append('<tr><td>%s</td><td>%s</td><td>%s</td></tr>' % (md_(feat), cardtxt[cards], cell))

    cards_rows = hardware_rows(t, md_)
    cards_html = '\n'.join('<tr><td>%s</td><td>%s</td><td>%s</td><td>%s</td></tr>' % (
        '<span class="nw">%s</span>' % g, m, p, h) for g, m, p, h in cards_rows)
    def boot_table(codes, descriptions):
        rows = []
        for flag, desc in flags(codes, descriptions):
            label = f'<code>{flag}</code>'
            if flag == '-itlawdl':
                label = f'<strong>{label}</strong>'
            note = f'<br><small class="snote">{md_(t["cooldown"])}</small>' if flag == 'itlwm_cc=XX' else ''
            rows.append(f'<tr><td>{label}</td><td>{md_(desc)}{note}</td></tr>')
        rows = '\n'.join(rows)
        return (f'<div class="table-wrap"><table><thead><tr>{th(t["th_boot"])}</tr></thead>'
                f'<tbody>{rows}</tbody></table></div>')

    cred = '\n'.join('<li>%s</li>' % md_(c) for c in t['cred'])
    steps = '\n'.join('<li>%s</li>' % md_(c) for c in t['steps'])
    awdl_li = '\n'.join('<li>%s</li>' % md_(c) for c in t['awdl_li'])
    chain = '\n'.join('<li><strong>%s</strong><span>%s</span></li>' % (a, md_(b)) for a, b in zip(
        ['itlwm', 'laobamac/itlwm', 'Eric-AirportItlwm'], t['chain']))
    st = t['stats']
    th = lambda cols: ''.join('<th>%s</th>' % md_(c) for c in cols)   # noqa: E731
    desc = t['sub'] if code != 'en-US' else (
        'Native macOS Wi-Fi for Intel cards, from 802.11n to Wi-Fi 7. macOS 14 Sonoma to 27 Golden Gate, WPA3, '
        '6 GHz, 802.11be, BE200 / BE201 and every card itlwm supports.')
    is_root = not folder
    root_js = '<script>var SITE_ROOT=true;</script>\n' if is_root else ''

    doc = f'''<!DOCTYPE html>
<html lang="{hl}" data-lang="{code.lower()}">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="color-scheme" content="light dark">
<title>{attr(t['title'])}</title>
<meta name="description" content="{attr(desc)}">
<link rel="canonical" href="{BASE + (folder + '/' if folder else '')}">
{alternates}
<link rel="icon" type="image/png" href="{up}logo.png">
<link rel="stylesheet" href="{up}style.css?v={STYLE_VERSION}">
{root_js}<script src="{up}lang.js"></script>
<script defer src="{up}app.js"></script>
</head>
<body>
<a class="skip" href="#main">{attr(t['skip'])}</a>
<header class="top"><div class="bar">
<a class="brand" href="#top"><img src="{up}logo.png" width="28" height="28" alt="">Eric-AirportItlwm</a>
<button class="burger" type="button" aria-label="{attr(t['menu'])}" aria-expanded="false" aria-controls="sections"><span></span><span></span><span></span></button>
<nav id="sections" aria-label="{attr(t['nav_aria'])}">
{nav}
</nav>
<details class="lang">
<summary aria-label="Language"><span lang="{hl}">{code}</span></summary>
<ul>
{langs}
</ul>
</details>
</div></header>
<main id="main">
<section class="hero" id="top"><div class="wrap hero-grid">
<div class="hero-text">
<p class="eyebrow">{md_(t['eyebrow'])}</p>
<h1>{md_(t['h1'])}</h1>
<p class="sub">{md_(t['sub'])}</p>
<p class="lead">{md_(t['lead'])}</p>
<p class="cta"><a class="btn primary" href="{URLS['latest']}">{t['cta'][0]}</a><a class="btn" href="{URLS['repo']}">{t['cta'][1]}</a><a class="btn" href="{URLS['issues']}">{t['cta'][2]}</a></p>
<p class="credit-line">{md_(t['credit'])}</p>
<p class="star-line">{md_(t['star'])}</p>
</div>
<div class="hero-art"><img src="{up}logo.png" width="256" height="256" alt="Eric-AirportItlwm"></div>
</div>
<div class="wrap"><dl class="stats">
<div><dt>{st[0]}</dt><dd><span class="num">2882</span> <span class="unit">Mbit/s</span></dd></div>
<div><dt>{st[1]}</dt><dd><span class="num">2.55</span> <span class="unit">Gbit/s</span></dd></div>
<div><dt>{st[2]}</dt><dd><span class="num">1.84</span> <span class="unit">Gbit/s</span></dd></div>
<div><dt>{st[3]}</dt><dd><span class="num">320</span> <span class="unit">{'МГц' if code == 'ru' else 'MHz'}</span></dd></div>
</dl><p class="note">{md_(t['note'])}</p>
<ul class="chips"><li>macOS 14–27</li><li>x86_64</li><li>GPL-2.0</li></ul></div>
</section>
<section id="works"><div class="wrap"><h2>{md_(t['works_h2'])}</h2>
<div class="table-wrap"><table><thead><tr>{th(t['th_works'])}</tr></thead><tbody>
{chr(10).join(works_rows)}
</tbody></table></div></div></section>
<section id="cards"><div class="wrap"><h2>{md_(t['cards_h2'])}</h2>
<div class="table-wrap"><table class="cards"><thead><tr>{th(t['th_cards'])}</tr></thead><tbody>
{cards_html}
</tbody></table></div><p>{md_(t['cards_p'])}</p></div></section>
<section id="install"><div class="wrap"><h2>{md_(t['install_h2'])}</h2>
<p>{md_(t['wfd_install'])}</p>
<h3>{md_(t['auto_h3'])}</h3>
<p>{md_(t['tool_p'])}</p><p>{md_(t['guide'])}</p>
<h3>{md_(t['manual_h3'])}</h3>
<ol class="steps">
{steps}
</ol>
<h3>{md_(t['boot_h3'])}</h3>
{boot_table(BOOT_CODES, t['boot'])}
<details class="boot-extra"><summary>{md_(t['test_h3'])}</summary>
{boot_table(TEST_CODES, t['test_boot'])}
</details></div></section>
<section id="continuity"><div class="wrap"><h2>{md_(t['cont_h2'])}</h2>
<p>{ok}</p>
<h3>{md_(t['hot_h3'])}</h3><p>{md_(t['hot_p'])}</p>
<h3>{md_(t['awdl_h3'])}</h3><p>{md_(t['awdl_p'])}</p><ul>
{awdl_li}
</ul><h3>{md_(t['mirror_h3'])} · 🧪 {md_(t['dev'])}</h3><p>{md_(t['mirror_p'])}</p>
<h3>{md_(t['sap_h3'])}</h3><p>{md_(t['sap_p'])}</p></div></section>
<section id="report"><div class="wrap"><h2>{md_(t['rep_h2'])}</h2><p>{md_(t['record'])}</p><p>{md_(t['rep_p'])}</p><p><a class="btn" href="{URLS['newissue']}">{t['rep_btn']}</a></p></div></section>
<section id="build"><div class="wrap"><h2>{md_(t['build_h2'])}</h2>
<div class="code"><button type="button" class="copy" data-copied="{attr(t['copied'])}" hidden>{t['copy']}</button><pre><code>{html.escape(BUILD_COMMANDS)}</code></pre></div>
<p>{md_(t['build_p'])}</p>
<p><a href="{URLS['maintenance']}">{md_(t['maintenance'])}</a></p>
<p><a href="https://github.com/Ersiter/Eric-AirportItlwm/tree/main/docs/firmware">{md_(t['firmware'])}</a> · <a href="{'../../' if folder else '../'}firmware/index.html">{md_(t['explorer'])}</a></p></div></section>
<section class="lineage" id="lineage"><div class="wrap">
<h2>{md_(t['lin_h2'])}</h2>
<p class="big">{md_(t['lin_big'])}</p>
<ol class="chain">
{chain}
</ol>
<p>{md_(t['lin_flow'])}</p>
<h3>{md_(t['cred_h3'])}</h3>
<ul class="credits">
{cred}
</ul></div></section>
<section id="license"><div class="wrap"><h2>{md_(t['lic_h2'])}</h2><p>{md_(t['lic_p'])}</p></div></section>
</main>
<footer><div class="wrap"><p>Eric-AirportItlwm · <a href="{URLS['repo']}">{t['foot'][0]}</a> · <a href="{URLS['releases']}">{t['foot'][1]}</a> · <a href="{URLS['issues']}">{t['foot'][2]}</a></p></div></footer>
</body>
</html>
'''
    # Every link that leaves the site opens in a new tab; the language menu and in-page anchors stay put.
    doc = re.sub(r'<a ((?:class="[^"]*" )?href="https?://[^"]*")', r'<a target="_blank" rel="noopener noreferrer" \1', doc)
    return doc



def readme(code):
    t = S[code]
    targets = {'be': 'docs/Intel-Wi-Fi-7.md', 'tool': 'docs/Eric-Wireless-Tool.md',
               'rtgd': 'tools/eric-awdl-rtgd', 'enterprise': 'docs/WPA3-Enterprise.md',
               'plist': 'AirportItlwm/WCL/Info.plist', 'license': 'LICENSE',
               'goldengate': 'AirportItlwm/WCL/GoldenGate.md',
               'fwlicense': 'iwlwifi-firmware-license'}
    targets['recording'] = targets['tool'] + '#record-a-problem'
    targets['regulatory'] = targets['be'] + '#country-codes'
    targets['sharing'] = targets['be'] + '#internet-sharing'
    def link(text):
        return re.sub(r'\[([^\]]+)\]\(([^)]+)\)',
                      lambda m: '[' + m[1] + '](' + targets.get(m[2], URLS.get(m[2], m[2])) + ')', text)
    def table(headers, rows):
        return '\n'.join(['| ' + ' | '.join(headers) + ' |',
                          '| ' + ' | '.join('---' for _ in headers) + ' |'] +
                         ['| ' + ' | '.join(link(str(cell)).replace('|', '\\|') for cell in row) + ' |' for row in rows])
    def section(anchor, title, body):
        return '<a id="' + anchor + '"></a>\n\n## ' + title + '\n\n' + body
    other = 'README.zh-CN.md' if code == 'en-US' else 'README.md'
    other_name = '简体中文' if code == 'en-US' else 'English'
    out = ['<p align="center"><img src="Assets/logo.png" width="160" alt="Eric-AirportItlwm"></p>',
           '<h1 align="center">Eric-AirportItlwm</h1>',
           '<p align="center"><b>' + t['h1'] + '</b><br>' + t['sub'] + '</p>',
           '<p align="center"><a href="https://github.com/Ersiter/Eric-AirportItlwm/releases/latest"><img src="https://img.shields.io/github/v/release/Ersiter/Eric-AirportItlwm?label=release"></a> <img src="https://img.shields.io/badge/macOS-14--27-blue"> <img src="https://img.shields.io/badge/arch-x86__64-lightgrey"> <img src="https://img.shields.io/badge/license-GPL--2.0-green"></p>',
           '<p align="center"><a href="' + other + '">' + other_name + '</a></p>',
           link(t['star']), '---', t['lead']]
    cards = {k: t['cards_' + k] for k in ['all', 'ac', 'axbe', 'ax210', 'be', 'awdl']}
    cards.update(sap='iwm (DQA) / iwx', test=t['selected'], wfd=WFD_CARDS)
    works = [(feature, cards[family], BADGES[status][1] + ' ' + t[status] +
              (' · ' + note if note else '')) for feature, family, status, note in t['works']]
    out.append(section('works', t['works_h2'], table(t['th_works'], works) + '\n\n2882 Mbit/s · TX 2.55 Gbit/s · RX 1.84 Gbit/s\n\n' + link(t['note'])))
    rows = hardware_rows(t, link)
    rows = [tuple(re.sub(r'<code>(.*?)</code>', r'`\1`', cell) for cell in row) for row in rows]
    out.append(section('cards', t['cards_h2'], table(t['th_cards'], rows) + '\n\n' + link(t['cards_p'])))
    def boot_table(codes, descriptions):
        rows = []
        for flag, desc in flags(codes, descriptions):
            label = f'`{flag}`'
            if flag == '-itlawdl':
                label = f'**{label}**'
            note = '<br><sub>' + link(t['cooldown']) + '</sub>' if flag == 'itlwm_cc=XX' else ''
            rows.append((label, link(desc) + note))
        return table(t['th_boot'], rows)

    out.append(section('install', t['install_h2'], link(t['wfd_install']) + '\n\n### ' + t['auto_h3'] + '\n\n' +
               link(t['tool_p']) + '\n\n' + link(t['guide']) + '\n\n### ' + t['manual_h3'] + '\n\n' +
               '\n'.join(str(i) + '. ' + link(step)
               for i, step in enumerate(t['steps'], 1)) +
               '\n\n### ' + t['boot_h3'] + '\n\n' +
               boot_table(BOOT_CODES, t['boot']) +
               '\n\n<details>\n<summary>' + t['test_h3'] + '</summary>\n\n' +
               boot_table(TEST_CODES, t['test_boot']) + '\n\n</details>'))
    out.append(section('continuity', t['cont_h2'], '✅ ' + t['ok'] + '\n\n### ' + t['hot_h3'] + '\n\n' + link(t['hot_p']) +
               '\n\n### ' + t['awdl_h3'] + '\n\n' + link(t['awdl_p']) + '\n\n' +
               '\n'.join('- ' + link(item) for item in t['awdl_li']) +
               '\n\n### ' + t['mirror_h3'] + ' · 🧪 ' + t['dev'] + '\n\n' + link(t['mirror_p']) +
               '\n\n### ' + t['sap_h3'] + '\n\n' + link(t['sap_p'])))
    out.append(section('report', t['rep_h2'], link(t['record']) + '\n\n' + link(t['rep_p'])))
    out.append(section('build', t['build_h2'], '```sh\n' + BUILD_COMMANDS + '\n```\n\n' + link(t['build_p']) +
               '\n\n[' + t['maintenance'] + '](docs/Maintenance.md)\n\n' +
               f"[{t['firmware']}](docs/firmware/README.md) · [{t['explorer']}]({urljoin(BASE, '../firmware/')})"))
    out.append(section('lineage', t['lin_h2'], link(t['lin_flow']) + '\n\n### ' + t['cred_h3'] +
               '\n\n' + '\n'.join('- ' + link(item) for item in t['cred'])))
    out.append(section('license', t['lic_h2'], link(t['lic_p'])))
    return '\n\n'.join(out) + '\n'


def redirect_page(lang, target, canonical):
    return (f'<!DOCTYPE html>\n<html lang="{lang}">\n<head>\n'
            '<meta charset="utf-8">\n'
            '<meta name="viewport" content="width=device-width, initial-scale=1">\n'
            f'<meta http-equiv="refresh" content="0; url={target}">\n'
            f'<link rel="canonical" href="{canonical}">\n'
            '<meta name="color-scheme" content="light dark">\n'
            '<meta name="theme-color" content="#fbfcfe" media="(prefers-color-scheme: light)">\n'
            '<meta name="theme-color" content="#080d17" media="(prefers-color-scheme: dark)">\n'
            '<title>Eric-AirportItlwm</title>\n'
            '<style>html,body{margin:0;min-height:100%;background:#fbfcfe;color-scheme:light dark}@media(prefers-color-scheme:dark){html,body{background:#080d17}}</style>\n'
            '</head>\n<body></body>\n</html>\n')


def main():
    for code, name in [("en-US", "README.md"), ("zh-Hans", "README.zh-CN.md")]:
        Path(ROOT, name).write_text(readme(code), encoding="utf-8")
    for code, folder, native, hl in LANGS:
        assert set(S[code]) == set(S['en-US']), (code, set(S['en-US']) ^ set(S[code]))
        d = os.path.join(DOCS, folder) if folder else DOCS
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, 'index.html'), 'w', encoding='utf-8', newline='\n') as f:
            f.write(page(code, folder, native, hl))
    # Redirect-only pages stay blank and match the main site's dark background.
    Path(ROOT, 'docs', 'index.html').write_text(
        redirect_page('en', 'web/', BASE), encoding='utf-8')
    # The first version of the Chinese page lived at /zh/.
    os.makedirs(os.path.join(DOCS, 'zh'), exist_ok=True)
    with open(os.path.join(DOCS, 'zh', 'index.html'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(redirect_page('zh-Hans', '../zh-hans/', BASE + 'zh-hans/'))


if __name__ == '__main__':
    main()
