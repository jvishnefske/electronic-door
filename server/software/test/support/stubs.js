'use strict';
// Loads a server module with some of its require()s answered by test doubles, and builds a
// recording stand-in for backend.js. Used by the node --test files in this folder.
const Module = require('node:module');
const path = require('node:path');

const SERVER_DIR = path.resolve(__dirname, '..', '..');

// Requires SERVER_DIR/relativePath afresh; a require(request) whose request string is a key of
// stubs gets that value instead of the real module.
function loadWithStubs(relativePath, stubs){
	const target = require.resolve(path.join(SERVER_DIR, relativePath));
	const originalLoad = Module._load;
	Module._load = function(request, parent, isMain){
		if(Object.hasOwn(stubs, request)){
			return stubs[request];
		}
		return originalLoad.call(this, request, parent, isMain);
	};
	try{
		delete require.cache[target];
		return require(target);
	}finally{
		Module._load = originalLoad;
	}
}

// backend.js as the plugins see it: every method call is recorded in calls as [name, ...args];
// handlers supplies the behaviour of the methods a test cares about.
function fakeBackend(handlers = {}){
	const calls = [];
	const base = {
		calls,
		connectionParameters: {user: 'mcp', password: 'db-pass', database: 'master_control_program'},
		regroup(array, keyName, valueName){
			const data = {};
			array.forEach(function(item){
				data[item[keyName]] = item[valueName];
			});
			return data;
		},
		called(name){
			return calls.filter((call) => call[0] === name).map((call) => call.slice(1));
		},
		messages(name){
			return this.called(name).map((args) => String(args[0]));
		},
	};
	return new Proxy(base, {
		get(target, name){
			if(Object.hasOwn(target, name) || typeof name === 'symbol'){
				return target[name];
			}
			return function(...args){
				calls.push([name, ...args]);
				return handlers[name] ? handlers[name](...args) : undefined;
			};
		},
	});
}

// broadcast.js: records broadcasts and subscriptions.
function fakeBroadcaster(){
	return {
		broadcasts: [],
		listeners: [],
		broadcast(source, message, data){
			this.broadcasts.push([message, data]);
		},
		subscribe(listener){
			this.listeners.push(listener);
		},
		unsubscribe(listener){
			this.listeners = this.listeners.filter((l) => l !== listener);
		},
	};
}

// The Modbus CRC-16 the crc package's crc16modbus computes.
function crc16modbus(bytes){
	let crc = 0xFFFF;
	for(const byte of bytes){
		crc ^= byte;
		for(let bit = 0; bit < 8; bit++){
			crc = (crc & 1) ? (crc >>> 1) ^ 0xA001 : crc >>> 1;
		}
	}
	return crc;
}

module.exports = {SERVER_DIR, loadWithStubs, fakeBackend, fakeBroadcaster, crc16modbus};
