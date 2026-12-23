// Based on https://github.com/josephwegner/node-session
const crypto = require('node:crypto');

const DEBUG = false;
const SESSION_MINUTES = 30;

const sessions = {};

function expiryTime(){
	const dt = new Date();
	dt.setMinutes(dt.getMinutes() + SESSION_MINUTES);
	return dt;
}

function isExpired(session){
	return session.expires < new Date();
}

function parseCookies(header){
	const cookies = {};
	if(typeof header === "string"){
		header.split(';').forEach(function(cookie){
			const parts = cookie.split('=');
			cookies[parts[0].trim()] = (parts[1] || '').trim();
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
	sessions[SESSID] = session;
	res.setHeader('Set-Cookie', 'SESSID=' + SESSID + '; Path=/; HttpOnly; Secure; SameSite=Strict');
	return session;
}

function cleanSessions(){
	Object.keys(sessions).forEach(function(SESSID){
		if(isExpired(sessions[SESSID])){
			delete sessions[SESSID];
		}
	});
}

const start = function(req, res){
	cleanSessions();
	const cookies = parseCookies(req.headers.cookie);
	const SESSID = cookies.SESSID;
	let session;
	if(SESSID && Object.prototype.hasOwnProperty.call(sessions, SESSID)){
		session = sessions[SESSID];
		session.expires = expiryTime(); // Reset session expiration
	}else if(res){
		session = newSession(res);
	}
	
	if(session){
		session.request = req;
		session.response = res;
		session.properties['ioSocketID'] = cookies.io;
		if(DEBUG){
			session.properties['authenticated'] = true;
			session.properties['userID'] = 1;
		}
	}
	return session;
};

exports.start = start;
