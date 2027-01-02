// 采集夹具场景的投影：用引擎跑一遍夹具库，把类型声明、全部字段值和全部引用关系的边存成 projection.json，
// 给前端 lib/semantics 的差分测试当输入。
//
// 语义的黄金结果 golden.json 不在这里采：它是引擎里还有旧语义求值时算好冻结的（进展、覆盖、环、判断、导出表格），
// 引擎那边删掉之后再也算不出来，差分测试一直对着这份冻结的结果比。改了夹具的文档之后只重采投影。
//
//   node tools/capture-semantics-golden.mjs --exe <tickink 可执行文件> [--fixtures <目录>] [--only a,b]
//
// 夹具里的类型文件写的是新格式（semantics、judgment: true、symmetric），引擎原样认：它只校验结构，语义键透传。
// 场景拷进临时目录，服务起在临时找的空闲端口上，带上 --no-open。每次只开一个库，采完就停掉、删掉。
import { spawn } from 'node:child_process';
import { cpSync, existsSync, openSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import net from 'node:net';

const kFixtures = 'plugins/tracker/frontend/src/lib/semantics/__fixtures__';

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

// 把场景拷到临时目录。黄金结果和说明不进库：它们不是知识库的内容。
function stage(scenario, staged) {
    cpSync(scenario, staged, { recursive: true });
    for (const name of ['golden.json', 'projection.json', 'notes.json']) rmSync(join(staged, name), { force: true });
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

// 类型声明就是 TS 运行时要读的那一份（语义键都在 extensions 里），字段值和边由引擎按结构解析。
// 每个类型要全部字段、每条引用关系都要边：夹具都很小，采全了差分测试想比哪一项都有。
async function captureProjection(exe, name, staged) {
    const port = await freePort();
    const { child, base, log } = await startServer(exe, staged, port);
    let out;
    try {
        const library = await getJson(base, '/api/library?refresh=1');
        const types = await getJson(base, '/api/types?refresh=1');
        const configIssues = [...library.issues, ...types.flatMap((type) => type.issues)];
        // 夹具摆的是语义规则，结构必须是好的；警告可以是故意摆的（比如以不存在的文档命名的文件夹），照实记下来。
        const broken = configIssues.filter((issue) => issue.severity === 'error');
        if (broken.length > 0) throw new Error(`the staged library has structural issues: ${JSON.stringify(broken)}`);
        const isRef = (field) => field.type === 'ref' || field.type === 'refs';
        // 投影是一条 Query 的形状：范围是全部类型，每个类型要全部字段，每条引用关系都要边。
        const projection = await postJson(base, '/api/query?refresh=1', {
            scope: { types: types.map((type) => type.name) },
            fields: Object.fromEntries(types.map((type) => [type.name, type.fields.map((field) => field.name)])),
            expand: types.flatMap((type) => type.fields.filter(isRef).map((field) => ({ relation: `${type.name}.${field.name}` }))),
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
            stage(scenario, staged);
            const structural = await captureProjection(options.exe, name, staged);
            writeFileSync(join(scenario, 'projection.json'), `${JSON.stringify(structural, null, 1)}\n`, 'utf8');
            console.log(`${name}: ${structural.docs.length} docs, ${structural.relations.length} relations`);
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
