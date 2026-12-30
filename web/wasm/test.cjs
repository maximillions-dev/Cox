// node web/wasm/test.cjs [path-to-engine.js]
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const {runInThisContext} = require('node:vm');
const root = path.resolve(__dirname, '../..');
const engine = process.argv[2] || path.join(root, 'build/web/engine.js');
const example = name => fs.readFileSync(path.join(root, 'examples', name), 'utf8');
const file = fs.readFileSync(engine, 'utf8');
const js = engine.endsWith('.html') ? JSON.parse(file.match(/^const engine = (.+);$/m)[1]) : file;
runInThisContext(js, {filename: 'engine.js'});

let checks = 0;
async function check(input, expected, code = 0, error = '') {
    const result = await coxRun(input);
    assert.equal(result.code, code, result.stderr);
    for (const [got, want] of [[result.stdout, expected], [result.stderr, error]]) {
        if (want instanceof RegExp) assert.match(got, want);
        else assert.equal(got, want);
    }
    checks++;
}

async function suite() {
    const hello = {source: example('hello.cox')};
    await check(hello, 'Hello, world!\n');
    await check({source: 'fn main() {\n// total\rprintln(42)\n}'}, '42\n');
    await check({source: '\uFEFFuse "lib.cox"\nfn main() { print(label()) }',
                 files: {'lib.cox': '\uFEFFfn label() -> str { return "\uFEFFok" }'}}, '\uFEFFok');
    await check({filename: '-', source: 'fn main() { println(line() or "eof") }', stdin: 'ok'}, 'ok\n');
    await check({...hello, args: ['Olá, 世界']}, 'Hello, Olá, 世界!\n');
    await check({...hello, mode: 'ir'}, /main\/0.*\[entry\]/);
    await check({mode: 'check', source: 'fn twice(x: int) -> int { return x * 2 }'}, '');
    const exported = 'export fn twice(x: int) -> int { return x * 2 }';
    await check({mode: 'exports', source: exported},
                '{"abi":1,"functions":[{"name":"twice","args":[{"name":"x","type":"int"}],"result":"int","fields":[]}]}\n');
    await check({mode: 'test', source: exported + ' test "double" { assert(twice(21) == 42) }'}, /1 test passed/);
    await check({mode: 'exports', source: 'export fn f(xs: [int]) -> int { return xs[0] }'},
                '', 1, /export arguments must be int, float, bool or str/);
    const report = 'artist,seconds\r\nAzul,45.25\r\nLago,150.0\r\n"Rosa, Ana",90.0\r\n';
    await check({source: example('plays.cox')}, report);
    await check({mode: 'test', source: example('plays.cox')}, /3 tests passed/);
    await check({source: example('count.cox'), stdin: 'A b A\nb c A\n'}, 'a\t3\nb\t2\nc\t1\n');
    await check({mode: 'eval', source: 'math.sqrt(stats.mean([1.0, 7.0]) or 0.0)'}, '2.0\n');
    await check({mode: 'eval', source: 'path.extension("music/take.wav")'}, 'wav\n');
    await check({mode: 'eval', source: 'utf8.len("🎧ação") or -1'}, '5\n');
    await check({mode: 'eval', source: 'parse_float("5e-324") or 0.0'}, '5e-324\n');
    await check({mode: 'eval', source: '1_2.5_0E-0_1 + 0.75'}, '2.0\n');
    await check({mode: 'eval', source: '1e308 * 2.0'}, '', 1, /float overflow/);
    await check({mode: 'eval', source: '{"a": 1.0}["b"]'}, '', 1, /missing map key/);
    await check({source: 'fn main() { var m = {"a": 2.0}; let old = m; m["a"] += 0.5; println(old["a"], " ", m["a"]) }'}, '2.0 2.5\n');
    if (engine.endsWith('.html')) {
        const samples = JSON.parse(file.match(/^const samples = (.+);$/m)[1]);
        const count = samples.find(x => x.name === 'count.cox');
        await check({source: count.source, stdin: count.stdin}, 'bass\t3\ndrum\t2\nsnare\t1\n');
        await check({source: samples.find(x => x.name === 'plays.cox').source}, report);
        const tempo = {source: samples.find(x => x.name === 'tempo.cox').source};
        await check(tempo, '120 BPM\nQuarter note  500 ms\nEighth note   250 ms\n');
        await check({...tempo, mode: 'test'}, /3 tests passed/);
        await check({...tempo, mode: 'exports'}, /"name":"tap".*"result":"Reading"/);
    }
    await check({mode: 'test', source: 'test "arithmetic" { assert(2 + 3 == 5) }'}, /1 test passed/);
    await check({mode: 'eval', source: '2 + 5 * 8'}, '42\n');
    await check({mode: 'eval', source: 'get(args(), 0) or "none"', args: ['Olá']}, 'Olá\n');
    await check({mode: 'eval', source: 'unknown'}, '', 1, /<eval>:1:\d+.*unknown/);
    await check({mode: 'eval', source: '1\0+ 2'}, '', 1, /NUL/);
    await check({mode: 'each', source: '(parse_int(it) or continue) * nr', stdin: '2\r\nno\n4'}, '2\n12\n');
    await check({mode: 'each', source: 'args()[0] + it', args: ['> '], stdin: '\ncox\n'}, '> \n> cox\n');
    await check({mode: 'each', source: 'it'}, '');
    await check({source: example('events.cox')}, 'Playing Farol\nJump to 1500 ms\nPaused\nInvalid command: seek ?\n');
    await check({mode: 'test', source: example('events.cox')}, /1 test passed/);
    await check({source: example('keep.cox'), args: ['ok'], stdin: 'ok\r\nno\nok again'},
                '1: ok\n3: ok again\n');
    await check({source: example('sum.cox'), args: [' 40 ', 'oops', '2']}, '42\n');
    await check({source: example('sieve.cox'), args: ['20']}, '2 3 5 7 11 13 17 19\n');
    await check({source: example('life.cox')}, /Generation 16/);
    const files = {'lib/clock.cox': example('lib/clock.cox'), 'examples/playlist.txt': example('playlist.txt')};
    await check({source: example('playlist.cox'), files}, /Total for 4 tracks: 14:01/);
    await check({source: example('shift.cox'), files, mode: 'test'}, /3 tests passed/);
    await check({source: example('shift.cox'), files, stdin: example('sample.lrc'), args: ['-250']},
                '[ti:Soundcheck]\n[00:00.000]One\n[00:04.250][00:06.250]Two\n[00:59.750]Three\n');
    await check({
        filename: 'app/main.cox',
        source: 'use "../lib/a.cox"\nuse "../lib/./a.cox"\nfn main(){ println(a()) }',
        files: {'lib/a.cox': 'use "inner.cox"\nfn a() -> int { return b() }',
                'lib/inner.cox': 'fn b() -> int { return 42 }'}
    }, '42\n');
    const read = 'fn main() { print(read("data") or "absent") }';
    await check({source: read, files: {data: 'hi\0there'}}, 'hi\0there');
    await check({source: read}, 'absent'); // new instance, no previous files
    await check({source: 'fn main() -> int { print("end"); return 17 }'}, 'end', 17);
    await check({source: 'fn main() { print("before"); assert(false) }'}, 'before', 1, /assertion failed/);
    await check({source: 'fn main() { 9223372036854775807 + 1 }'}, '', 1, /integer overflow/);
    await check({source: 'fn main() { println(unknown) }'}, '', 1, /main\.cox:1:\d+.*unknown/);
    await check({source: 'use "missing.cox"\nfn main() {}'}, '', 1, /cannot open.*missing\.cox/);
    await check({source: 'fn main() { println(len(repeat(0, 10000000))) }'}, '', 1, /out of memory/);
    await check({...hello, mode: 'build'}, '', 1, /unknown playground mode/);
    await check({...hello, args: ['x\0x']}, '', 1, /NUL/);
    await check({...hello, args: Array(256).fill('')}, '', 1, /255 text arguments/);
    await check({...hello, stdin: 'x'.repeat(8 * 1024 * 1024)}, '', 1, /8 MiB/);
    await check({source: 'fn main() { for i in 0..200000 { print("x") } }'},
                'x'.repeat(128 * 1024), 1, /output exceeded/);
    await check(hello, 'Hello, world!\n'); // no exit code or output leaks after errors
    console.log(checks + ' WebAssembly checks passed');
}

suite().catch(err => { console.error(err); process.exitCode = 1; });
