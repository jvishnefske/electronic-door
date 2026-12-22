const https = require('https');
const backend = require('../../backend.js');
const broadcaster = require('../../broadcast.js');

const api = {
	apiKey: null,
	accountID: null,
	token: null,
	
	connect: function(next){
		backend.getPluginOptions('Wild Apricot Sync', function(settings){
			api.apiKey = settings['API key'];
			api.accountID = settings['Account ID'];

			const options = {
				'method': 'POST',
				'hostname': 'oauth.wildapricot.org',
				'path': '/auth/token',
				'headers': {
					'Authorization' : 'Basic ' + Buffer.from('APIKEY:' + api.apiKey).toString('base64'),
					'Content-Type' : 'application/x-www-form-urlencoded',
				},
			};
			
			let keyJSON = '';
			const req = https.request(options, function(response){
				
				response.on('data', function(d){
					keyJSON += d;
				});
				
				response.on('end', function(){
					const tokenData = JSON.parse(keyJSON);
					api.token = tokenData.access_token;
					next(api.token);
				});
			});
			req.write('grant_type=client_credentials&scope=contacts%20finances%20events%20event_registrations%20account%20membership_levels');
			req.end();
		});
	},

	send: function(url, method, data, next){
		if (typeof method === 'undefined') { method = 'GET'; }

		const options = {
			'method': method,
			'hostname': 'api.wildapricot.org',
			'path': '/v2/accounts/' + this.accountID + '/' + url,
			'headers': { 
				'Authorization': 'Bearer ' + this.token,
				'Accept': 'application/json',
				'Content-Type': 'application/json',
			},
		};

		let responseBody = '';
		const req = https.request(options, function(response){			
			response.on('data', function(d){
				responseBody += d;
			});
	
			response.on('end', function(){
				if(next) next(responseBody);
			});
		});

		if(data) req.write(JSON.stringify(data));
		req.end();
	},


	get: function(url, data, next){ return this.send(url, 'GET', data, next); },
	put: function(url, data, next){ return this.send(url, 'PUT', data, next); },
	post: function(url, data, next){ return this.send(url, 'POST', data, next); }
};

const LEVEL_GROUP_PREFIX = 'WA-Level: ';
const MEMBER_GROUP_PREFIX = 'WA-Group: ';
const CONTACTS_QUERY = "Contacts?$async=false&$filter='Profile%20last%20updated'%20ge%202017-06-22T06:00:00Z";

function isActiveMember(contact){
	const activeStatus = contact.Status == 'Active' || contact.Status == 'PendingRenewal';
	return activeStatus && contact['MembershipLevel']['Name'] != 'Non-Member' && contact['Suspended member'] != true;
}

// Copies the contact's custom fields ("Member since", "Group participation", ...) onto the contact itself.
function expandFieldValues(contact){
	contact.FieldValues.forEach(function(field){
		contact[field.FieldName] = field.Value;
	});
}

function memberGroupNames(contact){
	return (contact["Group participation"] || []).map(function(group){
		return MEMBER_GROUP_PREFIX + group.Label;
	});
}

function enrolledGroupNames(groups, prefix){
	return groups.filter(function(group){
		return group.enrolled && group.name.indexOf(prefix) == 0;
	}).map(function(group){
		return group.name;
	});
}

function syncGroupEnrollment(userID, level, waGroups, groups, done){
	const newGroupName = LEVEL_GROUP_PREFIX + level;
	const levelGroups = enrolledGroupNames(groups, LEVEL_GROUP_PREFIX);
	// remove user from all of the WA level groups they are in if they are not the current group
	levelGroups.forEach(function(groupName){
		if(groupName != newGroupName){
			backend.setGroupEnrollment(userID, groupName, false);
		}
	});
	// add user to groups based on WA Member Groups they are currently a part of
	waGroups.forEach(function(groupName){
		backend.addGroup(groupName, 'WildApricot Member Group');
		backend.setGroupEnrollment(userID, groupName, true);
	});
	// remove user from WA Member groups that they are not currently a part of
	enrolledGroupNames(groups, 'WA-Group:').forEach(function(groupName){
		if(waGroups.indexOf(groupName) == -1){
			backend.setGroupEnrollment(userID, groupName, false);
		}
	});
	if(level && levelGroups.indexOf(newGroupName) == -1){
		const doEnrollment = function(){
			backend.setGroupEnrollment(userID, newGroupName, true);
			done();
		};
		backend.addGroup(newGroupName, 'WildApricot Membership Level', doEnrollment, doEnrollment);
	}else{
		done();
	}
}

function updateGroups(user, contact, done){
	const level = contact['MembershipLevel'] ? contact['MembershipLevel']['Name'] : null;
	backend.getUserByEmail(user.email, function(userInDB){
		if(!userInDB || !userInDB.userID){
			backend.error('User creation must have failed? ' + user.email);
			return;
		}
		backend.getUserGroups(userInDB.userID, function(groups){
			syncGroupEnrollment(userInDB.userID, level, memberGroupNames(contact), groups, done);
		});
	});
}

function syncContact(done, contact, existingUser){
	const user = existingUser || {};
	try{
		user.firstName = contact.FirstName;
		user.lastName = contact.LastName;
		user.email = contact.Email;
		expandFieldValues(contact);
		user.status = isActiveMember(contact) ? 'active' : 'inactive';
		if(!contact['Member since']){
			done();
			return;
		}
		user.joinDate = Math.floor((new Date(contact['Member since'])).getTime() / 1000);
		const saveUser = function(){
			backend.updateUser(user, updateGroups.bind(null, user, contact, done));
		};
		if(user.userID){
			saveUser();
		}else{
			backend.addProxyUser('WildApricot', contact.Id, user, saveUser, backend.debug);
		}
	}catch(exc){
		backend.error('WildApricot Sync failed while attempting to update user :(');
		console.error(exc);
		broadcaster.broadcast(module.exports, 'sync-error', { 'user': user, 'exception': exc });
	}
}

function syncContacts(delay, data){
	const parsed = JSON.parse(data);
	if(!parsed || !parsed['Contacts'] || parsed['reason']){
		backend.error('WildApricot failed to download contacts: '  + JSON.stringify(parsed));
		return;
	}
	const contacts = parsed['Contacts'];
	let contactsLeftToSync = contacts.length;
	backend.debug(contactsLeftToSync + ' contacts to sync');
	const markOneDone = function(){
		if(--contactsLeftToSync == 0){
			backend.log('WildApricot Sync complete!');
		}
	};
	contacts.forEach(function(contact, i){
		const transaction = syncContact.bind(null, markOneDone, contact);
		const updateFunc = backend.getUserByProxyID.bind(null, 'WildApricot', contact.Id, transaction);
		setTimeout(updateFunc, i * delay);
	});
}

function noop(){
	// Plugin lifecycle hook with nothing to do.
}

module.exports = {
	name: 'Wild Apricot Sync',
	options: [
		{
			'name': 'API key',
			'type': 'password',
			'value': null,
		},{
			'name': 'Account ID',
			'type': 'text',
			'value': null,
		},
	],

	actions: [
		{
			'name': 'Sync Now',
			'parameters': [{
				'name': 'Delay',
				'type': 'number',
				'value': 500
			}],
			'execute': function(parameters, callback){
				backend.log('Starting WildApricot sync...');
				backend.debug('Connecting to WildApricot...');
				api.connect(function(){
					backend.debug('Downloading contacts...');
					api.get(CONTACTS_QUERY, null, syncContacts.bind(null, parameters['Delay']));
				});
				if(callback) callback();
			},
		},
	],
	
	onInstall: function(){
		backend.addProxySystem('WildApricot');
	},

	onUninstall: noop,
	onEnable: function(){
		broadcaster.subscribe(module.exports);
	},
	onDisable: function(){
		broadcaster.unsubscribe(module.exports);
	},
	
	receiveMessage: noop,
};
