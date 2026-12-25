// The page half of test/qsearch_core.py: the search words of every list (qsParse, qsCompile, qsWords), read out of
// web/index.php from between its two "qsearch core" lines and run here on made-up rows - so the core needs nothing
// else of the page. Prints one JSON line: {bad: [...], checked: n, parity: {query: [ids]}}.
const fs = require('fs');
const page = fs.readFileSync(process.argv[2], 'utf8');
const out = {bad: [], checked: 0, parity: {}};
const ok = (cond, what) => { out.checked++; if (!cond) out.bad.push(what); return cond; };
const a = page.indexOf('// ---- qsearch core (begin) ----'), b = page.indexOf('// ---- qsearch core (end) ----');
if (a < 0 || b < 0) { console.log(JSON.stringify({bad: ['no qsearch core in the page'], checked: 1})); process.exit(0); }
const Q = new Function(page.slice(a, b) + '\nreturn {qsParse: qsParse, qsCompile: qsCompile, qsWords: qsWords};')();

const ROWS = [
  {id: 1, name: 'Kitchen sensor', room: 'Kitchen', kind: 'temperature', ip: '10.1.2.3', tags: ['a', 'b']},
  {id: 2, name: 'Hall door', room: 'Hall', kind: 'door', ip: '10.1.9.9', tags: []},
  {id: 3, name: 'Garage door', room: 'Garage', kind: 'door', ip: '10.2.0.5', tags: ['b']},
  {id: 4, name: 'Living room lamp', room: 'Living room', kind: 'light', ip: '192.168.7.20', tags: ['c']},
  {id: 5, name: 'Bedroom motion', room: 'Bedroom', kind: 'motion', ip: '', tags: null},
  {id: 6, name: 'Hall motion', room: 'Hall', kind: 'motion', ip: '10.1.200.1', tags: ['a']}];
const SPEC = {
  fields: [
    {k: 'name', label: 'Name', get: r => r.name},
    {k: 'room', label: 'Room', get: r => r.room},
    {k: 'kind', label: 'Kind', also: ['type'], get: r => r.kind},
    {k: 'ip', label: 'Address', get: r => r.ip},
    {k: 'tag', label: 'Tag', get: r => r.tags}],
  rows: () => ROWS};
const ids = (q, spec) => {
  let m;
  try { m = Q.qsCompile(q, spec || SPEC); } catch (e) { return 'threw: ' + e.message; }
  return (m ? ROWS.filter(m) : ROWS).map(r => r.id).join(',');
};
const want = (q, exp, what) => {
  const got = ids(q);
  ok(got === exp, (what || q) + ': ' + JSON.stringify(q) + ' gave ' + got + ', not ' + exp);
};
// a word alone, anywhere, as every list had it; case does not matter; several words all of them
want('door', '2,3');
want('DOOR', '2,3', 'case');
want('hall door', '2', 'AND');
want('hall  door ', '2', 'spaces');
want('', '1,2,3,4,5,6', 'nothing typed');
ok(Q.qsCompile('', SPEC) === null && Q.qsCompile('   ', SPEC) === null, 'nothing typed is null');
// OR, |, and/AND, &&
want('garage OR kitchen', '1,3');
want('garage | kitchen', '1,3', 'pipe');
want('garage|kitchen', '1,3', 'pipe, no spaces');
want('hall AND door', '2', 'AND said');
want('hall && door', '2', '&& said');
want('door OR lamp hall', '2,3', 'OR binds looser than AND: door OR (lamp AND hall)');
// brackets
want('(garage OR kitchen) sensor', '1');
want('(hall OR garage) (door OR motion)', '2,3,6');
want('((hall))', '2,6', 'brackets in brackets');
// not
want('-door', '1,4,5,6');
want('NOT door', '1,4,5,6');
want('motion -bedroom', '6');
want('-(hall OR garage)', '1,4,5', 'a group not');
want('-(hall door)', '1,3,4,5,6', 'not (hall and door)');
want('NOT (hall OR garage)', '1,4,5');
want('- -door', '1,4,5,6', 'a minus alone is nothing');
want('--door', '2,3', 'not not');
// field:value, field:a,b, an alias, a field with a list of values
want('room:hall', '2,6');
want('room:hall kind:motion', '6');
want('kind:door,light', '2,3,4', 'any of them');
want('type:light', '4', 'another name of a field');
want('-room:hall', '1,3,4,5');
want('-kind:door,motion', '1,4');
want('tag:b', '1,3', 'a field of many values');
want('ROOM:HALL', '2,6', 'a field in capitals');
want('room:', '1,2,3,4,5,6', 'a field still being typed');
want('room:"living room"', '4', 'a quoted value');
want('room:"living room",garage', '3,4', 'a quoted value in a list');
// a field the list has not is a word: an address or a MAC with colons in it is found as itself
want('nosuch:door', '', 'unknown field, as a word');
const MACS = {fields: [{k: 'mac', label: 'MAC', get: r => r.mac}], rows: () => []};
const macRows = [{mac: 'de:ad:be:ef:00:01'}, {mac: '00:11:22:33:44:55'}];
ok(macRows.filter(Q.qsCompile('de:ad', MACS)).length === 1, 'a MAC with its colons is a word');
ok(macRows.filter(Q.qsCompile('mac:00:11*', MACS)).length === 1, 'mac:00:11* as a pattern');
// wildcards: * anything; in a field the whole value
want('kit*', '1', 'a word with * at the end');
want('room:h*', '2,6', 'a field starting');
want('room:*room', '4,5', 'a field ending');
want('room:*', '1,2,3,4,5,6', 'anything');
want('ip:*', '1,2,3,4,6', 'anything at all, not nothing');
want('-ip:*', '5', 'no address');
want('ip:10.1.*', '1,2,6', 'an address pattern');
want('ip:10.1.0.0/16', '1,2,6', 'a subnet');
want('ip:10.0.0.0/8 -ip:10.1.9.9', '1,3,6', 'a subnet without one');
want('10.1.0.0/16', '1,2,6', 'a subnet as a word');
want('ip:192.168.7.20', '4', 'an address exactly');
want('h*l door', '2', 'a pattern and a word');
// quotes
want('"hall door"', '2', 'a quoted phrase');
want('"room lamp"', '4', 'a phrase');
want('"door hall"', '', 'a phrase is in that order');
want('"OR"', '1,2,3', 'OR quoted is a word (in sensor, door)');
want('"hall', '2,6', 'an unclosed quote');
// what cannot be read is never an error, and never empties the list for nothing
['(', ')', '(((', ')))', 'OR', 'OR OR', '| |', 'AND', 'NOT', '-', '-(', '()', '(door', 'door)', 'door OR', 'OR door',
 '"', '""', 'room:"', ':', '::', 'a:b:c', '*', '**', 'ip:300.1.2.3/40', '\\', '[', '.*', '$^', '+', '?', '{2}', 'room:,,',
 '-"', 'NOT NOT', '((a) OR', 'x) OR (y'].forEach(q => {
  const got = ids(q);
  ok(!/^threw/.test(got), 'broken: ' + JSON.stringify(q) + ' ' + got);
});
want('(door', '2,3', 'a bracket not closed');
want('door)', '2,3', 'a bracket too many');
want('door OR', '2,3', 'an OR at the end');
want('OR door', '2,3', 'an OR at the start');
want('NOT', '1,2,3,4,5,6', 'NOT alone');
want('-(', '1,2,3,4,5,6', 'minus bracket alone');
want('.*', '', 'regular expression characters are letters');
want('[', '', 'a bracket of a regular expression too');
// the words to mark: those looked for, not those after a minus
ok(JSON.stringify(Q.qsWords('hall -door room:x,y NOT (lamp) kit*')) === JSON.stringify(['hall', 'x', 'y']),
   'qsWords: ' + JSON.stringify(Q.qsWords('hall -door room:x,y NOT (lamp) kit*')));
// the tree itself
const t = Q.qsParse('a OR -(b c) room:x');
ok(t && t.t === 'or' && t.c[1].t === 'and' && t.c[1].c[0].t === 'not' && t.c[1].c[1].f === 'room', 'the tree: ' + JSON.stringify(t));
// a list's own words: what a bare word looks in (text), how it is folded (norm), and a hook (word)
const FOLD = {fields: [{k: 'name', label: 'Name', get: r => r.name}], rows: () => [],
  norm: s => String(s).normalize('NFD').replace(/[\u0300-\u036f]/g, '').toLowerCase(),
  text: r => r.name, word: (r, w) => /^\d{3,}$/.test(w) && r.num.indexOf(w) >= 0};
const people = [{name: 'Jiří Novák', num: '601000401'}, {name: 'Jana Nová', num: '777123'}];
ok(people.filter(Q.qsCompile('novak', FOLD)).length === 1, 'folded: novak finds Novák');
ok(people.filter(Q.qsCompile('NOVÁ', FOLD)).length === 2, 'folded both ways');
ok(people.filter(Q.qsCompile('000401', FOLD)).length === 1, 'the hook: a number');
ok(people.filter(Q.qsCompile('-name:jiri', FOLD)).length === 1, 'a folded field, not');
// a get that throws hides nothing (a row is not lost to a bug in a column)
const SHAKY = {fields: [{k: 'x', label: 'X', get: () => { throw new Error('no'); }}], rows: () => []};
ok([{}].filter(Q.qsCompile('x:1', SHAKY)).length === 1, 'a column that throws');
// phrase: a list that always took plain words as one piece of text keeps that, and still reads the rest
const PH = Object.assign({}, SPEC, {phrase: true});
const ph = (q) => { const m = Q.qsCompile(q, PH); return (m ? ROWS.filter(m) : ROWS).map((r) => r.id).join(','); };
ok(ph('hall door') === '2' && ph('door hall') === '' && ph('room lamp') === '4', 'phrase: plain words as typed: ' + [ph('hall door'), ph('door hall')]);
ok(ph('door OR lamp') === '2,3,4' && ph('door -hall') === '3' && ph('room:hall motion') === '6' && ph('(door)') === '2,3',
   'phrase: the words of the syntax still read: ' + [ph('door OR lamp'), ph('door -hall'), ph('room:hall motion')]);
out.phrase = {};
['hall door', 'door hall', 'door OR lamp', 'door -hall', 'room:hall motion'].forEach((q) => { out.phrase[q] = ph(q); });
// the same queries for the daemon's half (qs_sql): which rows they find, to be the same there
['door', 'hall door', 'garage OR kitchen', '(hall OR garage) (door OR motion)', '-door', '-(hall OR garage)',
 'room:hall', 'kind:door,light', '-kind:door,motion', 'room:h*', 'room:*room', 'ip:10.1.*', '-ip:*', '"hall door"',
 'nosuch:door', 'kit*', 'door OR', '(door', 'NOT door', 'room:"living room",garage', 'hall -room:hall', 'a_b', '100%']
  .forEach(q => { out.parity[q] = ids(q); });
// and quick: a thousand rows a few hundred times, as a list redrawn while typing
const many = [];
for (let i = 0; i < 2000; i++) many.push({id: i, name: 'Thing ' + i, room: ['Kitchen', 'Hall', 'Garage'][i % 3], kind: 'door', ip: '10.0.' + (i % 250) + '.1', tags: []});
const t0 = Date.now();
for (let k = 0; k < 200; k++) { const m = Q.qsCompile('hall thing', SPEC); many.filter(m); }
const plain = Date.now() - t0;
const t1 = Date.now();
for (let k = 0; k < 200; k++) { const m = Q.qsCompile('(room:hall OR kind:x*) -ip:10.0.1.*', SPEC); many.filter(m); }
const fancy = Date.now() - t1;
ok(plain < 2500 && fancy < 4000, 'too slow: ' + plain + ' ms plain, ' + fancy + ' ms with fields (400 000 rows each)');
out.said = ['400 000 rows: ' + plain + ' ms plain words, ' + fancy + ' ms with fields'];
console.log(JSON.stringify(out));
