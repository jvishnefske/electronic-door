// Based on https://github.com/josephwegner/node-session
const crypto = require('node:crypto');

const DEBUG = false;
const SESSION_MINUTES = 30;

// Keyed by session id. A Map keeps a client-chosen id such as '__proto__' from ever
// reaching Object.prototype.
const sessions = new Map();

function expiryTime(){
	const dt = new Date();
	dt.setMinutes(dt.getMinutes() + SESSION_MINUTES);
	return dt;
}

function isExpired(session){
	return session.expires < new Date();
}

function parseCookies(header){
	const cookies = new Map();
	if(typeof header === "string"){
		header.split(';').forEach(function(cookie){
			const parts = cookie.split('=');
			cookies.set(parts[0].trim(), (parts[1] || '').trim());
		});
	}
	return cookies;
}

function newSession(res){
	// 256 bits from the operating system's cryptographic random source
	const SESSID = crypto.randomBytes(32).toString('hex');
	const session = {
		id: SESSID,
		expires: expiryTime(),
		properties: {}
	};
	sessions.set(SESSID, session);
	res.setHeader('Set-Cookie', 'SESSID=' + SESSID + '; Path=/; HttpOnly; Secure; SameSite=Strict');
	return session;
}

function cleanSessions(){
	sessions.forEach(function(session, SESSID){
		if(isExpired(session)){
			sessions.delete(SESSID);
		}
	});
}

const start = function(req, res){
	cleanSessions();
	const cookies = parseCookies(req.headers.cookie);
	const SESSID = cookies.get('SESSID');
	let session;
	if(SESSID && sessions.has(SESSID)){
		session = sessions.get(SESSID);
		session.expires = expiryTime(); // Reset session expiration
	}else if(res){
		session = newSession(res);
	}
	
	if(session){
		session.request = req;
		session.response = res;
		session.properties['ioSocketID'] = cookies.get('io');
		if(DEBUG){
			session.properties['authenticated'] = true;
			session.properties['userID'] = 1;
		}
	}
	return session;
};

exports.start = start;
