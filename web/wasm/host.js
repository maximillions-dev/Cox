// A small, read-only WASI Preview 1 host for the Cox CLI. Each invocation
// creates a new instance, including fresh globals, descriptors and linear memory.
// The caller owns the Worker and enforces its wall-clock limit by terminating it.
async function coxRun({source, mode = 'run', filename = 'main.cox',
                       args = [], stdin = '', files = {}}) {
    const fail = message => ({code: 1, stdout: '', stderr: 'cox: ' + message + '\n'});
    const expression = mode === 'eval' || mode === 'each';
    if (!expression && !['run', 'check', 'test', 'ir', 'exports'].includes(mode)) return fail('unknown playground mode');
    if (typeof source !== 'string') return fail('expected source text');
    if (expression && source.includes('\0')) return fail('expressions cannot contain NUL bytes');
    if (!Array.isArray(args) || args.length > 255 ||
        args.some(arg => typeof arg !== 'string' || arg.includes('\0'))) {
        return fail('expected at most 255 text arguments without NUL bytes');
    }
    const encoder = new TextEncoder();
    const decoder = new TextDecoder('utf-8', {ignoreBOM: true});
    const inputLimit = 8 * 1024 * 1024;
    const outputLimit = 128 * 1024;
    let room = inputLimit;
    const inputs = new Map(), directories = new Set(['']);
    const descriptors = new Map();

    // Normalize aliases before looking up a file. The only root is our Map.
    function canonical(name) {
        const parts = [];
        for (const part of name.split('/')) {
            if (part === '..') parts.pop();
            else if (part && part !== '.') parts.push(part);
        }
        return parts.join('/');
    }
    function encode(s) {
        if (typeof s !== 'string' || s.length > room) throw new RangeError();
        const bytes = encoder.encode(s);
        room -= bytes.length;
        if (room < 0) throw new RangeError();
        return bytes;
    }
    function addFile(name, contents) {
        if (typeof name !== 'string' || name.length > 4096 || name.includes('\0')) return false;
        const key = canonical(name);
        if (!key) return false;
        const parts = key.split('/');
        let prefix = '';
        for (let i = 0; i < parts.length - 1; ++i) {
            prefix += (i ? '/' : '') + parts[i];
            directories.add(prefix);
        }
        inputs.set(key, encode(contents));
        return true;
    }

    let argv;
    try {
        const extra = Object.entries(files);
        if (extra.length > 256) return fail('the playground supports up to 256 extra files');
        for (const [name, content] of extra)
            if (!addFile(name, content)) return fail('invalid file name');
        if (!expression && !addFile(filename, source)) return fail('invalid source file name');
        descriptors.set(0, {bytes: encode(stdin), offset: 0});
        // The CLI reserves "-" for source on stdin. Keep stdin available
        // to the program even when a virtual source file is named "-".
        const path = filename === '-' ? './-' : filename;
        const program = expression ? source : path;
        const rest = expression || mode === 'run' ? args : [];
        argv = ['cox', mode, program, ...rest].map(arg => encode(arg + '\0'));
    } catch {
        return fail('expected text inputs totaling at most 8 MiB');
    }

    const output = [null, new Uint8Array(outputLimit), new Uint8Array(outputLimit)];
    const used = [0, 0, 0];
    const stop = Symbol('exit');
    let memory, nextFD = 4, code = 0, message = '';
    const u8 = () => new Uint8Array(memory.buffer);
    const view = () => new DataView(memory.buffer);
    const put32 = (ptr, n) => view().setUint32(ptr, n, true);
    const get32 = ptr => view().getUint32(ptr, true);
    const getPath = (ptr, n) => canonical(decoder.decode(u8().subarray(ptr, ptr + n)));
    const BADF = 8, INVAL = 28, ISDIR = 31, NOENT = 44, ROFS = 69, SPIPE = 70;
    const root = 3;

    const wasi = {
        args_sizes_get(count, size) {
            put32(count, argv.length);
            put32(size, argv.reduce((n, x) => n + x.length, 0));
            return 0;
        },
        args_get(pointers, dst) {
            const mem = u8();
            for (const arg of argv) {
                put32(pointers, dst);
                mem.set(arg, dst);
                pointers += 4;
                dst += arg.length;
            }
            return 0;
        },
        fd_prestat_get(fd, dst) {
            if (fd !== root) return BADF;
            put32(dst, 0); // directory
            put32(dst + 4, 1);
            return 0;
        },
        fd_prestat_dir_name(fd, dst, size) {
            if (fd !== root) return BADF;
            if (!size) return INVAL;
            u8()[dst] = 47; // '/'
            return 0;
        },
        fd_fdstat_get(fd, dst) {
            if (fd > root && !descriptors.has(fd)) return BADF;
            u8().fill(0, dst, dst + 24);
            u8()[dst] = fd === root ? 3 : fd > root ? 4 : 0;
            // stdin and output are streams. Regular files support read/seek/tell.
            const readFile = 2 | 4 | 32;
            put32(dst + 8, fd === root ? 8192 : fd > root ? readFile : fd === 0 ? 2 : 64);
            put32(dst + 16, fd === root ? readFile : 0);
            return 0;
        },
        fd_fdstat_set_flags() { return INVAL; },
        path_readlink(fd, ptr, n) {
            if (fd !== root) return BADF;
            const key = getPath(ptr, n);
            // realpath() probes each component. Existing files are never symlinks.
            return inputs.has(key) || directories.has(key) ? INVAL : NOENT;
        },
        path_open(fd, flags, ptr, n, oflags, rights, inherited, fdflags, dst) {
            if (fd !== root) return BADF;
            if ((oflags & 13) || (rights & 64n)) return ROFS;
            const key = getPath(ptr, n);
            if (directories.has(key)) return ISDIR;
            const bytes = inputs.get(key);
            if (!bytes) return NOENT;
            descriptors.set(nextFD, {bytes, offset: 0});
            put32(dst, nextFD++);
            return 0;
        },
        fd_close(fd) { return descriptors.delete(fd) ? 0 : BADF; },
        fd_seek(fd, amount, whence, dst) {
            if (fd === 0) return SPIPE;
            const file = descriptors.get(fd);
            if (!file) return BADF;
            const base = [0, file.offset, file.bytes.length][whence];
            const next = base + Number(amount);
            if (!Number.isSafeInteger(next) || next < 0) return INVAL;
            file.offset = next;
            view().setBigUint64(dst, BigInt(next), true);
            return 0;
        },
        fd_read(fd, iov, count, dst) {
            const file = descriptors.get(fd);
            if (!file) return BADF;
            const mem = u8();
            let total = 0;
            for (let i = 0; i < count && file.offset < file.bytes.length; i++, iov += 8) {
                const n = Math.min(get32(iov + 4), file.bytes.length - file.offset);
                mem.set(file.bytes.subarray(file.offset, file.offset + n), get32(iov));
                file.offset += n;
                total += n;
            }
            put32(dst, total);
            return 0;
        },
        fd_write(fd, iov, count, dst) {
            if (fd !== 1 && fd !== 2) return BADF;
            const mem = u8();
            let total = 0;
            for (let i = 0; i < count; i++, iov += 8) {
                const ptr = get32(iov), length = get32(iov + 4);
                const n = Math.min(length, outputLimit - used[1] - used[2]);
                output[fd].set(mem.subarray(ptr, ptr + n), used[fd]);
                used[fd] += n;
                total += n;
                if (n < length) {
                    code = 1;
                    message = 'cox: output exceeded the 128 KiB playground limit\n';
                    throw stop;
                }
            }
            put32(dst, total);
            return 0;
        },
        random_get(ptr, n) {
            const bytes = u8();
            for (let i = 0; i < n; i += 65536)
                globalThis.crypto.getRandomValues(bytes.subarray(ptr + i, ptr + Math.min(i + 65536, n)));
            return 0;
        },
        proc_exit(status) { code = status; throw stop; }
    };

    const wasm = Uint8Array.from(atob('__WASM_BASE64__'), c => c.charCodeAt(0));
    const {instance} = await WebAssembly.instantiate(wasm, {wasi_snapshot_preview1: wasi});
    memory = instance.exports.memory;
    try {
        instance.exports._start();
    } catch (err) {
        if (err !== stop) {
            if (!(err instanceof WebAssembly.RuntimeError || err instanceof RangeError)) throw err;
            code = 1;
            message = 'cox: WebAssembly execution stopped (' + err.message + ')\n';
        }
    }
    const text = fd => decoder.decode(output[fd].subarray(0, used[fd]));
    return {code, stdout: text(1), stderr: text(2) + message};
}
