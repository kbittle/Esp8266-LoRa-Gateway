#!/usr/bin/env python3
"""
Checks on the embedded web page (main/index.html) that need no device:

  1. %TOKEN% placeholders appear in the page in exactly the order root_get_handler()
     in webserver.c substitutes them (it walks the page once, front to back).
  2. The page's JavaScript parses (node).
  3. Every element id the script looks up exists in the page.
  4. The page's airtime estimate and bandwidth table match the SX1276 datasheet formula
     and the firmware's table in lora.c (node).

    check_page.py MAIN_DIR [--node "node"]

--node is the command that runs Node.js reading a program from stdin
(default "node"; e.g. "docker run -i --rm node:20-alpine node").
"""
import argparse
import json
import math
import os
import re
import shlex
import subprocess
import sys

failures = []


def fail(msg):
    failures.append(msg)
    print('  FAIL ' + msg)


def ok(msg):
    print('  ok   ' + msg)


def function_body(src, name):
    m = re.search(r'^[^\n]*\b' + name + r'\s*\([^)]*\)\s*\{', src, re.M)
    if not m:
        return None
    depth, i = 0, m.end() - 1
    while i < len(src):
        depth += {'{': 1, '}': -1}.get(src[i], 0)
        if depth == 0:
            return src[m.start():i + 1]
        i += 1
    return None


def check_tokens(html, c_src):
    body = function_body(c_src, 'root_get_handler')
    if body is None:
        return fail('root_get_handler not found in webserver.c')
    c_tokens = re.findall(r'"(%[A-Z_]+%)"', body)
    page_tokens = re.findall(r'%[A-Z][A-Z_]+%', html)
    if not c_tokens:
        return fail('no template tokens found in root_get_handler')
    if c_tokens == page_tokens:
        return ok('template: %d placeholders, same order in index.html and webserver.c' % len(c_tokens))
    for i, (a, b) in enumerate(zip(c_tokens, page_tokens)):
        if a != b:
            return fail('template: placeholder #%d is %s in index.html but webserver.c fills %s '
                        '(everything after it would be filled with the wrong values)' % (i + 1, b, a))
    fail('template: index.html has %d placeholders, webserver.c fills %d'
         % (len(page_tokens), len(c_tokens)))


def scripts(html):
    return re.findall(r'<script[^>]*>(.*?)</script>', html, re.S)


def check_ids(html):
    js = '\n'.join(scripts(html))
    used = set(re.findall(r"(?:\$|setText|setState|getElementById)\(\s*'([^']+)'", js))
    used |= set(re.findall(r"\[\s*'[\w-]+'\s*,\s*'([\w-]+)'\s*\]", js))     # [['freq', 'tx-freq'], ...]
    defined = set(re.findall(r'\bid\s*=\s*"([^"]+)"', html))
    missing = sorted(used - defined)
    if missing:
        fail('element ids used by the script but not in the page: ' + ', '.join(missing))
    else:
        ok('script: all %d element ids it uses exist in the page' % len(used))
    dup = sorted({i for i in re.findall(r'\bid\s*=\s*"([^"]+)"', html)
                  if len(re.findall(r'\bid\s*=\s*"' + re.escape(i) + '"', html)) > 1})
    if dup:
        fail('duplicate element ids: ' + ', '.join(dup))


def ref_airtime(length, sf, bw, cr, pre, crc):
    """SX1276 datasheet 4.1.1.7, explicit header."""
    ts = 2.0 ** sf / bw * 1000
    de = 1 if ts > 16 else 0
    n = 8 * length - 4 * sf + 28 + (16 if crc else 0)
    sym = 8 + max(math.ceil(n / (4 * (sf - 2 * de))) * (cr + 4), 0)
    return (pre + 4.25) * ts + sym * ts


def check_js(html, lora_src, node_cmd):
    m = re.search(r'static const uint32_t s_bw_hz\[\]\s*=\s*\{([^}]*)\}', lora_src)
    if not m:
        return fail('s_bw_hz not found in lora.c')
    c_bw = [int(x) for x in re.findall(r'\d+', m.group(1))]

    js = '\n'.join(scripts(html))
    airtime = function_body(js, 'function airtime')
    bw_m = re.search(r'var BW_HZ\s*=\s*(\[[^\]]*\])', js)
    if not airtime or not bw_m:
        return fail('airtime() or BW_HZ not found in the page script')

    cases = [(l, sf, bw, cr, pre, crc)
             for sf in range(7, 13) for bw in c_bw for cr in range(1, 5) for crc in (0, 1)
             for pre in (6, 8, 12) for l in (0, 1, 5, 12, 51, 64, 100, 222, 255)]
    program = '''
const vm = require('vm');
const src = %s;
const out = { syntax: [], bw: null, airtime: [] };
src.forEach(function (s, i) {
  try { new vm.Script(s, { filename: 'index.html script ' + (i + 1) }); }
  catch (e) { out.syntax.push(String(e)); }
});
%s
out.bw = %s;
%s.forEach(function (c) { out.airtime.push(airtime(c[0], c[1], c[2], c[3], c[4], c[5])); });
process.stdout.write(JSON.stringify(out));
''' % (json.dumps(scripts(html)), airtime, bw_m.group(1), json.dumps(cases))

    try:
        r = subprocess.run(shlex.split(node_cmd), input=program, capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.TimeoutExpired) as e:
        return fail('could not run node (%s): %s' % (node_cmd, e))
    if r.returncode != 0:
        return fail('node failed: ' + r.stderr.strip()[-2000:])
    out = json.loads(r.stdout)

    if out['syntax']:
        for e in out['syntax']:
            fail('script syntax: ' + e)
    else:
        ok('script: %d <script> blocks parse' % len(scripts(html)))

    if out['bw'] != c_bw:
        fail('BW_HZ in the page %s differs from s_bw_hz in lora.c %s' % (out['bw'], c_bw))
    else:
        ok('bandwidth table matches lora.c (%d entries)' % len(c_bw))

    worst = 0.0
    for c, got in zip(cases, out['airtime']):
        want = ref_airtime(*c)
        worst = max(worst, abs(got - want))
        if abs(got - want) > 1e-6:
            return fail('page airtime(len=%d, sf=%d, bw=%d, cr=%d, preamble=%d, crc=%d) = %.4f ms, '
                        'datasheet %.4f ms' % (c + (got, want)))
    ok('page airtime estimate matches the datasheet formula (%d cases)' % len(cases))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('main_dir')
    ap.add_argument('--node', default=os.environ.get('NODE', 'node'))
    a = ap.parse_args()
    read = lambda f: open(os.path.join(a.main_dir, f), encoding='utf-8').read()
    html, web_c, lora_c = read('index.html'), read('webserver.c'), read('lora.c')

    check_tokens(html, web_c)
    check_ids(html)
    check_js(html, lora_c, a.node)

    print('web page: %d failed' % len(failures))
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()
