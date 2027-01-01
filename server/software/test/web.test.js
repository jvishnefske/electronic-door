'use strict';
// The REST log route of server-app.js, and the browser controllers in public/js/controllers run
// with stand-ins for Angular's registry, $scope and $http.
const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');

const {SERVER_DIR, loadWithStubs, fakeBackend, fakeBroadcaster} = require('./support/stubs.js');

// ---- server-app.js: GET /api/log ----

function loadServerApp(loggedIn){
	const routes = {};
	const server = {
		server: {},
		use(){},
		listen(){},
	};
	for(const method of ['get', 'put', 'post', 'del']){
		server[method] = (route, handler) => { routes[method + ' ' + route] = handler; };
	}
	const restify = {
		createServer: (options) => {
			server.options = options;
			return server;
		},
		fullResponse: () => 'fullResponse',
		queryParser: () => 'queryParser',
		bodyParser: () => 'bodyParser',
		serveStatic: () => () => {},
	};
	const backend = fakeBackend({
		getFilteredLog: (page, limit, filters, done) => done(['filtered', page, limit, filters]),
		getBadNFCs: (done) => done(['bad nfc']),
	});
	loadWithStubs('server-app.js', {
		'node:fs': {readFileSync: (file) => 'contents of ' + file},
		'restify': restify,
		'./backend.js': backend,
		'./broadcast.js': fakeBroadcaster(),
		'./simple-session.js': {start: () => ({properties: {authenticated: loggedIn}})},
		'socket.io': {listen: () => ({emit(){}, on(){}})},
	});
	return {routes, server, backend};
}

function callLogRoute(app, request){
	const sent = [];
	let nextCalls = 0;
	app.routes['get /api/log']({params: {}, headers: {}, ...request}, {send: (data) => sent.push(data)}, () => nextCalls++);
	assert.equal(nextCalls, 1);
	return sent;
}

test('GET /api/log pages and filters the log for a logged-in user', (t) => {
	t.mock.method(console, 'log', () => {});
	const app = loadServerApp(true);
	assert.equal(app.server.options.certificate, 'contents of credentials/cert.pem');
	assert.deepEqual(callLogRoute(app, {query: {$filter: 'logType eq unlock', $page: '2'}}),
		[['filtered', '2', 50, 'logType eq unlock']]);
	assert.deepEqual(callLogRoute(app, {}), [['filtered', 1, 50, null]]);
	assert.deepEqual(callLogRoute(app, {query: {$filter: 'x', sql: 'DROP'}}), ['Invalid Filter']);
	assert.deepEqual(callLogRoute(app, {params: {type: 'nfc'}}), [['bad nfc']]);
	assert.equal(app.backend.called('getFilteredLog').length, 2);
});

test('GET /api/log refuses anonymous users', (t) => {
	t.mock.method(console, 'log', () => {});
	const app = loadServerApp(false);
	assert.deepEqual(callLogRoute(app, {query: {$page: '1'}}), [{error: 'Not logged in'}]);
	assert.deepEqual(app.backend.called('getFilteredLog'), []);
});

// ---- browser controllers ----

const registry = {controllers: {}, factories: {}, filters: {}};
globalThis.app = {
	controller: (name, fn) => { registry.controllers[name] = fn; },
	factory: (name, fn) => { registry.factories[name] = fn; },
	filter: (name, fn) => { registry.filters[name] = fn; },
};
globalThis.angular = {extend: Object.assign};
for(const name of ['ClientsController', 'LogController', 'ScheduleController', 'UsersController', 'GroupsController']){
	require(path.join(SERVER_DIR, 'public', 'js', 'controllers', name + '.js'));
}

// $http whose answers come from replies[method + ' ' + url].
function fakeHttp(replies){
	const requests = [];
	const call = (method) => (url, body) => {
		requests.push([method, url, body]);
		const promise = {
			success(handler){
				const reply = replies[method + ' ' + url];
				if(reply !== undefined){
					handler(typeof reply === 'function' ? reply(body) : reply);
				}
				return promise;
			},
			catch(){
				return promise;
			},
		};
		return promise;
	};
	return {requests, get: call('get'), put: call('put'), post: call('post'), delete: call('delete')};
}

const ajaxChecker = {checkAjax: (response) => !(response && response.error)};

test('clientService merges reloaded clients into the ones views already hold', () => {
	let replyClients = [{clientID: 9, name: 'Front'}, {clientID: 10, name: 'Shop'}];
	const http = fakeHttp({'get /api/clients': () => replyClients});
	const service = registry.factories.clientService(http, ajaxChecker);
	assert.ok(service.loaded);
	const front = service.clients[0];
	let loads = 0;
	service.addOnLoadListener(() => loads++);
	replyClients = [{clientID: 9, name: 'Front door'}, {clientID: 11, name: 'Garage'}];
	service.reload();
	assert.equal(loads, 1);
	assert.equal(service.clients[0], front);  // the same object, updated
	assert.equal(front.name, 'Front door');
	assert.equal(front.oldID, 9);
	assert.deepEqual(service.clients.map((c) => c.clientID), [9, 10, 11]);
	replyClients = {error: 'Not logged in'};
	service.reload();
	assert.equal(loads, 1);
});

test('the log view builds its filter query', (t) => {
	t.mock.method(console, 'log', () => {});
	const http = fakeHttp({});
	const scope = {};
	registry.controllers.logCtrl(scope, http, {}, ajaxChecker);
	assert.equal(http.requests[0][1], '/api/log?$filter=&$page=1');
	Object.assign(scope, {firstNameFilter: 'Dom', lastNameFilter: 'C', logTypeFilter: 'unlock', messageFilter: 'door'});
	scope.setPage('3');
	assert.equal(http.requests[1][1],
		'/api/log?$filter=firstName+eq+Dom+and+lastName+eq+C+and+logType+eq+unlock+and+message+eq+door&$page=3');
});

test('scheduled jobs are matched to plugin and client actions', () => {
	const plugin = {pluginID: 1, actions: [{name: 'Sync Now', parameters: []}]};
	const clientPlugin = {pluginID: 2, actions: [{name: 'Unlock', parameters: []}]};
	const pluginService = {loaded: true, plugins: {'Sync': plugin}, addOnLoadListener(){}};
	const clientService = {loaded: true, clients: [{clientID: 9, plugins: {'Door Unlocker': clientPlugin}}], addOnLoadListener(){}};
	const jobs = [
		{jobID: 1, action: 'Sync Now', pluginID: 1, parameters: [{name: 'Delay', value: 5}]},
		{jobID: 2, action: 'Unlock', pluginID: 2, clientID: 9, parameters: []},
		{jobID: 3, action: 'Unlock', pluginID: 2, clientID: 12, parameters: []},
		{jobID: 4, action: 'Gone', pluginID: null, parameters: []},
	];
	const http = fakeHttp({'get /api/scheduledJobs': () => jobs.map((job) => ({...job}))});
	const scope = {};
	registry.controllers.schedulerCtrl(scope, http, ajaxChecker, pluginService, clientService, {});
	const [sync, unlock, otherDoor, gone, blank] = scope.scheduledJobs;
	assert.equal(sync.action.name, 'Sync Now');
	assert.deepEqual(sync.action.parameters, [{name: 'Delay', value: 5}]);
	assert.equal(unlock.action.name, 'Unlock');
	assert.equal(unlock.action.client.clientID, 9);
	assert.equal(otherDoor.action, 'Unlock');  // no such client: left as the stored name
	assert.equal(gone.action, 'Gone');
	assert.equal(blank.jobID, null);  // the row for a new job
	pluginService.loaded = false;
	scope.determineJobActions();
	scope.load();
});

test('the user search sends only the chosen criteria', () => {
	const http = fakeHttp({});
	const scope = {search: {}};
	registry.controllers.usersCtrl(scope, http, {search: () => ({})}, {}, ajaxChecker, {});
	const before = http.requests.length;
	scope.search = {};
	scope.searchForUser();
	assert.equal(http.requests.length, before);  // nothing chosen, nothing asked
	scope.search = {query: 'al', admin: true, keyed: true};  // a query needs three characters
	scope.searchForUser();
	assert.equal(http.requests.at(-1)[1], '/api/users?isAdmin=1&keyActive=1&');
});

test('group authorizations update the matching tag', () => {
	const http = fakeHttp({'put /api/groups/4/authorizations/door': {}});
	const scope = {};
	registry.controllers.groupsCtrl(scope, http, {}, ajaxChecker);
	const group = {groupID: 4, authorizations: [{name: 'door', authorized: false}, {name: 'shop', authorized: false}]};
	scope.setGroupAuthorization(group, 'door', true);
	assert.deepEqual(group.authorizations, [{name: 'door', authorized: true}, {name: 'shop', authorized: false}]);
	assert.deepEqual(http.requests.at(-1), ['put', '/api/groups/4/authorizations/door', true]);
});
