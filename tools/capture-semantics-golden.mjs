// 采集语义的黄金结果：用引擎跑一遍夹具库，把它算出的进展、覆盖、无来源、阻塞、还没做完、重合、依赖环、
// 判断的三态、到了没到和导出的表格存成文件，给前端 lib/semantics 的差分测试比对。
// TS 那份实现对齐之后引擎里的旧语义求值删掉，这里的语义采集也一起删，只留投影那一段。
//
// 同一趟还采每个场景的 projection.json：新格式库上的类型声明，加上全部字段值和全部引用关系的边。这是纯结构，
// 长期保留；TS 运行时就吃这一份。
//
//   node tools/capture-semantics-golden.mjs --exe <tickink 可执行文件> [--fixtures <目录>] [--only a,b]
//
// 夹具里的类型文件写的是新格式（semantics、judgment: true、symmetric）。采语义时把场景拷进临时目录并改回引擎
// 现在认的旧写法；采投影时原样拷。服务起在临时找的空闲端口上，带上 --no-open。每次只开一个库，采完就停掉、删掉。
// 导出表格里的导出时间、引擎版本和库路径三行每次都不同，去掉。
import { spawn } from 'node:child_process';
import { cpSync, existsSync, mkdirSync, openSync, readdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import net from 'node:net';

const kFixtures = 'plugins/tracker/frontend/src/lib/semantics/__fixtures__';
const kPageSize = 500;

function parseArgs(argv) {
    const options = { fixtures: kFixtures, only: [] };
    for (let i = 0; i < argv.length; i++) {
        if (argv[i] === '--exe' && i + 1 < argv.length) options.exe = resolve(argv[++i]);
        else if (argv[i] === '--fixtures' && i + 1 < argv.length) options.fixtures = resolve(argv[++i]);
        else if (argv[i] === '--only' && i + 1 < argv.length) options.only = argv[++i].split(',').filter((item) => item !== '');
        else {
            console.error('usage: node tools/capture-semantics-golden.mjs --exe <tickink> [--fixtures <dir>] [--only a,b]');
            process.exit(2);
        }
    }
    if (!options.exe || !existsSync(options.exe)) {
        console.error('--exe must point at a built tickink executable');
        process.exit(2);
    }
    return options;
}

// 类型文件从新格式改回引擎现在认的旧写法。夹具是块风格的：judgment: true 单独一行、紧跟在 type: string 后面，
// symmetric: true 和 semantics: trace/v1 各自单独一行。改完还剩新格式的键就说明夹具没按约定写，停下来。
function toOldFormat(text, file) {
    const out = [];
    for (const line of text.split('\n')) {
        if (line === 'semantics: trace/v1') continue;
        const judgment = /^(\s+)judgment: true$/.exec(line);
        if (judgment) {
            const type = `${judgment[1]}type: string`;
            if (out[out.length - 1] !== type) throw new Error(`${file}: 'judgment: true' must follow 'type: string' on its own line`);
            out[out.length - 1] = `${judgment[1]}type: judgment`;
            continue;
        }
        const symmetric = /^(\s+)symmetric: true$/.exec(line);
        if (symmetric) {
            out.push(`${symmetric[1]}trace: related`);
            continue;
        }
        out.push(line);
    }
    const rewritten = out.join('\n');
    if (/^\s*(semantics|symmetric|judgment):/m.test(rewritten)) {
        throw new Error(`${file}: a type file is not written in the expected new format`);
    }
    return rewritten;
}

// 把场景拷到临时目录。采语义时类型文件顺手改成旧写法；采投影时原样拷。黄金结果和说明不进库：它们不是知识库的内容。
function stage(scenario, staged, toOld) {
    cpSync(scenario, staged, { recursive: true });
    for (const name of ['golden.json', 'projection.json', 'notes.json']) rmSync(join(staged, name), { force: true });
    if (!toOld) return;
    const types = join(staged, 'types');
    for (const name of readdirSync(types)) {
        if (!name.endsWith('.yaml')) continue;
        const file = join(types, name);
        writeFileSync(file, toOldFormat(readFileSync(file, 'utf8'), name), 'utf8');
    }
}

function freePort() {
    return new Promise((resolvePort, reject) => {
        const probe = net.createServer();
        probe.once('error', reject);
        probe.listen(0, '127.0.0.1', () => {
            const { port } = probe.address();
            probe.close(() => resolvePort(port));
        });
    });
}

const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

async function startServer(exe, staged, port) {
    const log = join(staged, '..', 'server.log');
    const child = spawn(exe, ['browser', staged, '--port', String(port), '--no-open'], {
        stdio: ['ignore', openSync(log, 'w'), openSync(log, 'w')],
    });
    const base = `http://127.0.0.1:${port}`;
    const deadline = Date.now() + 30_000;
    for (;;) {
        if (child.exitCode !== null) throw new Error(`the server stopped with code ${child.exitCode}; see ${log}`);
        try {
            const response = await fetch(`${base}/api/ping`);
            if (response.ok) return { child, base, log };
        } catch {
            // 还没监听上，接着等。
        }
        if (Date.now() > deadline) {
            child.kill();
            throw new Error(`the server did not answer /api/ping in 30 s; see ${log}`);
        }
        await sleep(100);
    }
}

function stopServer(child) {
    return new Promise((done) => {
        child.once('exit', () => done());
        child.kill();
    });
}

async function getJson(base, path) {
    const response = await fetch(`${base}${path}`);
    const text = await response.text();
    if (!response.ok) throw new Error(`GET ${path} → ${response.status}: ${text}`);
    return JSON.parse(text);
}

async function postJson(base, path, body) {
    const response = await fetch(`${base}${path}`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(body),
    });
    const text = await response.text();
    if (!response.ok) throw new Error(`POST ${path} → ${response.status}: ${text}`);
    return JSON.parse(text);
}

// 按编号取一批：参数名是 id，可以重复，一次最多 kPageSize 个。
function idsPath(path, ids) {
    const params = new URLSearchParams();
    for (const id of ids) params.append('id', id);
    return `${path}?${params}`;
}

async function allDocs(base, collection) {
    const docs = [];
    for (let page = 1; ; ++page) {
        const result = await getJson(base, `/api/collection/docs?name=${encodeURIComponent(collection)}&pageSize=${kPageSize}&page=${page}&refresh=1`);
        docs.push(...result.items);
        if (docs.length >= result.total || result.items.length === 0) return docs;
    }
}

// 一篇的摘要里去掉内容哈希：它只用来发现改动，和语义无关。
function summaryOf(doc) {
    const { rev, ...rest } = doc;
    return rest;
}

async function capture(exe, name, scenario, staged) {
    const port = await freePort();
    const { child, base, log } = await startServer(exe, staged, port);
    const golden = { scenario: name };
    try {
        const library = await getJson(base, '/api/library?refresh=1');
        const types = await getJson(base, '/api/types?refresh=1');
        const configIssues = [...library.issues, ...types.flatMap((type) => type.issues)];
        // 夹具摆的是语义规则，结构必须是好的；警告可以是故意摆的（比如以不存在的文档命名的文件夹），照实记下来。
        const broken = configIssues.filter((issue) => issue.severity === 'error');
        if (broken.length > 0) throw new Error(`the staged library has structural issues: ${JSON.stringify(broken)}`);

        golden.collections = library.collections.map((collection) => collection.name);
        golden.libraryIssues = configIssues;
        golden.types = types;
        golden.docs = {};
        for (const collection of golden.collections) {
            for (const doc of await allDocs(base, collection)) golden.docs[doc.id] = summaryOf(doc);
        }
        const ids = Object.keys(golden.docs);

        golden.relations = {};
        golden.export = {};
        for (const type of types) {
            const lifecycle = type.fields.find((field) => field.role === 'lifecycle')?.name;
            const relations = type.fields
                .filter((field) => field.type === 'ref' || field.type === 'refs')
                .map((field) => field.name)
                .concat(['@children']);
            for (const field of relations) {
                const key = `${type.name}.${field}`;
                const by = lifecycle === undefined ? '' : `&by=${encodeURIComponent(lifecycle)}`;
                golden.relations[key] = await getJson(base, `/api/trace?relation=${encodeURIComponent(key)}${by}&cycles=1&refresh=1`);
                if (field !== '@children') golden.export[key] = {};
            }
        }

        golden.trace = {};
        for (const id of ids) golden.trace[id] = await getJson(base, `/api/doc/trace?id=${encodeURIComponent(id)}&pageSize=${kPageSize}&refresh=1`);
        // 按编号取行：组里没有的文档也取，行上的生命周期、作废、求值和到了没到是另一份入口。
        golden.rows = [];
        for (let at = 0; at < ids.length; at += kPageSize) {
            golden.rows.push(await getJson(base, idsPath('/api/trace/rows', ids.slice(at, at + kPageSize))));
        }
    } finally {
        await stopServer(child);
    }

    // 导出由命令行直接跑在同一个库上，表头里随时间、版本和路径变的几行不要。
    for (const key of Object.keys(golden.export)) {
        for (const format of ['markdown', 'csv']) {
            const text = await runExport(exe, staged, key, format, log);
            golden.export[key][format] =
                format === 'markdown' ? text.split(/\r?\n/).filter((line) => !/^- (Library|Exported|Engine): /.test(line)).join('\n') : text;
        }
    }
    rmSync(log, { force: true });
    return golden;
}

// 表格从标准输出按字节收：CSV 的 BOM 和 CRLF 都是格式的一部分，要原样留着。
function runExport(exe, staged, relation, format, log) {
    return new Promise((done, reject) => {
        const child = spawn(exe, ['export', staged, '--relation', relation, '--format', format], {
            stdio: ['ignore', 'pipe', openSync(log, 'a')],
        });
        const chunks = [];
        child.stdout.on('data', (chunk) => chunks.push(chunk));
        child.once('error', reject);
        child.once('exit', (code) => {
            if (code !== 0) reject(new Error(`export ${relation} ${format} exited with ${code}; see ${log}`));
            else done(Buffer.concat(chunks).toString('utf8'));
        });
    });
}

// 投影从新格式的库上采：类型声明就是 TS 运行时要读的那一份（语义键都在 extensions 里），字段值和边和格式无关。
// 每个类型要全部字段、每条引用关系都要边：夹具都很小，采全了差分测试想比哪一项都有。
async function captureProjection(exe, name, staged) {
    const port = await freePort();
    const { child, base, log } = await startServer(exe, staged, port);
    let out;
    try {
        const types = await getJson(base, '/api/types?refresh=1');
        const isRef = (field) => field.type === 'ref' || field.type === 'refs';
        const projection = await postJson(base, '/api/projection?refresh=1', {
            types: Object.fromEntries(types.map((type) => [type.name, type.fields.map((field) => field.name)])),
            relations: types.flatMap((type) => type.fields.filter(isRef).map((field) => `${type.name}.${field.name}`)),
        });
        out = { scenario: name, types, docs: projection.docs, relations: projection.relations };
    } finally {
        await stopServer(child);
        rmSync(log, { force: true });
    }
    return out;
}

async function main() {
    const options = parseArgs(process.argv.slice(2));
    const scenarios = readdirSync(options.fixtures, { withFileTypes: true })
        .filter((entry) => entry.isDirectory() && existsSync(join(options.fixtures, entry.name, 'types')))
        .map((entry) => entry.name)
        .filter((name) => options.only.length === 0 || options.only.includes(name))
        .sort();
    if (scenarios.length === 0) throw new Error(`no scenarios under ${options.fixtures}`);

    let failed = 0;
    for (const name of scenarios) {
        const scenario = join(options.fixtures, name);
        const staged = join(tmpdir(), `tickink-golden-${name}-${process.pid}`);
        rmSync(staged, { recursive: true, force: true });
        try {
            stage(scenario, staged, true);
            const golden = await capture(options.exe, name, scenario, staged);
            writeFileSync(join(scenario, 'golden.json'), `${JSON.stringify(golden, null, 1)}\n`, 'utf8');
            const size = (JSON.stringify(golden).length / 1024).toFixed(0);
            console.log(`${name}: ${Object.keys(golden.docs).length} docs, ${Object.keys(golden.relations).length} relations, ${size} KB`);

            rmSync(staged, { recursive: true, force: true });
            stage(scenario, staged, false);
            const structural = await captureProjection(options.exe, name, staged);
            writeFileSync(join(scenario, 'projection.json'), `${JSON.stringify(structural, null, 1)}\n`, 'utf8');
        } catch (error) {
            ++failed;
            console.error(`${name}: ${error.message}`);
        } finally {
            rmSync(staged, { recursive: true, force: true });
        }
    }
    process.exit(failed === 0 ? 0 : 1);
}

await main();
