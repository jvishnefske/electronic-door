'use strict';
// backend.js against a scripted stand-in for the pg driver: plugin loading, scheduled jobs, the user
// search and log filters (which must only ever produce parameterised SQL) and logging.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');

const {loadWithStubs} = require('./support/stubs.js');

// ---- the database ----

const queries = [];
// [fragment of the SQL, rows or function(params) returning rows or throwing]
let routes = [];

function route(sql, params){
	const found = routes.find(([fragment]) => sql.includes(fragment));
	if(!found){
		return [];
	}
	return typeof found[1] === 'function' ? found[1](params) : found[1];
}

const pg = {
	connect(parameters, callback){
		pg.parameters = parameters;
		callback(null, {
			query(sql, params, done){
				queries.push({sql, params});
				let rows;
				try{
					rows = route(sql, params);
				}catch(error){
					if(error.fatal){
						throw error;
					}
					done(error);
					return;
				}
				done(null, {rows});
			},
		}, () => {});
	},
};

class FakeCronJob{
	constructor(pattern, action, onComplete, start){
		if(pattern === 'not a cron'){
			throw 'Invalid cron pattern';  // the cron package throws strings
		}
		this.pattern = pattern;
		this.action = action;
		this.started = start;
		this.stopped = false;
		FakeCronJob.jobs.push(this);
	}

	stop(){
		this.stopped = true;
	}
}
FakeCronJob.jobs = [];

const JOBS = {
	1: {jobID: 1, description: 'nightly sync', cron: '0 3 * * *', action: 'Foo', pluginID: 1, clientID: null, enabled: true},
	2: {jobID: 2, description: 'door test', cron: '*/5 * * * *', action: 'Bar', pluginID: 1, clientID: 9, enabled: false},
	3: {jobID: 3, description: 'orphan', cron: '* * * * *', action: 'Foo', pluginID: null, clientID: null},
	4: {jobID: 4, description: 'no cron', cron: '', action: 'Foo', pluginID: 1, clientID: null},
	5: {jobID: 5, description: 'bad cron', cron: 'not a cron', action: 'Foo', pluginID: 1, clientID: null},
	6: {jobID: 6, description: 'unknown action', cron: '* * * * *', action: 'Baz', pluginID: 1, clientID: null},
	7: {jobID: 7, description: 'unknown client action', cron: '* * * * *', action: 'Qux', pluginID: 1, clientID: 9},
	8: {jobID: 8, description: 'update fails', cron: '* * * * *', action: 'Foo', pluginID: 1, clientID: null},
};

function databaseRoutes(){
	return [
		['SELECT * FROM plugins', [{name: 'Wild Apricot Sync', pluginID: 2, enabled: true}]],
		['SELECT "pluginID" FROM plugins WHERE name = $1', (params) => [{pluginID: params[0] === 'Dummy plugin' ? 1 : 3}]],
		['WHERE plugins.name = $1', (params) => (params[0] === 'Dummy plugin'
			? [{name: 'Plugin option', value: 'from the database'}, {name: 'Retired option', value: 'x'}]
			: [{name: 'API key', value: 'saved-key'}])],
		['FROM clients', [
			{clientID: 9, clientName: 'Front door', pluginName: 'Dummy plugin', optionName: 'Client option',
				optionType: 'text', optionValue: 'c'},
			{clientID: 9, clientName: 'Front door', pluginName: 'Door Unlocker', optionName: null},
			{clientID: 10, clientName: 'Shop', pluginName: 'Missing plugin', optionName: null},
		]],
		['SELECT * FROM "scheduledJobs" ORDER BY description', [JOBS[1], JOBS[2]]],
		['SELECT * FROM "jobParameters" WHERE "jobID" = $1', (params) => [
			{parameterName: 'Foo option', parameterValue: 'job ' + params[0]}]],
		['SELECT * FROM "jobParameters"', [{jobID: 1, parameterName: 'Foo option', parameterValue: 'x'}]],
		['SELECT * FROM "scheduledJobs" WHERE "jobID" = $1', (params) => [JOBS[params[0]]]],
		['UPDATE "scheduledJobs" SET "enabled"', (params) => {
			if(params[1] === 8 && params[0] === true){
				throw Object.assign(new Error('connection lost'), {fatal: true});
			}
			return [];
		}],
		['WHERE "userID" = $1', [{userID: 7, firstName: 'Alice', lastName: 'Smith'}]],
		['WHERE "nfcID" = $1', []],
	];
}

// ---- loading backend.js in a folder of its own ----

const workDir = fs.mkdtempSync(path.join(os.tmpdir(), 'mcp-backend-'));
fs.mkdirSync(path.join(workDir, 'credentials'));
fs.writeFileSync(path.join(workDir, 'credentials', 'DB_CREDENTIALS'), 'mcp_user\tdb-secret\n');
for(const plugin of ['mcp-plugin-dummy', 'mcp-plugin-wild-apricot-sync', 'mcp-plugin-door-unlocker']){
	fs.mkdirSync(path.join(workDir, 'plugins', plugin), {recursive: true});
}
fs.writeFileSync(path.join(workDir, 'plugins', 'README'), 'not a plugin');

routes = databaseRoutes();
const consoleLog = console.log;
console.log = () => {};
const startDir = process.cwd();
process.chdir(workDir);
let backend;
try{
	backend = loadWithStubs('backend.js', {
		'pg': pg,
		'bcrypt': {},
		'cron': {CronJob: FakeCronJob},
		'../mcp-plugin-super-serial': {SERIAL_COMMANDS: {}, send(){}},
	});
}finally{
	process.chdir(startDir);
	console.log = consoleLog;
}

test.after(() => fs.rmSync(workDir, {recursive: true, force: true}));

function sqlRun(fragment){
	return queries.filter((q) => q.sql.includes(fragment));
}

function quietly(t){
	t.mock.method(console, 'log', () => {});
}

test('connects with the credentials file', () => {
	assert.deepEqual(pg.parameters, {user: 'mcp_user', password: 'db-secret', host: 'localhost',
		database: 'master_control_program'});
});

test('loads every plugin folder, installing the new ones', () => {
	const names = backend.getPlugins().map((p) => p.name).sort();
	assert.deepEqual(names, ['Door Unlocker', 'Dummy plugin', 'Wild Apricot Sync']);
	const wildApricot = backend.getPluginByName('Wild Apricot Sync');
	assert.equal(wildApricot.pluginID, 2);  // the installed record was merged in
	assert.equal(wildApricot.options.find((o) => o.name === 'API key').value, 'saved-key');
	// New plugins are installed with their (client) options; Wild Apricot was already installed.
	const installs = sqlRun('INSERT INTO plugins (name)').map((q) => q.params[0]).sort();
	assert.deepEqual(installs, ['Door Unlocker', 'Dummy plugin']);
	// (name, type, ordinal, pluginID) per option
	const clientOptions = sqlRun('INSERT INTO "clientPluginOptions"').flatMap((q) => q.params.filter((p, i) => i % 4 === 0));
	assert.deepEqual(clientOptions.sort(), ['Authorization tag', 'Client option', 'Unlock duration']);
	assert.equal(sqlRun('INSERT INTO "pluginOptions"').length, 1);  // only the dummy plugin has options
	const dummy = backend.getPluginByName('Dummy plugin');
	assert.equal(dummy.pluginID, 1);
	assert.equal(dummy.options[0].value, 'from the database');
	assert.equal(backend.getPluginByID(1), dummy);
	assert.equal(backend.getPluginByName('Nope'), null);
	assert.equal(backend.getPluginByID(99), null);
});

test('enables installed plugins and starts enabled jobs once all are loaded', () => {
	const nightly = FakeCronJob.jobs[0];
	assert.equal(nightly.pattern, '0 3 * * *');
	assert.equal(nightly.started, true);
	assert.deepEqual(sqlRun('UPDATE "scheduledJobs" SET "enabled"')[0].params, [true, 1]);
	// The job runs the plugin action with its saved parameters.
	const logs = [];
	const originalLog = backend.log;
	backend.log = (message) => logs.push(message);
	try{
		nightly.action();
	}finally{
		backend.log = originalLog;
	}
	assert.ok(logs.includes('    Foo parameter  : job 1'));
	// Clients were loaded with their plugins' actions; an unknown plugin is reported.
	const front = backend.getClientByID(9);
	assert.equal(front.name, 'Front door');
	assert.equal(front.plugins['Dummy plugin'].pluginID, 1);
	assert.equal(front.plugins['Dummy plugin'].actions[0].name, 'Bar');
});

test('client jobs run the client plugin action', (t) => {
	quietly(t);
	let failure;
	backend.setJobEnabled(2, true, () => {}, (error) => { failure = error; });
	assert.equal(failure, undefined);
	const job = FakeCronJob.jobs.at(-1);
	assert.equal(job.pattern, '*/5 * * * *');
	const logs = [];
	const originalLog = backend.log;
	backend.log = (message) => logs.push(message);
	try{
		job.action();
	}finally{
		backend.log = originalLog;
	}
	assert.ok(logs.includes('     Client option : c'));
	backend.setJobEnabled(2, false, () => {}, () => {});
	assert.ok(job.stopped);
	backend.setJobEnabled(2, false, () => {}, () => {});  // already off: nothing to stop
});

test('jobs that cannot be scheduled are reported', (t) => {
	quietly(t);
	const failures = {};
	for(const jobID of [3, 4, 5, 6, 7]){
		backend.setJobEnabled(jobID, true, () => {}, (error) => { failures[jobID] = error; });
	}
	assert.deepEqual(failures[3], {error: 'Failed to schedule job', detail: 'Could not determine action'});
	assert.deepEqual(failures[6], failures[3]);
	assert.deepEqual(failures[7], failures[3]);
	assert.deepEqual(failures[4], {error: 'Failed to schedule job (probably bad cron)', detail: 'Cron pattern cannot be empty'});
	assert.deepEqual(failures[5], {error: 'Failed to schedule job (probably bad cron)', detail: 'Invalid cron pattern'});
	// A job whose database update fails is not left running.
	const before = FakeCronJob.jobs.length;
	backend.setJobEnabled(8, true, () => {});
	assert.equal(FakeCronJob.jobs.length, before + 1);
	assert.ok(FakeCronJob.jobs.at(-1).stopped);
});

test('user search terms become query parameters', () => {
	queries.length = 0;
	backend.getUsers('Alice', undefined, undefined, undefined, () => {}, () => {});
	let {sql, params} = queries.at(-1);
	assert.deepEqual(params, ['%alice%']);
	assert.match(sql, /LOWER\("firstName"\) LIKE \$1/);
	assert.match(sql, /LOWER\("nfcID"\) LIKE \$1/);
	backend.getUsers(['group:Admins', 'tag:"front door"', 'shoe:9'], true, false, 1500000000, () => {}, () => {});
	({sql, params} = queries.at(-1));
	assert.deepEqual(params, [1500000000, 'admins', 'front door']);
	assert.match(sql, /"joinDate" >= \$1/);
	assert.match(sql, /WHERE LOWER\(groups.name\)=\$2/);
	assert.match(sql, /WHERE LOWER\("authorizationTags"."name"\)=\$3/);
	assert.match(sql, /groups.name = 'administrators'/);
	assert.match(sql, /"nfcID" IS NULL/);
	assert.doesNotMatch(sql, /shoe|front door|admins/);  // no search text in the SQL itself
	backend.getUsers(undefined, undefined, true, undefined, () => {}, () => {});
	assert.match(queries.at(-1).sql, /"nfcID" IS NOT NULL/);
});

test('log filters only name known columns and operators', () => {
	queries.length = 0;
	backend.getFilteredLog('3', '20', 'firstName eq Dom and logType eq UNLOCK and message ge "a b"  and code xx 1 and password eq x',
		() => {}, () => {});
	const {sql, params} = queries.at(-1);
	assert.match(sql, /WHERE LOWER\(users."firstName"\) = LOWER\(\$1\) AND logs."logType" = \$2 AND LOWER\(logs."message"\) >= LOWER\(\$3\) /);
	assert.match(sql, /LIMIT \$4 OFFSET \$5$/);
	assert.deepEqual(params, ['Dom', 'unlock', '"a b"', 20, 40]);
	assert.doesNotMatch(sql, /password|Dom/);
	backend.getFilteredLog('x', 'y', '', () => {}, () => {});
	assert.doesNotMatch(queries.at(-1).sql, /WHERE/);
	assert.deepEqual(queries.at(-1).params, [50, 0]);
	backend.getFilteredLog(-2, 10, 'email le bob@example.org', () => {}, () => {});
	assert.deepEqual(queries.at(-1).params, ['bob@example.org', 10, 0]);
});

test('log writes the entry and broadcasts it with the user it names', (t) => {
	quietly(t);
	const broadcasts = [];
	const broadcaster = require('../broadcast.js');
	const listener = {name: 'test', receiveMessage: (source, message, data) => broadcasts.push([message, data])};
	broadcaster.subscribe(listener);
	t.after(() => broadcaster.unsubscribe(listener));
	queries.length = 0;
	backend.log('Front door', 7, '04aabb', 'unlock');
	backend.log('Unknown card', null, '04ccdd', 'deny');
	backend.log('Server started');
	backend.log('quiet', null, null, 'debug', true);
	const inserts = sqlRun('INSERT INTO logs');
	assert.deepEqual(inserts.map((q) => q.params), [
		['Front door', 'unlock', 7, '04aabb'],
		['Unknown card', 'deny', null, '04ccdd'],
		['Server started', 'message', undefined, undefined],
		['quiet', 'debug', null, null],
	]);
	assert.deepEqual(broadcasts.filter(([m]) => m === 'log').map(([, d]) => d), [
		'Front door (Alice Smith) (04aabb)',
		'Unknown card (04ccdd)',
		'Server started',
	]);
	backend.error({error: 'Sync failed', detail: 'timeout'});
	assert.deepEqual(sqlRun('INSERT INTO logs').at(-1).params.slice(0, 2), ['Sync failed (timeout)', 'error']);
});
