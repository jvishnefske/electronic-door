'use strict';
// The server plugins other than Super Serial, each loaded with its backend, network, process and
// device modules replaced by the stand-ins in support/stubs.js or below.
const test = require('node:test');
const assert = require('node:assert/strict');

const {loadWithStubs, fakeBackend, fakeBroadcaster} = require('./support/stubs.js');

// node:https whose requests are answered at once by reply(options, body).
function fakeHttps(reply){
	const requests = [];
	return {
		requests,
		request(options, onResponse){
			return {
				body: '',
				write(data){
					this.body += data;
				},
				end(){
					requests.push({options, body: this.body});
					const handlers = {};
					onResponse({on: (event, handler) => { handlers[event] = handler; }});
					handlers.data(reply(options, this.body));
					handlers.end();
				},
			};
		},
	};
}

// ---- Wild Apricot Sync ----

function waContact(id, overrides = {}){
	return {
		Id: id,
		FirstName: 'First' + id,
		LastName: 'Last' + id,
		Email: 'member' + id + '@example.org',
		Status: 'Active',
		MembershipLevel: {Name: 'Gold'},
		FieldValues: [
			{FieldName: 'Member since', Value: '2020-01-02T00:00:00'},
			{FieldName: 'Group participation', Value: [{Label: 'Laser'}]},
		],
		...overrides,
	};
}

function loadWildApricot(t, contactsJSON, {existing = {}, inDB = {}, groups = []} = {}){
	t.mock.timers.enable({apis: ['setTimeout']});
	const backend = fakeBackend({
		getPluginOptions: (name, done) => done({'API key': 'key-123', 'Account ID': '4242'}),
		getUserByProxyID: (system, id, done) => done(existing[id]),
		addProxyUser: (system, id, user, done) => done(),
		updateUser: (user, done) => done(),
		getUserByEmail: (email, done) => done(inDB[email]),
		getUserGroups: (userID, done) => done(groups),
		addGroup: (name, description, done) => done && done(),
	});
	const broadcaster = fakeBroadcaster();
	const https = fakeHttps((options) => (options.hostname === 'oauth.wildapricot.org'
		? JSON.stringify({access_token: 'token-abc'}) : contactsJSON));
	const plugin = loadWithStubs('plugins/mcp-plugin-wild-apricot-sync/index.js', {
		'node:https': https,
		'../../backend.js': backend,
		'../../broadcast.js': broadcaster,
	});
	return {plugin, backend, broadcaster, https};
}

function syncNow(t, plugin, delay = 10){
	let called = false;
	plugin.actions[0].execute({Delay: delay}, () => { called = true; });
	t.mock.timers.tick(1000);
	assert.ok(called);
}

test('Wild Apricot sync authenticates and downloads contacts', (t) => {
	const {plugin, backend, https} = loadWildApricot(t, JSON.stringify({Contacts: []}));
	syncNow(t, plugin);
	const [token, contacts] = https.requests;
	assert.equal(token.options.method, 'POST');
	assert.equal(token.options.headers.Authorization, 'Basic ' + Buffer.from('APIKEY:key-123').toString('base64'));
	assert.match(token.body, /^grant_type=client_credentials/);
	assert.equal(contacts.options.hostname, 'api.wildapricot.org');
	assert.match(contacts.options.path, /^\/v2\/accounts\/4242\/Contacts\?\$async=false/);
	assert.equal(contacts.options.headers.Authorization, 'Bearer token-abc');
	assert.ok(backend.messages('debug').includes('0 contacts to sync'));
});

test('Wild Apricot sync updates a member and their groups', (t) => {
	const email = 'member1@example.org';
	const groups = [
		{name: 'WA-Level: Silver', enrolled: true},
		{name: 'WA-Group: Pottery', enrolled: true},
		{name: 'WA-Group: Laser', enrolled: true},
		{name: 'Staff', enrolled: true},
		{name: 'WA-Level: Bronze', enrolled: false},
	];
	const {plugin, backend} = loadWildApricot(t, JSON.stringify({Contacts: [waContact(1)]}),
		{existing: {1: {userID: 5}}, inDB: {[email]: {userID: 5}}, groups});
	syncNow(t, plugin);
	const saved = backend.called('updateUser')[0][0];
	assert.equal(saved.userID, 5);
	assert.equal(saved.status, 'active');
	assert.equal(saved.email, email);
	assert.equal(saved.joinDate, Math.floor(new Date('2020-01-02T00:00:00').getTime() / 1000));
	assert.deepEqual(backend.called('setGroupEnrollment').map((c) => c.slice(0, 3)), [
		[5, 'WA-Level: Silver', false],     // old level dropped
		[5, 'WA-Group: Laser', true],       // still in Laser
		[5, 'WA-Group: Pottery', false],    // left Pottery
		[5, 'WA-Level: Gold', true],        // new level
	]);
	assert.deepEqual(backend.called('addGroup').map((c) => c[0]), ['WA-Group: Laser', 'WA-Level: Gold']);
	assert.ok(backend.messages('log').includes('WildApricot Sync complete!'));
});

test('Wild Apricot sync adds new members and marks lapsed ones inactive', (t) => {
	const contacts = [
		waContact(2),                                                    // new in the door system
		waContact(3, {Status: 'Lapsed'}),                                // no level change needed
		waContact(4, {FieldValues: []}),                                 // no join date: skipped
		waContact(5, {Status: 'Lapsed', MembershipLevel: null, FieldValues: [  // no level at all
			{FieldName: 'Member since', Value: '2019-05-06T00:00:00'}]}),
		waContact(7, {MembershipLevel: {Name: 'Non-Member'}}),
		waContact(8, {'Suspended member': true}),
	];
	const {plugin, backend} = loadWildApricot(t, JSON.stringify({Contacts: contacts}), {
		existing: {3: {userID: 30}, 5: {userID: 50}, 7: {userID: 70}, 8: {userID: 80}},
		inDB: {'member3@example.org': {userID: 30}, 'member5@example.org': {userID: 50},
			'member7@example.org': {userID: 70}, 'member8@example.org': {userID: 80}},
		groups: [{name: 'WA-Level: Gold', enrolled: true}],
	});
	syncNow(t, plugin);
	assert.deepEqual(backend.called('addProxyUser').map((c) => c.slice(0, 2)), [['WildApricot', 2]]);
	assert.ok(backend.messages('error').includes('User creation must have failed? member2@example.org'));
	const statuses = backend.called('updateUser').map((c) => [c[0].email, c[0].status]);
	assert.deepEqual(statuses, [
		['member2@example.org', 'active'],
		['member3@example.org', 'inactive'],
		['member5@example.org', 'inactive'],
		['member7@example.org', 'inactive'],
		['member8@example.org', 'inactive'],
	]);
	// Members 3 and 8 stay in their level group; 5 (no level) and 7 (Non-Member) leave it.
	const goldChanges = backend.called('setGroupEnrollment').filter((c) => c[1] === 'WA-Level: Gold');
	assert.deepEqual(goldChanges.map((c) => [c[0], c[2]]), [[50, false], [70, false]]);
	assert.ok(!backend.messages('log').includes('WildApricot Sync complete!'));  // member 2 never finished
});

test('Wild Apricot sync reports download and contact errors', (t) => {
	const failed = loadWildApricot(t, JSON.stringify({reason: 'quota'}));
	syncNow(t, failed.plugin);
	assert.ok(failed.backend.messages('error').includes('WildApricot failed to download contacts: {"reason":"quota"}'));
	t.mock.timers.reset();
	const broken = loadWildApricot(t, JSON.stringify({Contacts: [waContact(6, {FieldValues: undefined})]}));
	t.mock.method(console, 'error', () => {});
	syncNow(t, broken.plugin);
	assert.ok(broken.backend.messages('error').includes('WildApricot Sync failed while attempting to update user :('));
	assert.equal(broken.broadcaster.broadcasts[0][0], 'sync-error');
});

test('Wild Apricot plugin lifecycle', (t) => {
	const {plugin, backend, broadcaster} = loadWildApricot(t, '{}');
	plugin.onInstall();
	assert.deepEqual(backend.called('addProxySystem'), [['WildApricot']]);
	plugin.onEnable();
	assert.deepEqual(broadcaster.listeners, [plugin]);
	plugin.onDisable();
	assert.deepEqual(broadcaster.listeners, []);
	plugin.onUninstall();
	plugin.receiveMessage();
});

// ---- Google Drive Backup ----

function loadDriveBackup(t, settings, {execFailures = {}, tmpError = null, uploadError = null, unlinkError = null} = {}){
	const backend = fakeBackend({
		getPluginOptions: (name, done) => done(settings),
		setPluginOption: (plugin, name, value, done) => {
			// Stored as text, as the database column holds it.
			settings[name] = (value !== null && typeof value === 'object') ? JSON.stringify(value) : value;
			done();
		},
	});
	const executed = [];
	const childProcess = {
		execFile(program, args, options, done){
			const callback = done || options;
			executed.push([program, args, done ? options : undefined]);
			const failure = execFailures[program];
			callback(failure ? new Error(failure) : null, '', failure ? 'stderr of ' + program : '');
		},
	};
	const uploads = [];
	class OAuth2{
		constructor(id, secret, redirect){
			this.args = [id, secret, redirect];
		}

		setCredentials(credentials){
			this.credentials = credentials;
		}

		generateAuthUrl(options){
			return 'https://accounts.example/auth?scope=' + options.scope + '&id=' + this.args[0];
		}

		getToken(code, done){
			if(code === 'bad'){
				done('invalid_grant');
			}else{
				done(null, {access_token: 'tok-' + code});
			}
		}
	}
	const google = {
		auth: {OAuth2},
		drive: () => ({files: {insert: (request, done) => {
			uploads.push(request);
			done(uploadError);
		}}}),
	};
	const unlinked = [];
	const fs = {
		createReadStream: (path) => ({stream: path}),
		unlink: (path, done) => {
			unlinked.push(path);
			done(unlinkError);
		},
	};
	let cleanedUp = 0;
	const tmp = {file: (done) => done(tmpError, '/tmp/backup-1', 7, () => { cleanedUp++; })};
	const plugin = loadWithStubs('plugins/mcp-plugin-google-drive-backup/index.js', {
		'../../backend.js': backend,
		'node:fs': fs,
		'tmp': tmp,
		'node:child_process': childProcess,
		'googleapis': google,
	});
	const action = (name) => plugin.actions.find((a) => a.name === name);
	return {plugin, backend, executed, uploads, unlinked, action, cleanedUp: () => cleanedUp};
}

test('Google Drive backup dumps, compresses, copies and uploads the database', (t) => {
	const settings = {'Client ID': 'cid', 'Client secret': 'cs', 'token': JSON.stringify({refresh_token: 'r'}),
		'Folder ID': 'folder-9', 'Local backup destination': 'backup@nas:~/'};
	const drive = loadDriveBackup(t, settings);
	let done = false;
	drive.action('Backup Now').execute({}, () => { done = true; });
	assert.ok(done);
	const [dump, zip, copy] = drive.executed;
	assert.deepEqual(dump.slice(0, 2), ['/usr/bin/pg_dump', ['-h', 'localhost', '-f', '/tmp/backup-1', 'master_control_program']]);
	assert.deepEqual(dump[2].env, {PGUSER: 'mcp', PGPASSWORD: 'db-pass'});
	assert.deepEqual(zip.slice(0, 2), ['/bin/gzip', ['-f', '/tmp/backup-1']]);
	assert.equal(copy[0], '/usr/bin/scp');
	assert.equal(copy[1][0], '/tmp/backup-1.gz');
	assert.match(copy[1][1], /^backup@nas:~\/\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d\.sql\.gz$/);
	const upload = drive.uploads[0];
	assert.deepEqual(upload.auth.credentials, {refresh_token: 'r'});
	assert.equal(upload.resource.parents[0].id, 'folder-9');
	assert.equal(upload.media.body.stream, '/tmp/backup-1.gz');
	assert.deepEqual(drive.unlinked, ['/tmp/backup-1.gz']);
	assert.equal(drive.cleanedUp(), 1);
	assert.ok(drive.backend.messages('log').includes('Local (SCP) backup finished'));
	assert.ok(drive.backend.messages('log').some((m) => m.startsWith('Backup generated and uploaded!')));
});

test('Google Drive backup stops at the first failing step', (t) => {
	const authorized = () => ({'token': JSON.stringify({})});
	const notAuthorized = loadDriveBackup(t, {});
	notAuthorized.action('Backup Now').execute({});
	assert.ok(notAuthorized.backend.messages('error').includes('Google Drive Backup: not authorized with Google yet'));
	const noTmp = loadDriveBackup(t, authorized(), {tmpError: 'ENOSPC'});
	noTmp.action('Backup Now').execute({});
	assert.ok(noTmp.backend.messages('error').includes('Google Drive Backup failed: ENOSPC'));
	const dumpFails = loadDriveBackup(t, authorized(), {execFailures: {'/usr/bin/pg_dump': 'no db'}});
	dumpFails.action('Backup Now').execute({});
	assert.deepEqual(dumpFails.backend.messages('error'), ['Google Drive Backup failed: Error: no db', 'stderr of /usr/bin/pg_dump']);
	assert.equal(dumpFails.executed.length, 1);
	const zipFails = loadDriveBackup(t, authorized(), {execFailures: {'/bin/gzip': 'disk'}});
	zipFails.action('Backup Now').execute({});
	assert.ok(zipFails.backend.messages('error').includes('Zip failed: Error: disk'));
	const copyAndUploadFail = loadDriveBackup(t, authorized(), {execFailures: {'/usr/bin/scp': 'host down'}, uploadError: 'quota'});
	copyAndUploadFail.action('Backup Now').execute({});
	assert.ok(copyAndUploadFail.backend.messages('error').includes('SCP failed: Error: host down'));
	assert.ok(copyAndUploadFail.backend.messages('error').includes('quota'));
	assert.deepEqual(copyAndUploadFail.unlinked, []);  // kept for another try
	const unlinkFails = loadDriveBackup(t, authorized(), {unlinkError: 'EBUSY'});
	unlinkFails.action('Backup Now').execute({});
	assert.ok(unlinkFails.backend.messages('debug').includes('Could not remove /tmp/backup-1.gz: EBUSY'));
	assert.equal(unlinkFails.cleanedUp(), 1);
});

test('Google Drive authorization stores the client and the token', (t) => {
	const settings = {};
	const drive = loadDriveBackup(t, settings);
	let reply;
	drive.action('Authorize').execute({'Client ID': 'my-id', 'Client secret': 'my-secret', 'Hostname': 'door.example.org'},
		(result) => { reply = result; });
	assert.deepEqual(drive.backend.called('setPluginOption').map((c) => [c[1], c[2]]),
		[['Client ID', 'my-id'], ['Client secret', 'my-secret'], ['Hostname', 'door.example.org']]);
	assert.equal(reply.url, 'https://accounts.example/auth?scope=https://www.googleapis.com/auth/drive&id=my-id');
	const written = [];
	drive.plugin.handleRequest({params: {code: 'c0de'}}, {write: (text) => written.push(text)});
	assert.equal(settings.token, JSON.stringify({access_token: 'tok-c0de'}));
	assert.equal(written[0], '<html><script>window.close();</script></html>');
	drive.plugin.handleRequest({params: {code: 'bad'}}, {write: () => {}});
	assert.deepEqual(drive.backend.messages('error'), ['Google auth error', 'invalid_grant']);
	drive.action('De-authorize').execute({}, () => {});
	assert.equal(settings.token, null);
	drive.action('De-authorize').execute({});
	// The redirect URI uses the default host until one is set.
	const fresh = loadDriveBackup(t, {});
	fresh.action('Authorize').execute({}, () => {});
	fresh.plugin.onEnable();
	fresh.plugin.onInstall();
	fresh.plugin.onUninstall();
	fresh.plugin.onDisable();
});

// ---- System Tools ----

function loadSystemTools(t, {readError = null} = {}){
	t.mock.timers.enable({apis: ['setTimeout']});
	const backend = fakeBackend();
	const executed = [];
	const spawned = [];
	const childProcess = {
		execFile(program, args, done){
			executed.push([program, args]);
			done(program === '/bin/systemctl' && args[0] === 'poweroff' ? new Error('denied') : null);
		},
		spawn(program, args){
			const handlers = {};
			const proc = {
				args: [program, args],
				stdout: {on: (event, handler) => { handlers[event] = handler; }},
				stdin: {ended: false, end(){ this.ended = true; }},
				emit: (event, data) => handlers[event](data),
			};
			spawned.push(proc);
			return proc;
		},
	};
	const files = {};
	const fs = {
		writeSync: (fd, data) => { files[fd] = (files[fd] || '') + data; },
		close: (fd, done) => done(),
		readFile: (path, encoding, done) => done(readError, 'log for ' + path),
	};
	let cleaned = 0;
	const tmp = {file: (done) => done(null, '/tmp/tmp-journal-42', 3, () => { cleaned++; })};
	const plugin = loadWithStubs('plugins/mcp-plugin-system-tools/index.js', {
		'../../backend.js': backend,
		'node:child_process': childProcess,
		'tmp': tmp,
		'node:fs': fs,
	});
	const action = (name) => plugin.actions.find((a) => a.name === name);
	return {plugin, backend, executed, spawned, files, action, cleaned: () => cleaned};
}

function fakeResponse(){
	return {
		sent: [],
		written: [],
		ended: false,
		send(...args){ this.sent.push(args); },
		write(text){ this.written.push(text); },
		end(){ this.ended = true; },
	};
}

test('System Tools restarts, reboots and powers off through systemctl', (t) => {
	const tools = loadSystemTools(t);
	let callbacks = 0;
	for(const name of ['Restart MCP', 'Reboot server', 'Shutdown server']){
		tools.action(name).execute({}, () => callbacks++);
		tools.action(name).execute({});
	}
	assert.equal(tools.executed.length, 0);  // each runs a second later
	t.mock.timers.tick(1000);
	assert.deepEqual(tools.executed.slice(0, 2), [['/bin/systemctl', ['restart', 'master-control-program']],
		['/bin/systemctl', ['restart', 'master-control-program']]]);
	assert.equal(callbacks, 3);
	assert.ok(tools.backend.messages('error').includes('System Tools: /bin/systemctl failed: Error: denied'));
	assert.ok(tools.backend.messages('log').includes('System will now reboot'));
	for(const hook of ['onInstall', 'onUninstall', 'onEnable', 'onDisable']){
		tools.plugin[hook]();
	}
});

test('System Tools serves the journal once it has been written', (t) => {
	const tools = loadSystemTools(t);
	let link;
	tools.action('Download log').execute({'Log line limit': '200'}, (result) => { link = result.url; });
	assert.equal(link, '/api/plugins/System%20Tools/handler?f=tmp-journal-42');
	const journal = tools.spawned[0];
	assert.deepEqual(journal.args, ['/bin/journalctl', ['-u', 'master-control-program', '--no-pager', '-n', '200']]);
	assert.ok(journal.stdin.ended);
	journal.emit('data', 'line one\n');
	const waiting = fakeResponse();
	tools.plugin.handleRequest({params: {f: 'tmp-journal-42'}}, waiting);
	assert.match(waiting.written[0], /Retrieving log\.\.\. \(9 bytes/);
	assert.ok(waiting.ended);
	journal.emit('end');
	assert.equal(tools.files[3], 'line one\n');
	const done = fakeResponse();
	tools.plugin.handleRequest({params: {f: 'tmp-journal-42'}}, done);
	assert.deepEqual(done.written, ['log for /tmp/tmp-journal-42']);
	assert.equal(tools.cleaned(), 1);
	const gone = fakeResponse();
	tools.plugin.handleRequest({params: {f: 'tmp-journal-42'}}, gone);  // served once
	assert.deepEqual(gone.sent, [[404, 'File not found :(']]);
	tools.plugin.handleRequest({params: {f: '__proto__'}}, fakeResponse());
	tools.action('Download log').execute({}, undefined);
	assert.deepEqual(tools.spawned[1].args[1], ['-u', 'master-control-program', '--no-pager']);
});

test('System Tools reports an unreadable journal file', (t) => {
	const tools = loadSystemTools(t, {readError: 'EACCES'});
	tools.action('Download log').execute({}, () => {});
	tools.spawned[0].emit('end');
	const response = fakeResponse();
	tools.plugin.handleRequest({params: {f: 'tmp-journal-42'}}, response);
	assert.deepEqual(response.sent, [[500]]);
	assert.ok(tools.backend.messages('error').includes('Systemd log failed :('));
});

test('System Tools reports a failed temporary file', (t) => {
	t.mock.timers.enable({apis: ['setTimeout']});
	const backend = fakeBackend();
	const plugin = loadWithStubs('plugins/mcp-plugin-system-tools/index.js', {
		'../../backend.js': backend,
		'tmp': {file: (done) => done('EMFILE')},
	});
	plugin.actions[0].execute({}, () => {});
	assert.deepEqual(backend.messages('error'), ['Systemd log failed: EMFILE']);
});
