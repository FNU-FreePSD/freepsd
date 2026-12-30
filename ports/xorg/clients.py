"""Build the local X11 client libraries, TinyWM and the OpenProninx terminal."""

from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import re
import shutil
import subprocess
import sys


def build_clients(src, base, install, headers):
    port = Path('ports/xorg/client')
    xlib = src / 'libX11-1.8.12'
    xcb = src / 'libxcb-1.17.0/src'
    proto = src / 'xcb-proto-1.17.0'
    au = src / 'libXau-1.0.12'
    lib = src / 'lib'
    lib.mkdir(exist_ok=True)
    (lib / 'xcb').symlink_to(xcb.resolve(), target_is_directory=True)
    subprocess.run(['patch', '-d', src, '-p1'], stdin=(port / 'clients.patch').open(), check=True)
    for name in ['xproto', 'bigreq', 'xc_misc']:
        subprocess.run([sys.executable, 'c_client.py', '-c', 'xcb', '-l', 'xcb',
                        '-s', 'xcb', (proto / 'src' / (name + '.xml')).resolve()],
                       cwd=xcb, env=dict(os.environ, PYTHONPATH=str(proto.resolve())), check=True)
    conf = xlib / 'include/X11/XlibConf.h'
    conf.write_text(conf.with_suffix('.h.in').read_text())
    keys = xlib / 'src/util/makekeys'
    subprocess.run(['cc', '-o', keys, keys.with_suffix('.c')], check=True)
    with (xlib / 'src/ks_tables.h').open('w') as stream:
        subprocess.run([keys, headers/'X11/keysymdef.h', headers/'X11/XF86keysym.h'],
                       stdout=stream, check=True)
    flags = ['clang', '-target', 'x86_64-unknown-none-elf', '-nostdinc', '-Iinclude', '-I.',
             '-std=gnu11', '-O2', '-fno-pic', '-fno-stack-protector', '-fno-strict-aliasing',
             '-ffunction-sections', '-fdata-sections', '-DHAVE_CONFIG_H', '-include', 'config.h']
    includes = [port, lib, xlib/'include', xlib/'include/X11', xlib/'src',
                xlib/'src/xcms', xlib/'src/xlibi18n', au/'include', headers]
    flags.extend('-I' + str(d) for d in includes)

    def compile_source(file):
        obj = file.with_suffix('.o')
        subprocess.run([*flags, '-c', file, '-o', obj], check=True)
        return obj

    def sources(folder, makefile, variable):
        text = (folder / makefile).read_text().replace('\\\n', ' ')
        line = next(line for line in text.splitlines() if line.startswith(variable + ' ='))
        return [folder / name for name in re.findall(r'[\w-]+\.c', line)]

    def link(name, files):
        subprocess.run(['ld.lld', '-T', 'user/user.ld', '--gc-sections', '-o', install/'bin'/name,
                        base/'lib/csu/crt0.o', *files, '-L'+str(base/'lib'), '-L'+str(lib),
                        '-lX11', '-lxcb', '-lXau', '-lutil', '-lm', '-lc', '-lfnu'], check=True)

    x11_files = sources(xlib/'src', 'Makefile.am', 'libX11_la_SOURCES')
    x11_files += [file for file in (xlib/'src/xlibi18n').glob('*.c')
                  if file.stem not in ('xim_trans', 'XlcDL', 'XlcSL')]
    x11_files += list((xlib/'modules/lc').glob('*/*.c'))
    with ThreadPoolExecutor(8) as pool:
        for name, files in [('xcb', list(xcb.glob('*.c'))),
                            ('Xau', list(au.glob('Au*.c'))), ('X11', x11_files)]:
            objects = list(pool.map(compile_source, sorted(files)))
            subprocess.run(['llvm-ar', 'rcs', lib/('lib'+name+'.a'), *objects], check=True)
        shutil.copyfile(port/'tinywm.c', src/'tinywm.c')
        link('tinywm', [compile_source(src/'tinywm.c')])
        flags.extend(['-Ikern', '-I' + str(base/'kern')])
        shutil.copyfile('kern/teken.c', src/'teken.c')
        shutil.copyfile(port/'fnuterm.c', src/'fnuterm.c')
        link('fnuterm', [compile_source(src/'teken.c'), compile_source(src/'fnuterm.c')])

    locale = install / 'share/X11/locale'
    (locale / 'C').mkdir(parents=True)
    (locale / 'locale.dir').write_text('C/XLC_LOCALE: C\n')
    data = (xlib/'nls/C/XLC_LOCALE.pre').read_text()
    (locale/'C/XLC_LOCALE').write_text(data.replace('XCOMM', '#'))
    fonts = install / 'share/fonts/misc'
    fonts.mkdir(parents=True)
    bdf = src / 'font-misc-misc-1.1.3/9x15.bdf'
    subprocess.run(['bdftopcf', '-o', fonts/'9x15.pcf', bdf], check=True)
    name = next(line[5:] for line in bdf.read_text().splitlines() if line.startswith('FONT '))
    (fonts/'fonts.dir').write_text('1\n9x15.pcf ' + name.lower() + '\n')
    (fonts/'fonts.alias').write_text('9x15 ' + name.lower() + '\n')
