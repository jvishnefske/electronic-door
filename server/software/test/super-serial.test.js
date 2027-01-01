'use strict';
// The Super Serial plugin (RS485 link to the door clients) with the serial port, GPIO and
// backend replaced, and its timers driven by the test.
const test = require('node:test');
const assert = require('node:assert/strict');

const {loadWithStubs, fakeBackend, fakeBroadcaster, crc16modbus} = require('./support/stubs.js');

const START = 0xFA;
const END = 0xFB;
const ESCAPE = 0xFE;
const ACK = 0xAA;

class FakeSerialPort{
	constructor(port, options){
		FakeSerialPort.instances.push(this);
		this.port = port;
		this.options = options;
		this.handlers = {};
		this.written = [];
		this.open_ = false;
		this.openError = FakeSerialPort.nextOpenError;
		this.writeError = null;
		this.drainError = null;
		this.closed = false;
	}

	on(event, handler){
		this.handlers[event] = handler;
	}

	open(callback){
		if(this.openError){
			callback(this.openError);
			return;
		}
		this.open_ = true;
		callback(null);
		this.handlers.open();
	}

	isOpen(){
		return this.open_;
	}

	// Like serialport, write and drain report back asynchronously.
	write(bytes, callback){
		this.written.push(Array.from(bytes));
		setTimeout(() => callback(this.writeError), 0);
	}

	drain(callback){
		setTimeout(() => callback(this.drainError), 1);
	}

	close(){
		this.closed = true;
		this.open_ = false;
	}

	receive(bytes){
		this.handlers.data(bytes);
	}
}
FakeSerialPort.instances = [];
FakeSerialPort.nextOpenError = null;

class FakeGpio{
	constructor(pin, direction){
		if(FakeGpio.fails){
			throw new Error('no GPIO here');
		}
		this.pin = pin;
		this.direction = direction;
		this.levels = [];
		FakeGpio.last = this;
	}

	writeSync(level){
		this.levels.push(level);
	}
}

function escape(bytes){
	const out = [];
	bytes.forEach(function(byte){
		if(byte === START || byte === END || byte === ESCAPE){
			out.push(ESCAPE);
		}
		out.push(byte);
	});
	return out;
}

// A frame as a door client sends it: START, ID, from, to, command, length, payload, CRC (high first), END.
function clientFrame(transactionID, from, command, payload = []){
	const body = [transactionID, from, 0, command, payload.length, ...payload];
	const crc = crc16modbus(body);
	return [START, ...escape([...body, crc >> 8, crc & 0xFF]), END];
}

function unescapeFrame(frame){
	const out = [];
	let escaped = false;
	frame.forEach(function(byte){
		if(byte === ESCAPE && !escaped){
			escaped = true;
		}else{
			out.push(byte);
			escaped = false;
		}
	});
	return out;
}

function setup(t, {timeout = null, retries = null, clients = [{clientID: 9}], rwPin = 18} = {}){
	t.mock.timers.enable({apis: ['setTimeout', 'setInterval']});
	FakeSerialPort.instances = [];
	FakeSerialPort.nextOpenError = null;
	FakeGpio.fails = false;
	const known = clients.slice();
	const backend = fakeBackend({
		getClients: () => known,
		addClient: (id, name, done) => {
			known.push({clientID: id});
			done();
		},
	});
	const broadcaster = fakeBroadcaster();
	const plugin = loadWithStubs('plugins/mcp-plugin-super-serial/index.js', {
		'../../backend.js': backend,
		'../../broadcast.js': broadcaster,
		'serialport': FakeSerialPort,
		'onoff': {Gpio: FakeGpio},
		'crc': {crc16modbus},
	});
	const option = (name) => plugin.options.find((o) => o.name === name);
	option('Timeout').value = timeout;
	option('Max retries').value = retries;
	option('RW Toggle Pin').value = rwPin;
	t.after(() => plugin.onDisable());
	return {plugin, backend, broadcaster, port: () => FakeSerialPort.instances.at(-1)};
}

// Moves the mocked clock on one millisecond at a time, so timers set by timers also run in order.
function advance(t, ms){
	for(let i = 0; i < ms; i++){
		t.mock.timers.tick(1);
	}
}

// Runs the 20 ms driver turn-around and the write time of every queued packet.
function flushWrites(t){
	advance(t, 1000);
}

test('enabling opens the configured port and takes the RS485 driver', (t) => {
	const {plugin, broadcaster, port} = setup(t);
	plugin.onEnable();
	assert.equal(port().port, '/dev/ttyUSB0');
	assert.deepEqual(port().options, {baudrate: 9600, autoOpen: false});
	assert.equal(FakeGpio.last.pin, 18);
	assert.deepEqual(FakeGpio.last.levels, [1]);  // receive mode
	assert.ok(broadcaster.listeners.includes(plugin));
});

test('send frames, CRCs and escapes a packet, toggling the driver around the write', (t) => {
	const {plugin, port} = setup(t);
	plugin.onEnable();
	plugin.send(9, plugin.SERIAL_COMMANDS.UNLOCK, [0xFA]);
	assert.deepEqual(port().written, []);  // waits for the driver turn-around
	flushWrites(t);
	const frame = port().written[0];
	assert.equal(frame[0], START);
	assert.equal(frame.at(-1), END);
	const body = unescapeFrame(frame.slice(1, -1));
	assert.deepEqual(body.slice(0, 6), [0, 0, 9, 1, 1, 0xFA]);
	const crc = crc16modbus(body.slice(0, 6));
	assert.equal((body[6] << 8) + body[7], crc);
	assert.ok(frame.includes(ESCAPE));  // the 0xFA payload byte was escaped
	assert.deepEqual(FakeGpio.last.levels, [1, 0, 1]);
	// The next packet gets the next transaction ID; text and numbers become bytes.
	plugin.send(9, plugin.SERIAL_COMMANDS.TEXT, 'Hi');
	plugin.send(9, plugin.SERIAL_COMMANDS.ADDRESS, 0x1234);
	plugin.send(9, plugin.SERIAL_COMMANDS.LOCK);
	flushWrites(t);
	const bodies = port().written.slice(1).map((f) => unescapeFrame(f.slice(1, -1)));
	assert.deepEqual(bodies[0].slice(0, 7), [1, 0, 9, 4, 2, 0x48, 0x69]);
	assert.deepEqual(bodies[1].slice(0, 7), [2, 0, 9, 0, 2, 0x12, 0x34]);
	assert.deepEqual(bodies[2].slice(0, 5), [3, 0, 9, 2, 0]);
});

test('broadcast packets use transaction 7 and address 255', (t) => {
	const {plugin, port} = setup(t, {rwPin: null});
	plugin.onEnable();
	plugin.broadcast(plugin.SERIAL_COMMANDS.LIGHTS, [1, 2]);
	assert.deepEqual(unescapeFrame(port().written[0].slice(1, -1)).slice(0, 5), [7, 0, 255, 8, 2]);
});

test('a packet from a client is broadcast once and acknowledged', (t) => {
	const {plugin, backend, broadcaster, port} = setup(t);
	plugin.onEnable();
	port().receive([0x00, 0x13, ...clientFrame(0, 9, 0x03, [4, 0xFB, 0x11])]);  // noise first
	const received = broadcaster.broadcasts.filter(([message]) => message === 'serial-data-received');
	assert.equal(received.length, 1);
	assert.equal(received[0][1].from, 9);
	assert.deepEqual(received[0][1].payload, [4, 0xFB, 0x11]);
	flushWrites(t);
	const ack = unescapeFrame(port().written[0].slice(1, -1));
	assert.deepEqual(ack.slice(0, 5), [0, 0, 9, ACK, 0]);  // the ACK carries the packet's ID
	// The same packet again (a lost ACK): acknowledged, not broadcast again.
	port().receive(clientFrame(0, 9, 0x03, [4, 0xFB, 0x11]));
	assert.equal(broadcaster.broadcasts.filter(([message]) => message === 'serial-data-received').length, 1);
	assert.ok(backend.messages('debug').includes('Received duplicate packet: 9.0'));
	assert.ok(backend.messages('debug').some((m) => m.startsWith('RAW Serial')));
});

test('bad CRCs, address 0 and unknown clients', (t) => {
	const {plugin, backend, broadcaster, port} = setup(t);
	plugin.onEnable();
	const corrupt = clientFrame(0, 9, 0x07, [1]);
	corrupt[corrupt.length - 2] ^= 0x01;
	port().receive(corrupt);
	assert.ok(backend.messages('debug').some((m) => m.startsWith('Bad CRC')));
	port().receive(clientFrame(0, 0, 0x07, [1]));  // from the server's own address: ignored
	assert.equal(broadcaster.broadcasts.length, 0);
	// A client the server has not seen yet is added, then handled.
	port().receive(clientFrame(0, 12, 0x07, [1]));
	assert.deepEqual(backend.called('addClient')[0].slice(0, 2), [12, null]);
	assert.equal(broadcaster.broadcasts.at(-1)[1].from, 12);
	// A broadcast-address packet is not acknowledged.
	port().receive(clientFrame(3, 255, 0x09, []));
	flushWrites(t);
	const acks = port().written.map((f) => unescapeFrame(f.slice(1, -1))).filter((b) => b[3] === ACK);
	assert.deepEqual(acks.map((b) => b[2]), [12]);
});

test('with a timeout, packets are resent until acknowledged or out of retries', (t) => {
	const {plugin, backend, port} = setup(t, {timeout: 500, retries: 2, rwPin: null});
	plugin.onEnable();
	plugin.send(9, plugin.SERIAL_COMMANDS.DENY);
	plugin.send(9, plugin.SERIAL_COMMANDS.LOCK);  // queued behind the first
	assert.equal(port().written.length, 1);
	advance(t, 1);  // the write drains; the ACK timeout starts
	advance(t, 501);
	advance(t, 501);
	assert.equal(port().written.length, 3);  // two resends
	assert.ok(backend.messages('debug').includes('Resending packet (2/2): ' + plugin.byteArrayToHexString(port().written[0])));
	advance(t, 501);
	assert.ok(backend.messages('debug').some((m) => m.startsWith('Packet failed after 2 retries')));
	assert.equal(port().written.length, 4);  // the LOCK goes out next
	// Its ACK arrives: the queue moves on without resending.
	advance(t, 1);
	port().receive(clientFrame(1, 9, ACK, []));
	advance(t, 501);
	assert.equal(port().written.length, 4);
	assert.ok(backend.messages('debug').includes('ACK received for 1, from 9'));
});

test('a silent link is reset by the watchdog', (t) => {
	const {plugin, backend} = setup(t, {rwPin: null});
	plugin.onEnable();
	advance(t, 60000);
	assert.ok(backend.messages('debug').includes('Super serial watchdog activated'));
	advance(t, 2000);
	assert.ok(backend.messages('debug').includes('Super serial reconnecting'));
	advance(t, 1000);
	assert.equal(FakeSerialPort.instances.length, 2);  // a new port was opened
	assert.ok(FakeSerialPort.instances[0].closed);
});

test('port and driver errors are reported', (t) => {
	const {plugin, backend, port} = setup(t);
	FakeGpio.fails = true;
	FakeSerialPort.nextOpenError = new Error('busy');
	plugin.onEnable();
	assert.ok(backend.messages('error').includes('Cannot open Super Serial port: busy'));
	plugin.send(9, plugin.SERIAL_COMMANDS.LOCK);
	assert.ok(backend.messages('error').includes('Super Serial not connected. Attempting to reconnect...'));
	FakeSerialPort.nextOpenError = null;
	plugin.onDisable();
	plugin.onEnable();
	assert.ok(backend.messages('error').includes('Super Serial Failed to toggle GPIO 18'));
	port().handlers.error('EIO');
	port().handlers.disconnect('gone');
	assert.ok(backend.messages('error').includes('Serial Port error: EIO'));
	assert.ok(backend.messages('debug').includes('Serial Port disconnected: gone'));
	port().writeError = 'write failed';
	port().drainError = 'drain failed';
	plugin.send(9, plugin.SERIAL_COMMANDS.LOCK);
	flushWrites(t);
	assert.equal(backend.messages('error').filter((m) => m === 'Packet write error').length, 2);
	port().write = () => {
		throw new Error('port closed under us');
	};
	plugin.send(9, plugin.SERIAL_COMMANDS.LOCK);  // the exception sets the reconnect trigger
	advance(t, 2000);
	assert.ok(backend.messages('debug').includes('Super serial reconnecting'));
});

test('client renames and deletions, and the reset action', (t) => {
	const {plugin, port} = setup(t, {rwPin: null});
	plugin.onEnable();
	plugin.receiveMessage(null, 'client-updated', {details: {clientID: 20}, oldID: 9});
	const address = unescapeFrame(port().written[0].slice(1, -1));
	assert.deepEqual(address.slice(2, 6), [9, 0, 1, 20]);  // told its new address at the old one
	plugin.send(20, plugin.SERIAL_COMMANDS.LOCK);  // the client's record moved to 20
	plugin.receiveMessage(null, 'client-updated', {details: {clientID: 20}, oldID: 20});
	plugin.receiveMessage(null, 'client-deleted', 20);
	assert.throws(() => plugin.send(20, plugin.SERIAL_COMMANDS.LOCK), TypeError);  // no such client any more
	const reset = plugin.actions.find((a) => a.name === 'Reset connection');
	let done = 0;
	reset.execute({Delay: '10'}, () => done++);
	assert.equal(FakeSerialPort.instances.length, 1);
	advance(t, 10);
	assert.equal(FakeSerialPort.instances.length, 2);
	reset.execute({Delay: '0'});
	assert.equal(FakeSerialPort.instances.length, 3);
	assert.equal(done, 1);
});

test('byte helpers', (t) => {
	const {plugin} = setup(t);
	assert.deepEqual(plugin.stringToByteArray('AZ'), [0x41, 0x5A]);
	assert.deepEqual(plugin.hexStringToByteArray('0aff1'), [0x0A, 0xFF]);
	assert.deepEqual(plugin.hexStringToByteArray(''), []);
	assert.equal(plugin.byteArrayToHexString([0x0A, 0xFF, 0]), '0aff00');
});
