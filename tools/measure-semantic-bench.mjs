// 语义链路的裸地板：TS 语义层以后每一轮保存都要走的几条接口，在 1 万篇带正文链接的基准库上用 Node 的 fetch 量。
// 不经过 PowerShell：JSON 重的接口里 Invoke-RestMethod 解析的时间比引擎算的还多，量不出链路本身的耗时。
//
//   node tools/measure-semantic-bench.mjs --exe build/windows-release/src/host/tickink.exe --library <目录> [--rounds 12] [--out <文件>]
//
// 自己起服务（空闲端口、--no-open），量完停掉。库要先预热过、杀毒引擎要闲，否则数字不作数（见 dev_manual 第 6 节）。
// 结果默认写到 build/semantic-bench.json，不入库。
//
// 文档集的读只有一个端点 POST /api/query，一条 Query 的参数推得出形状；下面按形状拼请求体。
//
// 量的四组：
//   projection  投影形状：取每个类型的全部字段和全部引用关系，取回、JSON.parse、和上一份逐片深比；
//   save loop   PATCH（只改正文 / 只改 state）→ 重取投影 → 切片差分 → 带编号集查一页和计数，端到端；
//   links       @links 的几种读：整条关系、只取断链、单篇追溯、批量组头、反向展开的列表；
//   reference   重扫、PATCH 自身、列表页、整条 depends 关系，作参照。
import { spawn } from 'node:child_process';
import { existsSync, mkdirSync, openSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import net from 'node:net';

const kLang = 'zh-CN';
const kSaveDocs = 6;
// 拼查询的请求体，和前端 lib/query/build.ts 同一份清单。
const scope = (collection) => ({ scope: { collection } });
const whole = (expand) => ({ scope: { all: true }, expand: [expand], groupBy: ['target'], fields: 'ids' });
const neighbourhood = (target, pageSize) => ({
    scope: { all: true },
    expand: [{ relation: '*', direction: 'both', target }],
    groupBy: ['relation', 'collection'],
    fields: 'compact',
    pageSize,
});
// 一轮保存之后界面要在一眨眼内跟上，TS 求值还要叠在这条链路上：裸链路的中位数过不了这几条就是不过关。
const kGate = { projectionMs: 150, saveLoopMs: 300, linksMs: 100 };

function parseArgs(argv) {
    const options = { rounds: 12, out: 'build/semantic-bench.json' };
    for (let i = 0; i < argv.length; i++) {
        if (argv[i] === '--exe' && i + 1 < argv.length) options.exe = resolve(argv[++i]);
        else if (argv[i] === '--library' && i + 1 < argv.length) options.library = resolve(argv[++i]);
        else if (argv[i] === '--rounds' && i + 1 < argv.length) options.rounds = Number(argv[++i]);
        else if (argv[i] === '--out' && i + 1 < argv.length) options.out = resolve(argv[++i]);
        else {
            console.error('usage: node tools/measure-semantic-bench.mjs --exe <tickink> --library <dir> [--rounds 12] [--out <file>]');
            process.exit(2);
        }
    }
    if (!options.exe || !existsSync(options.exe)) {
        console.error('--exe must point at a built tickink executable');
        process.exit(2);
    }
    if (!options.library || !existsSync(join(options.library, 'types'))) {
        console.error('--library must point at a knowledge base (a directory with types/)');
        process.exit(2);
    }
    if (!Number.isInteger(options.rounds) || options.rounds < 3) {
        console.error('--rounds must be an integer of at least 3');
        process.exit(2);
    }
    return options;
}

function freePort() {
    return new Promise((ready, reject) => {
        const probe = net.createServer();
        probe.once('error', reject);
        probe.listen(0, '127.0.0.1', () => {
            const { port } = probe.address();
            probe.close(() => ready(port));
        });
    });
}

const sleep = (ms) => new Promise((done) => setTimeout(done, ms));

async function startServer(exe, library, port, log) {
    const child = spawn(exe, ['browser', library, '--port', String(port), '--no-open'], {
        stdio: ['ignore', openSync(log, 'w'), openSync(log, 'w')],
    });
    const base = `http://127.0.0.1:${port}`;
    // 杀毒忙着扫文件时冷启动能到一两分钟，启动预算要给够免得误杀服务；数字能不能作数由参照项和预热决定。
    const deadline = Date.now() + 120_000;
    for (;;) {
        if (child.exitCode !== null) throw new Error(`the server stopped with code ${child.exitCode}; see ${log}`);
        try {
            const response = await fetch(`${base}/api/ping`);
            if (response.ok) return { child, base };
        } catch {
            // 还没监听上，接着等。
        }
        if (Date.now() > deadline) {
            child.kill();
            throw new Error(`the server did not answer /api/ping in 120 s; see ${log}`);
        }
        await sleep(100);
    }
}

async function stopServer(child) {
    await new Promise((done) => {
        child.once('exit', done);
        child.kill();
    });
}

// 一次请求的三段：到响应头、收完正文、JSON.parse。字节量按正文的 UTF-8 算。json 是解析好的正文。
async function timed(base, path, init) {
    const t0 = performance.now();
    const response = await fetch(`${base}${path}`, init);
    const t1 = performance.now();
    const text = await response.text();
    const t2 = performance.now();
    if (!response.ok) throw new Error(`${init?.method ?? 'GET'} ${path} → ${response.status}: ${text.slice(0, 200)}`);
    const json = JSON.parse(text);
    const t3 = performance.now();
    return { headers: t1 - t0, download: t2 - t1, parse: t3 - t2, total: t3 - t0, bytes: Buffer.byteLength(text), json };
}

function post(payload) {
    return { method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(payload) };
}

function patch(payload) {
    return { method: 'PATCH', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(payload) };
}

function stats(values) {
    const sorted = [...values].sort((a, b) => a - b);
    const at = (q) => sorted[Math.min(sorted.length - 1, Math.floor(q * sorted.length))];
    const round = (x) => Math.round(x * 10) / 10;
    return { min: round(sorted[0]), median: round(at(0.5)), p95: round(at(0.95)), max: round(sorted[sorted.length - 1]) };
}

// 一组测量的收集：每项几个序列，附带的字节量、个数这类非耗时的数，最后各给分布。
function collector() {
    const series = new Map();
    const facts = {};
    return {
        add(name, ms) {
            if (!series.has(name)) series.set(name, []);
            series.get(name).push(ms);
        },
        set(name, value) {
            facts[name] = value;
        },
        report() {
            const out = {};
            for (const [name, values] of series) out[name] = stats(values);
            return { ...out, ...facts };
        },
        medianOf(name) {
            return stats(series.get(name)).median;
        },
    };
}

// 投影的索引：协调层留着上一份的索引，新的一份到了建索引再逐片比。建索引和比对分开计时，两者都是链路上的成本。
function indexProjection(projection) {
    const docs = new Map();
    for (const doc of projection.docs) docs.set(doc.id, doc);
    const relations = new Map();
    for (const relation of projection.relations) relations.set(relation.relation, relation);
    return { docs, relations };
}

function sameValue(a, b) {
    if (a === b) return true;
    if (Array.isArray(a) && Array.isArray(b)) return a.length === b.length && a.every((item, i) => item === b[i]);
    return false;
}

// 切片差分：一篇文档的字段是一个片，一条关系的边是一个片。返回变了的片的键。
function diffProjection(before, after) {
    const changed = [];
    for (const doc of after.docs.values()) {
        const old = before.docs.get(doc.id);
        if (old === undefined) {
            changed.push(`doc:${doc.id}`);
            continue;
        }
        for (const key of Object.keys(doc.fields)) {
            if (!sameValue(old.fields[key], doc.fields[key])) {
                changed.push(`doc:${doc.id}`);
                break;
            }
        }
    }
    for (const [name, relation] of after.relations) {
        const old = before.relations.get(name);
        if (old === undefined || !sameValue(old.edges.flat(), relation.edges.flat())) changed.push(`relation:${name}`);
    }
    return changed;
}

// 编号集：语义层算出来要交给引擎筛的那一类文档。这里只用最简单的规则代指——没做完的任务，
// 和依赖了没做完任务的任务——量的是编号集的大小对查询的影响，不是语义本身。
function idSetsOf(index) {
    const open = [];
    const stateOf = new Map();
    for (const doc of index.docs.values()) {
        if (doc.type !== 'task') continue;
        stateOf.set(doc.id, doc.fields.state);
        if (doc.fields.state !== 'done') open.push(doc.id);
    }
    const blocked = new Set();
    const depends = index.relations.get('task.depends');
    if (depends !== undefined) {
        for (const [holder, target] of depends.edges) {
            if (stateOf.get(target) !== 'done') blocked.add(holder);
        }
    }
    return { open, blocked: [...blocked].sort() };
}

async function main() {
    const options = parseArgs(process.argv.slice(2));
    const port = await freePort();
    const log = join(tmpdir(), `tickink-semantic-bench-${process.pid}.log`);
    const { child, base } = await startServer(options.exe, options.library, port, log);
    let measured;
    try {
        measured = await measure(base, options.rounds);
    } finally {
        await stopServer(child);
    }
    const results = { date: new Date().toISOString(), node: process.version, rounds: options.rounds, ...measured };
    mkdirSync(dirname(options.out), { recursive: true });
    writeFileSync(options.out, `${JSON.stringify(results, null, 1)}\n`, 'utf8');
    print(results);
    process.exit(results.gate.passed ? 0 : 1);
}

async function measure(base, rounds) {
    // 预热：每个接口先走一遍，把连接、分配和引擎的首次扫描都过掉。
    const types = (await timed(base, `/api/types?lang=${kLang}&refresh=1`)).json;
    // 语义层会要的字段：生命周期枚举（写了 done 或 dropped 的）、引用字段、判断字段。和格式无关：旧格式的
    // 判断字段是类型 judgment，新格式是 extensions 里的标记。整份投影只有这些字段，正文和其余字段不在里面，
    // 所以只改正文的保存一片都不变。
    const semanticFields = (type) =>
        type.fields
            .filter(
                (field) =>
                    field.type === 'ref' ||
                    field.type === 'refs' ||
                    field.type === 'judgment' ||
                    field.extensions?.done !== undefined ||
                    field.extensions?.dropped !== undefined ||
                    field.extensions?.judgment === true,
            )
            .map((field) => field.name);
    const projectionRequest = {
        scope: {
            types: types.map((type) => type.name).filter((name) => semanticFields(types.find((type) => type.name === name)).length > 0),
        },
        fields: Object.fromEntries(types.map((type) => [type.name, semanticFields(type)]).filter(([, fields]) => fields.length > 0)),
        expand: types.flatMap((type) =>
            type.fields.filter((field) => field.type === 'ref' || field.type === 'refs').map((field) => ({ relation: `${type.name}.${field.name}` })),
        ),
    };
    const projectionPath = '/api/query';
    const projectionTimes = collector();
    let projection = (await timed(base, projectionPath, post(projectionRequest))).json;
    let index = indexProjection(projection);
    const library = (await timed(base, '/api/library')).json;
    const taskIds = [...index.docs.values()].filter((doc) => doc.type === 'task').map((doc) => doc.id);
    if (taskIds.length === 0) throw new Error('the library has no documents of a type with body links to measure');
    const docs = library.collections.reduce((sum, collection) => sum + (collection.docCount ?? 0), 0);

    // ── projection ─────────────────────────────────────────────────────────────────────
    for (let i = 0; i < rounds; i++) {
        const fetched = await timed(base, projectionPath, post(projectionRequest));
        projectionTimes.add('total_ms', fetched.total);
        projectionTimes.add('download_ms', fetched.download);
        projectionTimes.add('parse_ms', fetched.parse);
        const t0 = performance.now();
        const next = indexProjection(fetched.json);
        const t1 = performance.now();
        diffProjection(index, next);
        const t2 = performance.now();
        projectionTimes.add('index_ms', t1 - t0);
        projectionTimes.add('diff_ms', t2 - t1);
        // Gate A 卡的是整条链（取回 + parse + 建索引 + 逐片深比），total_ms 只是其中到 parse 为止的一段。
        projectionTimes.add('chain_ms', fetched.total + (t2 - t0));
        projectionTimes.set('bytes', fetched.bytes);
        projection = fetched.json;
        index = next;
    }
    projectionTimes.set('docs', projection.docs.length);
    projectionTimes.set('edges', projection.relations.reduce((sum, relation) => sum + relation.edges.length, 0));

    // ── save loop ──────────────────────────────────────────────────────────────────────
    const saveDocs = [];
    for (let i = 0; i < kSaveDocs; i++) {
        const doc = (await timed(base, `/api/doc?id=${encodeURIComponent(taskIds[i * 7 % taskIds.length])}`)).json;
        saveDocs.push({ id: doc.id, rev: doc.rev, body: doc.body });
    }
    const saveLoop = { body: collector(), state: collector() };
    let counter = 0;
    for (const group of ['body', 'state']) {
        let changedTotal = 0;
        for (let i = 0; i < rounds; i++) {
            const target = saveDocs[i % saveDocs.length];
            // state 取和当前不同的下一个，保证每一轮都真的改了字段。
            const states = ['todo', 'doing', 'done'];
            const nextState = states[(states.indexOf(index.docs.get(target.id)?.fields.state) + 1) % states.length];
            const payload =
                group === 'body'
                    ? { rev: target.rev, body: `${target.body}\n\n<!-- 语义链路基准 第 ${++counter} 轮 -->\n` }
                    : { rev: target.rev, fields: { state: nextState } };
            const t0 = performance.now();
            const saved = await timed(base, `/api/doc?id=${encodeURIComponent(target.id)}&lang=${kLang}`, patch(payload));
            target.rev = saved.json.rev;
            const t1 = performance.now();
            const refetched = await timed(base, projectionPath, post(projectionRequest));
            const t2 = performance.now();
            const next = indexProjection(refetched.json);
            const changed = diffProjection(index, next);
            const t3 = performance.now();
            const current = idSetsOf(next);
            const page = await timed(
                base,
                `/api/query?lang=${kLang}`,
                post({ ...scope('tasks'), ids: current.open, page: 1, pageSize: 50, sort: ['-id'] }),
            );
            const t4 = performance.now();
            const facets = await timed(base, '/api/query', post({ ...scope('tasks'), ids: current.blocked, groupBy: [] }));
            const t5 = performance.now();
            index = next;
            projection = refetched.json;
            const times = saveLoop[group];
            times.add('patch_ms', t1 - t0);
            times.add('projection_ms', t2 - t1);
            times.add('diff_ms', t3 - t2);
            times.add('page_ms', t4 - t3);
            times.add('facets_ms', t5 - t4);
            times.add('total_ms', t5 - t0);
            changedTotal += changed.length;
            times.set('page_bytes', page.bytes);
            times.set('facets_bytes', facets.bytes);
            times.set('open_ids', current.open.length);
            times.set('open_ids_bytes', Buffer.byteLength(JSON.stringify(current.open)));
            times.set('blocked_ids', current.blocked.length);
            // 只改正文不碰任何片：投影不带正文，语义层据此跳过重算。改 state 必须落到片上，否则投影没跟上保存。
            if (group === 'body' ? changed.length !== 0 : changed.length === 0) {
                throw new Error(`a ${group} save changed ${changed.length} slices`);
            }
        }
        saveLoop[group].set('changed_slices_per_round', Math.round((changedTotal / rounds) * 10) / 10);
    }

    // ── links ──────────────────────────────────────────────────────────────────────────
    const links = collector();
    const batch = taskIds.filter((_, i) => i % Math.ceil(taskIds.length / 50) === 0).slice(0, 50);
    const probe = saveDocs[0].id;
    const bytes = {};
    for (let i = 0; i < rounds; i++) {
        for (const [name, body] of [
            ['relation_ms', whole({ relation: 'task.@links' })],
            ['relation_missing_ms', whole({ relation: 'task.@links', missingOnly: true })],
            ['doc_ms', neighbourhood([probe], 50)],
            ['batch_ms', neighbourhood(batch, 0)],
            ['backlinks_ms', { scope: { all: true }, expand: [{ relation: '@links', direction: 'reverse', target: [probe] }], sort: ['id'] }],
        ]) {
            const fetched = await timed(base, '/api/query', post(body));
            links.add(name, fetched.total);
            bytes[name] = fetched.bytes;
        }
        const wholeRelation = (await timed(base, '/api/query', post(whole({ relation: 'task.@links' })))).json;
        links.set('holders', wholeRelation.groups.reduce((sum, group) => sum + group.holders.length, 0));
        links.set('missing', wholeRelation.missing.length);
    }
    links.set('bytes', bytes);

    // ── reference ──────────────────────────────────────────────────────────────────────
    const reference = collector();
    for (let i = 0; i < Math.max(3, Math.floor(rounds / 4)); i++) {
        // 刚写过文件的 2 秒内重扫要逐个比对哈希，先越过窗口；两次 refresh=1 取第二次。
        await sleep(2600);
        await timed(base, '/api/library?refresh=1');
        reference.add('rescan_ms', (await timed(base, '/api/library?refresh=1')).total);
        reference.add('list_ms', (await timed(base, `/api/query?lang=${kLang}`, post({ ...scope('tasks'), pageSize: 50 }))).total);
        reference.add('depends_relation_ms', (await timed(base, '/api/query', post(whole({ relation: 'task.depends' })))).total);
        reference.add(
            'page_without_ids_ms',
            (await timed(base, `/api/query?lang=${kLang}`, post({ ...scope('tasks'), page: 1, pageSize: 50, sort: ['-id'] }))).total,
        );
        reference.add('trace_doc_ms', (await timed(base, '/api/query', post(neighbourhood([probe], 50)))).total);
    }
    reference.set('docs', docs);

    const gate = {
        thresholds: kGate,
        projectionMs: projectionTimes.medianOf('chain_ms'),
        saveLoopBodyMs: saveLoop.body.medianOf('total_ms'),
        saveLoopStateMs: saveLoop.state.medianOf('total_ms'),
        linksRelationMs: links.medianOf('relation_ms'),
        linksBatchMs: links.medianOf('batch_ms'),
        linksDocMs: links.medianOf('doc_ms'),
        linksBacklinksMs: links.medianOf('backlinks_ms'),
    };
    gate.passed =
        gate.projectionMs <= kGate.projectionMs &&
        gate.saveLoopBodyMs <= kGate.saveLoopMs &&
        gate.saveLoopStateMs <= kGate.saveLoopMs &&
        gate.linksRelationMs <= kGate.linksMs &&
        gate.linksBatchMs <= kGate.linksMs &&
        gate.linksDocMs <= kGate.linksMs &&
        gate.linksBacklinksMs <= kGate.linksMs;

    return {
        projection: projectionTimes.report(),
        saveLoop: { body: saveLoop.body.report(), state: saveLoop.state.report() },
        links: links.report(),
        reference: reference.report(),
        gate,
    };
}

function print(results) {
    const row = (name, s) =>
        console.log(`  ${name.padEnd(24)} ${String(s.min).padStart(8)} ${String(s.median).padStart(8)} ${String(s.p95).padStart(8)} ${String(s.max).padStart(8)}`);
    const table = (title, group) => {
        console.log(`\n${title}`);
        console.log(`  ${'ms'.padEnd(24)} ${'min'.padStart(8)} ${'median'.padStart(8)} ${'p95'.padStart(8)} ${'max'.padStart(8)}`);
        const isStats = (value) => value !== null && typeof value === 'object' && 'median' in value;
        for (const [name, value] of Object.entries(group)) {
            if (isStats(value)) row(name, value);
            else console.log(`  ${name.padEnd(24)} ${typeof value === 'object' ? JSON.stringify(value) : value}`);
        }
    };
    const { gate } = results;
    console.log(`semantic bench: node ${results.node}, ${results.rounds} rounds, ${results.reference.docs} docs`);
    table('projection', results.projection);
    table('save loop (body)', results.saveLoop.body);
    table('save loop (state)', results.saveLoop.state);
    table('links', results.links);
    table('reference', results.reference);
    const t = gate.thresholds;
    console.log(
        `\ngate ${gate.passed ? 'PASSED' : 'FAILED'}: projection chain ${gate.projectionMs} ≤ ${t.projectionMs}; ` +
            `save loop body ${gate.saveLoopBodyMs} / state ${gate.saveLoopStateMs} ≤ ${t.saveLoopMs}; ` +
            `links relation ${gate.linksRelationMs} / batch ${gate.linksBatchMs} / doc ${gate.linksDocMs} / backlinks ${gate.linksBacklinksMs} ≤ ${t.linksMs}`,
    );
}

await main();
