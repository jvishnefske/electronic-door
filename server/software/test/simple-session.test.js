'use strict';
// Session cookie handling of simple-session.js (node --test).
const test = require('node:test');
const assert = require('node:assert/strict');

const session = require('../simple-session.js');

function fakeResponse(){
	return {
		headers: {},
		setHeader(name, value){ this.headers[name] = value; },
	};
}

function newSessionFor(cookieHeader){
	const res = fakeResponse();
	const s = session.start({headers: {cookie: cookieHeader}}, res);
	return {s, res};
}

test('a request without a session cookie gets a new random session', () => {
	const {s, res} = newSessionFor(undefined);
	assert.match(s.id, /^[0-9a-f]{64}$/);
	assert.equal(res.headers['Set-Cookie'], 'SESSID=' + s.id + '; Path=/; HttpOnly; Secure; SameSite=Strict');
	assert.ok(s.expires > new Date());
	assert.deepEqual(s.properties, {ioSocketID: undefined});
	const other = newSessionFor(undefined).s;
	assert.notEqual(other.id, s.id);
});

test('the session cookie finds the same session and renews it', () => {
	const {s} = newSessionFor('io=sock-1');
	const before = s.expires;
	const res = fakeResponse();
	const again = session.start({headers: {cookie: 'theme=dark; SESSID=' + s.id + '; io=sock-2'}}, res);
	assert.equal(again, s);
	assert.equal(res.headers['Set-Cookie'], undefined);
	assert.ok(again.expires >= before);
	assert.equal(again.properties.ioSocketID, 'sock-2');
	assert.equal(again.response, res);
});

test('an unknown or inherited session id is not trusted', () => {
	for (const id of ['not-a-session', 'constructor', '__proto__', 'hasOwnProperty']) {
		const {s, res} = newSessionFor('SESSID=' + id);
		assert.notEqual(s.id, id);
		assert.ok(res.headers['Set-Cookie'].startsWith('SESSID=' + s.id));
	}
});

test('without a response object no session is created', () => {
	assert.equal(session.start({headers: {cookie: 'SESSID=missing'}}, undefined), undefined);
	assert.equal(session.start({headers: {}}, null), undefined);
});

test('expired sessions are dropped on the next request', () => {
	const {s} = newSessionFor(undefined);
	s.expires = new Date(Date.now() - 1000);
	const {s: fresh} = newSessionFor('SESSID=' + s.id);
	assert.notEqual(fresh.id, s.id);
});

test('cookies without a value parse as empty strings', () => {
	const {s} = newSessionFor('io; SESSID');
	assert.equal(s.properties.ioSocketID, '');
});
