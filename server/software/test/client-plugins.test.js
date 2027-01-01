'use strict';
// The Email Alerter, Door Unlocker, Dummy and Chime plugins, and the test-serial.js bench script.
const test = require('node:test');
const assert = require('node:assert/strict');

const {loadWithStubs, fakeBackend, fakeBroadcaster, crc16modbus} = require('./support/stubs.js');

// ---- Email Alerter ----

function loadEmailAlerter(settings, {sendError = null, sendThrows = false} = {}){
	const backend = fakeBackend({
		getPluginOptions: (name, done) => done(settings),
		addPluginOption: (plugin, name, type, done) => done(),
		removePluginOption: (plugin, name, done) => done && done(),
	});
	const transports = [];
	const nodemailer = {
		createTransport(options){
			const transport = {
				options,
				sent: [],
				sendMail(mail, done){
					if(sendThrows){
						throw new Error('socket closed');
					}
					this.sent.push(mail);
					done(sendError);
				},
			};
			transports.push(transport);
			return transport;
		},
	};
	const broadcaster = fakeBroadcaster();
	const plugin = loadWithStubs('plugins/mcp-plugin-email-alerter/index.js', {
		'nodemailer': nodemailer,
		'../../backend.js': backend,
		'../../broadcast.js': broadcaster,
	});
	return {plugin, backend, broadcaster, transports};
}

const MAIL_SETTINGS = {
	'Server': 'smtp.example.org', 'Protocol': 'smtps', 'Sender address': 'mcp@example.org',
	'Password': 'app-password', 'BCC': 'audit@example.org', 'Subject': 'MCP',
	'door-unlocked': 'desk@example.org',
};

test('Email Alerter mails subscribed events over TLS', (t) => {
	const {plugin, broadcaster, transports} = loadEmailAlerter({...MAIL_SETTINGS});
	plugin.onEnable();
	assert.deepEqual(broadcaster.listeners, [plugin]);
	t.mock.method(console, 'log', () => {});
	plugin.receiveMessage(null, 'door-unlocked', [{client: 9, user: 'Alice'}, {client: 9, user: 'Bob'}]);
	const [transport] = transports;
	assert.deepEqual(transport.options, {host: 'smtp.example.org', port: 465, secure: true, requireTLS: true,
		auth: {user: 'mcp@example.org', pass: 'app-password'}});
	const mail = transport.sent[0];
	assert.equal(mail.to, 'desk@example.org');
	assert.equal(mail.bcc, 'audit@example.org');
	assert.equal(mail.subject, 'MCP: door-unlocked');
	assert.equal(mail.html, '<table><tr><th>client</th><th>user</th></tr><tr><td>9</td><td>Alice</td></tr>'
		+ '<tr><td>9</td><td>Bob</td></tr></table>');
	plugin.receiveMessage(null, 'door-unlocked', {client: 9});
	assert.equal(transport.sent.length, 1);
	assert.equal(transports[1].sent[0].html, '<pre>' + JSON.stringify({client: 9}, null, '\t') + '</pre>');
	plugin.receiveMessage(null, 'Server', 'not a subscription');  // settings are not triggers
	plugin.receiveMessage(null, 'log', 'nobody subscribed');
	assert.equal(transports.length, 2);
});

test('Email Alerter uses STARTTLS for plain smtp and reports send failures', (t) => {
	const failing = loadEmailAlerter({...MAIL_SETTINGS, 'Protocol': 'smtp'}, {sendError: new Error('550 rejected')});
	let done = false;
	failing.plugin.actions[0].execute({}, () => { done = true; });
	assert.ok(done);
	assert.equal(failing.transports[0].options.port, 587);
	assert.equal(failing.transports[0].options.secure, false);
	assert.equal(failing.transports[0].sent[0].subject, 'MCP: Test message from MCP');
	assert.deepEqual(failing.backend.messages('error'), ['Error: 550 rejected']);
	const throwing = loadEmailAlerter({...MAIL_SETTINGS}, {sendThrows: true});
	throwing.plugin.actions[0].execute({});
	assert.deepEqual(throwing.backend.messages('error'), ['Failed to send email: Error: socket closed']);
});

test('Email Alerter subscriptions are plugin options', (t) => {
	const {plugin, backend} = loadEmailAlerter({...MAIL_SETTINGS});
	const add = plugin.actions.find((a) => a.name === 'Add subscription');
	const remove = plugin.actions.find((a) => a.name === 'Delete subscription');
	let added = 0;
	add.execute({Trigger: 'door-opened'}, () => added++);
	add.execute({Trigger: 'sync-error'});
	assert.equal(added, 1);
	assert.deepEqual(backend.called('addPluginOption').map((c) => c.slice(0, 3)),
		[['Email Alerter', 'door-opened', 'text'], ['Email Alerter', 'sync-error', 'text']]);
	remove.execute({Trigger: 'door-opened'}, () => {});
	assert.deepEqual(backend.called('removePluginOption')[0].slice(0, 2), ['Email Alerter', 'door-opened']);
	assert.throws(() => remove.execute({Trigger: 'Password'}), /That is not a trigger!/);
	for(const hook of ['onInstall', 'onUninstall', 'onDisable']){
		plugin[hook]();
	}
});

test('Email Alerter survives a message it cannot compose', (t) => {
	const {plugin, backend} = loadEmailAlerter({...MAIL_SETTINGS});
	t.mock.method(console, 'log', () => {});
	t.mock.method(console, 'error', () => {});
	plugin.receiveMessage(null, 'door-unlocked', {get client(){ throw new Error('unreadable'); }});
	assert.equal(backend.messages('debug').length, 1);
});

// ---- Door Unlocker ----

function loadDoorUnlocker(clients){
	const backend = fakeBackend({
		getClients: () => clients,
		getClientByID: (id) => clients.find((c) => c.clientID == id),
	});
	const broadcaster = fakeBroadcaster();
	const sent = [];
	const superSerial = {
		SERIAL_COMMANDS: {UNLOCK: 0x01, LOCK: 0x02, KEY: 0x03, DOOR: 0x07, DENY: 0x0C},
		send: (...args) => sent.push(args),
	};
	const plugin = loadWithStubs('plugins/mcp-plugin-door-unlocker/index.js', {
		'../../backend.js': backend,
		'../../broadcast.js': broadcaster,
		'../mcp-plugin-super-serial': superSerial,
	});
	return {plugin, backend, broadcaster, sent};
}

function doorClient(clientID, tag, duration = 3){
	return {
		clientID,
		name: 'Door ' + clientID,
		plugins: {'Door Unlocker': {options: [
			{name: 'Unlock duration', value: duration},
			{name: 'Authorization tag', value: tag},
		]}},
	};
}

test('Door Unlocker unlocks for authorized keys and denies the rest', (t) => {
	const clients = [doorClient(9, 'front', '600'), doorClient(10, 'shop', null)];
	const {plugin, backend, broadcaster, sent} = loadDoorUnlocker(clients);
	plugin.onEnable();
	assert.deepEqual(broadcaster.listeners, [plugin]);
	plugin.receiveMessage(null, 'serial-data-received', {to: 0, from: 9, command: 0x03, payload: [4, 0xAB, 0x0C]});
	const [nfc, tag, unlock, deny] = backend.called('checkAuthorizationByNFC')[0];
	assert.equal(nfc, '04ab0c');
	assert.equal(tag, 'front');
	unlock({userID: 7});
	assert.deepEqual(sent[0], [9, 0x01, 600]);  // 600 s does not fit one byte
	assert.deepEqual(backend.called('log')[0], ['Door 9', 7, '04ab0c', 'unlock']);
	assert.deepEqual(broadcaster.broadcasts[0], ['door-unlocked', {client: 9, user: {userID: 7}}]);
	deny(null, 'no such key');
	deny({userID: 8}, 'not authorized');
	assert.deepEqual(backend.called('log').slice(1), [['Door 9 - no such key', null, '04ab0c', 'deny'],
		['Door 9 - not authorized', 8, '04ab0c', 'deny']]);
	assert.deepEqual(sent.slice(1), [[9, 0x0C], [9, 0x0C]]);
	// A door with no configured duration opens for 3 seconds.
	plugin.receiveMessage(null, 'serial-data-received', {to: 0, from: 10, command: 0x03, payload: [1]});
	backend.called('checkAuthorizationByNFC')[1][2]({userID: 7});
	assert.deepEqual(sent.at(-1), [10, 0x01, [0, 3]]);
	plugin.onDisable();
	assert.deepEqual(broadcaster.listeners, []);
});

test('Door Unlocker logs door switches and ignores other traffic', (t) => {
	const clients = [doorClient(9, 'front')];
	const {plugin, backend} = loadDoorUnlocker(clients);
	plugin.receiveMessage(null, 'serial-data-received', {to: 0, from: 9, command: 0x07, payload: [0]});
	plugin.receiveMessage(null, 'serial-data-received', {to: 0, from: 9, command: 0x07, payload: [1]});
	plugin.receiveMessage(null, 'serial-data-received', {to: 5, from: 9, command: 0x07, payload: [1]});
	plugin.receiveMessage(null, 'serial-data-received', {to: 0, from: 9, command: 0x09, payload: []});
	plugin.receiveMessage(null, 'client-updated', {});
	assert.deepEqual(backend.messages('log'), ['Door 9: door opened', 'Door 9: door closed']);
});

test('Door Unlocker client actions and option checks', (t) => {
	const clients = [doorClient(9, 'front'), doorClient(10, 'shop'), {clientID: 11, plugins: {}}];
	const {plugin, backend, broadcaster, sent} = loadDoorUnlocker(clients);
	const [unlockAction, lockAction] = plugin.clientDetails.actions;
	let done = 0;
	unlockAction.execute({Duration: 100000}, clients[0], () => done++);
	unlockAction.execute({Duration: 300}, clients[0]);
	lockAction.execute({}, clients[0], () => done++);
	lockAction.execute({}, clients[0]);
	assert.deepEqual(sent, [[9, 0x01, 65535], [9, 0x01, 300], [9, 0x02], [9, 0x02]]);
	assert.equal(done, 2);
	assert.equal(broadcaster.broadcasts.length, 2);
	const updated = plugin.clientDetails.optionUpdated;
	assert.equal(updated(clients[0], 'Authorization tag', 'shop', 'front'), false);  // door 10 has it
	assert.equal(updated(clients[0], 'Authorization tag', 'garage', 'front'), true);
	assert.equal(updated(clients[0], 'Authorization tag', 'office', ''), true);
	assert.deepEqual(backend.called('updateAuthorizationTag'), [['front', 'garage', 'Door Unlocker']]);
	assert.deepEqual(backend.called('registerAuthorizationTag'), [['office', '', 'Door Unlocker']]);
	updated(clients[0], 'Unlock duration', '-4');
	updated(clients[0], 'Unlock duration', '4');
	assert.deepEqual(backend.called('setClientPluginOption'), [[9, 'Door Unlocker', 'Unlock duration', 0]]);
	assert.throws(() => plugin.actions[0].execute({}), /Not yet implemented/);
	assert.throws(() => plugin.actions[1].execute({}), /Not yet implemented/);
	plugin.onInstall();
	plugin.onUninstall();
});

test('Door Unlocker reports a client without its options', (t) => {
	const {plugin, backend} = loadDoorUnlocker([{clientID: 12, name: 'Bare', plugins: {}}]);
	assert.throws(() => plugin.receiveMessage(null, 'serial-data-received',
		{to: 0, from: 12, command: 0x03, payload: [1]}), TypeError);
	assert.ok(backend.messages('error').includes('Failed to get client options in plugin Door Unlocker'));
	assert.deepEqual(backend.called('checkAuthorizationByNFC'), []);
});

// ---- Dummy and Chime ----

test('the Dummy plugin logs its options', (t) => {
	const backend = fakeBackend({getPluginOptions: (name, done) => done({'Plugin option': 'p'})});
	const plugin = loadWithStubs('plugins/mcp-plugin-dummy/index.js', {'../../backend.js': backend});
	let done = 0;
	plugin.actions[0].execute({'Foo option': 'f'}, () => done++);
	plugin.actions[0].execute({'Foo option': 'g'});
	const client = {plugins: {'Dummy plugin': {options: [{name: 'Client option', value: 'c'}]}}};
	plugin.clientDetails.actions[0].execute({'Bar option': 'b'}, client, () => done++);
	plugin.clientDetails.actions[0].execute({'Bar option': 'b'}, client);
	assert.equal(done, 2);
	assert.ok(backend.messages('log').includes('    Foo parameter  : f'));
	assert.ok(backend.messages('log').includes('     Client option : c'));
	for(const hook of ['onInstall', 'onUninstall', 'onEnable', 'onDisable', 'handleRequest']){
		plugin[hook]();
	}
});

test('the Chime plugin cannot chime every client yet', (t) => {
	const plugin = loadWithStubs('plugins/mcp-plugin-chime/index.js', {
		'../../backend.js': fakeBackend(),
		'../../broadcast.js': fakeBroadcaster(),
		'../mcp-plugin-super-serial': {SERIAL_COMMANDS: {}, send(){}},
	});
	assert.throws(() => plugin.actions[0].execute({}), /Not yet implemented/);
});

// ---- test-serial.js ----

class BenchPort{
	constructor(path, options){
		BenchPort.last = this;
		this.path = path;
		this.options = options;
		this.handlers = {};
		this.written = [];
	}

	on(event, handler){
		this.handlers[event] = handler;
	}

	open(done){
		done(BenchPort.openError);
	}

	write(bytes, done){
		this.written.push(bytes);
		done(BenchPort.writeError);
	}
}

function runBenchScript(t, {openError = null, writeError = null} = {}){
	t.mock.timers.enable({apis: ['setTimeout', 'setInterval']});
	BenchPort.openError = openError;
	BenchPort.writeError = writeError;
	const logged = [];
	t.mock.method(console, 'log', (...args) => logged.push(args.join(' ')));
	t.mock.method(console, 'error', (...args) => logged.push('ERROR ' + args.join(' ')));
	const argv = process.argv;
	process.argv = [argv[0], 'test-serial.js', '/dev/ttyUSB3'];
	try{
		loadWithStubs('plugins/mcp-plugin-super-serial/test-serial.js', {
			'serialport': BenchPort,
			'crc': {crc16modbus},
		});
	}finally{
		process.argv = argv;
	}
	return {port: BenchPort.last, logged};
}

test('test-serial.js prints packets, acknowledges them and sends sample keys', (t) => {
	const {port, logged} = runBenchScript(t);
	assert.equal(port.path, '/dev/ttyUSB3');
	assert.equal(port.options.baudrate, 9600);
	port.handlers.open();
	assert.ok(logged.includes('Super Serial connected'));
	const body = [42, 9, 0, 3, 2, 0xFA, 0x01];
	const crc = crc16modbus(body);
	const frame = [0xFA, 42, 9, 0, 3, 2, 0xFE, 0xFA, 0x01, crc >> 8, crc & 0xFF, 0xFB];
	port.handlers.data(Buffer.from(frame));
	assert.ok(logged.includes('  Payload : 250,1'));
	assert.ok(logged.includes('   CRC OK : true'));
	t.mock.timers.tick(2000);
	const ack = port.written[0];
	assert.deepEqual(ack.slice(0, 6), [0xFA, 42, 0, 9, 0xAA, 0]);
	assert.equal(ack.at(-1), 0xFB);
	t.mock.timers.tick(4000);
	assert.deepEqual(port.written[1], [250, 42, 1, 0, 3, 7, 4, 27, 120, 122, 140, 51, 128, 205, 135, 251]);
	assert.ok(logged.includes('Sending key'));
	const corrupt = frame.slice();
	corrupt[9] ^= 1;
	port.handlers.data(Buffer.from(corrupt));
	assert.ok(logged.includes('   CRC OK : false'));
	assert.ok(logged.some((line) => line.startsWith('Bad CRC')));
});

test('test-serial.js reports port errors', (t) => {
	const {port, logged} = runBenchScript(t, {openError: 'EACCES', writeError: 'EIO'});
	assert.ok(logged.includes('ERROR Serial connection error'));
	port.handlers.error('unplugged');
	assert.ok(logged.includes('ERROR Serial connection error: unplugged'));
	port.handlers.open();
	t.mock.timers.tick(6000);
	assert.ok(logged.includes('ERROR Packet write error'));
});
