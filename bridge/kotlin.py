#!/usr/bin/env python3
"""Generate Kotlin, optional Compose adapters and native bindings from Cox exports."""
import argparse
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
kt = {'int':'Long', 'float':'Double', 'str':'String', 'bool':'Boolean'}
jni = {'int':'jlong', 'float':'jdouble', 'str':'jstring', 'bool':'jboolean'}
sig = {'int':'J', 'float':'D', 'str':'Ljava/lang/String;', 'bool':'Z'}
attribute = {'int':'j','float':'d','str':'l','bool':'z'}
reserved = set('as break class continue do else false for fun if in interface is null object package return super this throw true try typealias typeof val var when while'.split())


def ident(name):
    if not re.fullmatch('[A-Za-z_][A-Za-z0-9_]*', name) or not name.strip('_'):
        raise ValueError('Unsupported identifier '+repr(name))
    return '`'+name+'`' if name in reserved else name


def call(*args):
    subprocess.run(args, check=True)


def title(s):
    return s[:1].upper()+s[1:]


def kotlin(fs,package,module,library,compose):
    out = ['// Generated from cox exports. Edit the .cox source instead.', 'package '+package, '']
    if compose:
        out += ['import androidx.compose.runtime.Composable','import androidx.compose.runtime.remember','']
    out += ['object '+module+' {',f'    init {{ System.loadLibrary("{library}") }}']
    records = {}
    names = set()
    for f in fs:
        name = f['name']
        ident(name)
        if name in {'toString','equals','hashCode','getClass','notify','notifyAll','wait','finalize','clone'} or re.fullmatch('native[0-9]+',name):
            raise ValueError('JVM method name conflict: '+name)
        if compose and title(name) in names:
            raise ValueError('Remember function name conflict: '+name)
        names.add(title(name))
        if f['fields']:
            rec = f['result']
            if rec in {module,*kt.values(),'ByteArray','System'}:
                raise ValueError('Kotlin type name conflict: '+rec)
            if rec in records and records[rec]!=f['fields']:
                raise ValueError('Record layout conflict: '+rec)
            records[rec]=f['fields']
    for rec,fields in records.items():
        out += ['','    data class '+ident(rec)+'(']
        out += [f'        val {ident(a["name"])}: {kt[a["type"]]},' for a in fields]
        out += ['    )']
    ui=[]
    for i,f in enumerate(fs):
        name = ident(f['name'])
        typ = kt.get(f['result'],ident(f['result']))
        args = f['args']
        parms = ', '.join(ident(a['name'])+': '+kt[a['type']] for a in args)
        native = ', '.join('p'+str(j)+': '+('ByteArray' if a['type']=='str' else kt[a['type']]) for j,a in enumerate(args))
        actual = ', '.join(ident(a['name'])+('.encodeToByteArray()' if a['type']=='str' else '') for a in args)
        out += ['', f'    private external fun native{i}({native}): {typ}',
                f'    fun {name}({parms}): {typ} = native{i}({actual})']
        if compose:
            result = (module+'.' if f['fields'] else '')+typ
            keys = ', '.join(ident(a['name']) for a in args)
            # A parameter may shadow the first package component.
            params = {a['name'] for a in args}
            receiver = package+'.'+module
            if package.split('.')[0] in params:
                if module in params:
                    raise ValueError('Compose arguments shadow the package and module in '+name)
                receiver = module
            label = 'remember'+module+title(f["name"])
            ui += ['', '@Composable',f'fun {label}({parms}): {result} =',
                   '    remember'+('('+keys+')' if keys else '')+' { '+receiver+'.'+name+'('+keys+') }']
    return '\n'.join(out+['}']+ui)+'\n'


def c_value(typ, expr):
    if typ=='float':
        return f'cx_float_value({expr})'
    return f'cox_text(env,{expr})' if typ=='str' else f'({jni[typ]}){expr}'


def native_code(fs,package,module):
    cls=package.replace('.','/')+'/'+module
    stem='Java_'+cls.replace('_','_1').replace('/','_')
    out=['/* Generated from the compiler-checked Cox interface. */', '#include "jni_helpers.h"']
    for i,f in enumerate(fs):
        symbol='cox_export_'+f['name']
        r=f['result']
        ret=jni.get(r,'jobject')
        args=f['args']
        inputs=''.join(', '+('jbyteArray' if a['type']=='str' else jni[a['type']])+' p'+str(j) for j,a in enumerate(args))
        out+=['',f'extern Value {symbol}(Value *);',
              f'JNIEXPORT {ret} JNICALL {stem}_native{i}(JNIEnv *env, jobject receiver{inputs}) {{',
              '    (void)receiver;',f'    {ret} answer = 0;', '    CxResult result = {0};',
              f'    CxArg args[{max(len(args),1)}] = {{0}};']
        for j,a in enumerate(args):
            if a['type']=='str':
                out.append(f'    if (!cox_input(env,p{j},&args[{j}])) goto done;')
            elif a['type']=='float':
                out.append(f'    args[{j}] = cx_float_arg(p{j});')
            else:
                kind='CX_ABI_'+a['type'].upper()
                out.append(f'    args[{j}] = (CxArg){{{kind}, (int64_t)p{j}, NULL, 0}};')
        out += [f'    if (!cx_invoke({symbol}, {len(args)}, args, &result)) {{',
                '        cox_throw(env,"java/lang/IllegalArgumentException",result.error);',
                '        goto done;', '    }']
        if f['fields']:
            fields=f['fields']
            ctor='('+''.join(sig[a['type']] for a in fields)+')V'
            out += [f'    if ((*env)->EnsureLocalCapacity(env, {len(fields)+10})<0) goto done;',
                    '    jclass cls = (*env)->FindClass(env, "'+cls+'$'+r+'");',
                    '    if (!cls) goto done;',
                    f'    jmethodID init = (*env)->GetMethodID(env,cls,"<init>","{ctor}");',
                    '    if (!init) goto done;', f'    jvalue fields[{len(fields)}] = {{0}};']
            for j,a in enumerate(fields):
                t=a['type']
                out.append(f'    fields[{j}].{attribute[t]} = '+c_value(t, f'cx_field(result.value,{j})')+';')
                if t=='str':
                    out.append(f'    if (!fields[{j}].l || (*env)->ExceptionCheck(env)) goto done;')
            out += ['    answer = (*env)->NewObjectA(env,cls,init,fields);']
        else:
            out.append('    answer = '+c_value(r, 'result.value')+';')
        out+=['done:', '    cx_dispose(&result);']
        for j,a in enumerate(args):
            if a['type']=='str':
                out.append(f'    free((void *)args[{j}].bytes);')
        out+=['    return answer;', '}']
    return '\n'.join(out)+'\n'


def build(opts):
    for name in opts.package.split('.')+[opts.module]:
        if ident(name)!=name:
            raise ValueError('Invalid package or class name: '+name)
    if opts.module in {*kt.values(),'System','ByteArray','Composable'}:
        raise ValueError('Reserved class name')
    if not re.fullmatch('[A-Za-z][A-Za-z0-9_]*',opts.library):
        raise ValueError('Invalid library name')
    cox=opts.compiler.resolve()
    src=opts.input.resolve()
    manifest=json.loads(subprocess.check_output([cox,'exports',src]))
    if manifest.get('abi')!=1 or not manifest.get('functions'):
        raise ValueError('Expected at least one export fn from a Cox ABI 1 compiler')
    fs=manifest['functions']
    data=kotlin(fs,opts.package,opts.module,opts.library,opts.compose)
    c=native_code(fs,opts.package,opts.module)
    platforms=[]
    if opts.target=='android':
        ndk=opts.ndk or os.getenv('ANDROID_NDK_HOME')
        if not ndk:
            raise ValueError('Pass --ndk PATH or set ANDROID_NDK_HOME')
        tool=Path(ndk)/'toolchains/llvm/prebuilt/linux-x86_64/bin'
        for arch,abi,triple in [('arm64','arm64-v8a','aarch64-linux-android'),('x86_64','x86_64','x86_64-linux-android')]:
            platforms.append((arch,abi,[tool/(triple+'26-clang'),'-Wl,-z,max-page-size=16384,-z,common-page-size=16384']))
    elif opts.target=='host':
        jdk=Path(os.environ['JAVA_HOME'])/'include'
        arch={'x86_64':'x86_64','aarch64':'arm64'}[platform.machine()]
        cc = os.getenv('CC', 'cc')
        # Preserve a literal executable path with spaces. Otherwise allow
        # compiler wrappers and quoted flags without invoking a shell.
        command = [cc] if shutil.which(cc) else shlex.split(cc)
        if not command or not command[0]:
            raise ValueError('CC must name a C compiler')
        platforms.append((arch,'host',[*command,'-I'+str(jdk),'-I'+str(jdk/'linux')]))
    opts.out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='cox-build-',dir=opts.out) as tmp:
        stage=Path(tmp)
        cname=stage/(opts.module+'.c')
        cname.write_text(c)
        (stage/'kotlin').mkdir()
        (stage/'kotlin'/(opts.module+'.kt')).write_text(data)
        (stage/'exports.json').write_text(json.dumps(manifest,indent=2)+'\n')
        (stage/'consumer-rules.pro').write_text(
            f'-keep class {opts.package}.{opts.module} {{ *; }}\n'
            f'-keep class {opts.package}.{opts.module}$* {{ *; }}\n')
        for arch,abi,compiler in platforms:
            out=stage/'jniLibs'/abi
            out.mkdir(parents=True)
            objects=[]
            for i,f in enumerate(fs):
                obj=stage/f'function{i}.o'
                call(cox,'build','--target',arch,'--export',f['name'],src,'-o',obj)
                objects.append(obj)
            call(*compiler,'-O2','-std=c11','-DCOX_EMBED','-fPIC','-fvisibility=hidden',
                 '-I'+str(root/'src'),'-I'+str(root/'bridge'),'-fstack-protector-strong',
                 '-shared','-Wl,-z,defs,-z,relro,-z,now,-z,noexecstack',
                 '-Wl,-soname,lib'+opts.library+'.so',cname,root/'src/runtime.c',root/'src/embed.c',
                 *objects,'-o',out/('lib'+opts.library+'.so'))
            for obj in objects:
                obj.unlink()
        for p in stage.rglob('*'):
            if p.is_file():
                dest=opts.out/p.relative_to(stage)
                dest.parent.mkdir(parents=True,exist_ok=True)
                p.replace(dest)
    print(f'{opts.module}: generated {len(fs)} Kotlin bindings for '+opts.target)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('input',type=Path)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--package',required=True)
    parser.add_argument('--module',default='Cox')
    parser.add_argument('--library',default='cox')
    parser.add_argument('--target',choices=['android','host','sources'],default='android')
    parser.add_argument('--compiler',type=Path,default=root/'cox')
    parser.add_argument('--ndk',type=Path)
    parser.add_argument('--compose',action='store_true')
    try:
        build(parser.parse_args())
    except (ValueError,KeyError,OSError,subprocess.CalledProcessError) as err:
        parser.exit(1,'cox-kotlin: '+str(err)+'\n')
