const backend = require('../../backend.js');

const fs = require('node:fs');
const tmp = require('tmp');
const childProcess = require('node:child_process');
const google = require('googleapis');

const PLUGIN_NAME = 'Google Drive Backup';
const DEFAULT_HOSTNAME = 'security.makeict.org';
const DEFAULT_LOCAL_DESTINATION = 'security-backup@192.168.9.13:~/';

// Absolute paths, so that a changed PATH cannot swap in another program.
const PG_DUMP = '/usr/bin/pg_dump';
const GZIP = '/bin/gzip';
const SCP = '/usr/bin/scp';

function noop(){
	// Callback for steps whose completion needs no further work.
}

// The OAuth client ID and secret are never part of the code: they are entered with the
// "Authorize" action and kept with the plugin's other settings.
function buildAuthClient(callback){
	backend.getPluginOptions(PLUGIN_NAME, function(settings){
		const hostname = settings['Hostname'] || DEFAULT_HOSTNAME;
		const redirectURI = 'https://' + hostname + '/api/plugins/' + encodeURIComponent(PLUGIN_NAME) + '/handler';
		const oauth2Client = new google.auth.OAuth2(settings['Client ID'], settings['Client secret'], redirectURI);
		if(settings['token']){
			oauth2Client.setCredentials(JSON.parse(settings['token']));
		}
		callback(oauth2Client, settings);
	});
}

function reportFailure(step, error, stderr){
	backend.error(step + ' failed: ' + error);
	if(stderr){
		backend.error(stderr);
	}
}

function backupFileName(){
	const tzoffset = (new Date()).getTimezoneOffset() * 60000; // offset in milliseconds
	const localISOTime = (new Date(Date.now() - tzoffset)).toISOString().slice(0, -1);
	return localISOTime.replace('T', '_').replaceAll(':', '-').substring(0, 19) + '.sql.gz';
}

function dumpDatabase(dumpPath, done){
	const options = {
		'env': {
			'PGUSER': backend.connectionParameters.user,
			'PGPASSWORD': backend.connectionParameters.password,
		},
	};
	const args = ['-h', 'localhost', '-f', dumpPath, backend.connectionParameters.database];
	backend.debug('Generating backup...');
	childProcess.execFile(PG_DUMP, args, options, function(error, stdout, stderr){
		if(error){
			reportFailure('Google Drive Backup', error, stderr);
		}else{
			done();
		}
	});
}

function compress(dumpPath, done){
	backend.debug('Zipping...');
	childProcess.execFile(GZIP, ['-f', dumpPath], function(error, stdout, stderr){
		if(error){
			reportFailure('Zip', error, stderr);
		}else{
			backend.log('Zip created');
			done(dumpPath + '.gz');
		}
	});
}

function copyToLocalServer(destination, archivePath, filename){
	backend.debug('SCP file: ' + archivePath);
	childProcess.execFile(SCP, [archivePath, destination + filename], function(error, stdout, stderr){
		if(error){
			reportFailure('SCP', error, stderr);
		}else{
			backend.log('Local (SCP) backup finished');
		}
	});
}

function onUploaded(archivePath, filename, cleanupCallback, error){
	if(error){
		backend.debug('Google drive error: ' + error);
		backend.error(error);
		return;
	}
	backend.log('Backup generated and uploaded! ' + filename);
	fs.unlink(archivePath, function(unlinkError){
		if(unlinkError){
			backend.debug('Could not remove ' + archivePath + ': ' + unlinkError);
		}
		cleanupCallback();
	});
}

function uploadToDrive(oauth2Client, folderID, archivePath, filename, cleanupCallback){
	const drive = google.drive({ version: 'v2' });
	backend.debug('Uploading...');
	drive.files.insert({
		auth: oauth2Client,
		resource: {
			title: filename,
			mimeType: 'application/x-gzip',
			parents: [{
				'kind': 'drive#fileLink',
				'id': folderID,
			}],
		},
		media: {
			body: fs.createReadStream(archivePath),
			mimeType: 'application/x-gzip',
		}
	}, onUploaded.bind(null, archivePath, filename, cleanupCallback));
}

function runBackup(oauth2Client, settings){
	if(!settings['token']){
		backend.error('Google Drive Backup: not authorized with Google yet');
		return;
	}
	backend.log('Backup started');
	tmp.file(function(err, dumpPath, fd, cleanupCallback){
		if(err){
			reportFailure('Google Drive Backup', err);
			return;
		}
		const filename = backupFileName();
		dumpDatabase(dumpPath, function(){
			compress(dumpPath, function(archivePath){
				copyToLocalServer(settings['Local backup destination'] || DEFAULT_LOCAL_DESTINATION, archivePath, filename);
				uploadToDrive(oauth2Client, settings['Folder ID'], archivePath, filename, cleanupCallback);
			});
		});
	});
}

function storeOptions(values, done){
	const names = Object.keys(values);
	const storeNext = function(index){
		if(index >= names.length){
			done();
			return;
		}
		backend.setPluginOption(PLUGIN_NAME, names[index], values[names[index]], function(){
			storeNext(index + 1);
		});
	};
	storeNext(0);
}

module.exports = {
	name: PLUGIN_NAME,
	
	// @TODO: add read-only field for displaying authorized account name
	options: [
		{
			'name': 'Folder ID',
			'type': 'text',
			'value': null,
		},{
			'name': 'Local backup destination',
			'type': 'text',
			'value': DEFAULT_LOCAL_DESTINATION,
		},{
			'name': 'Client ID',
			'type': 'hidden',
			'value': null,
		},{
			'name': 'Client secret',
			'type': 'hidden',
			'value': null,
		},{
			'name': 'Hostname',
			'type': 'hidden',
			'value': null,
		},{
			'name': 'token',
			'type': 'hidden',
			'value': null,
		}
	],

	onEnable: noop,
	
	actions: [
		{
			'name': 'Authorize',
			'parameters': [
				{
					'name': 'Client ID',
					'type': 'text',
					'value': null,
				},{
					'name': 'Client secret',
					'type': 'password',
					'value': null,
				},{
					'name': 'Hostname',
					'type': 'text',
					'value': null,
				}
			],
			'execute': function(parameters, callback){
				backend.debug('Authorizing with Google');
				const values = {
					'Client ID': parameters['Client ID'],
					'Client secret': parameters['Client secret'],
					'Hostname': parameters['Hostname'],
				};
				storeOptions(values, function(){
					buildAuthClient(function(oauth2Client){
						const url = oauth2Client.generateAuthUrl({
							access_type: 'offline',
							scope: 'https://www.googleapis.com/auth/drive',
						});
						if(callback) callback({'url' : url});
					});
				});
			},
		},{
			'name': 'De-authorize',
			'parameters': [],
			'execute': function(parameters, callback){
				backend.debug('De-authorizing Google Drive Backup plugin from Google API');
				backend.setPluginOption(PLUGIN_NAME, 'token', null, noop);
				if(callback) callback();
			},
		},{
			'name': 'Backup Now',
			'parameters': [],
			'execute': function(parameters, callback){
				buildAuthClient(runBackup);
				if(callback) callback();
			},
		},
	],
	
	onInstall: noop,
	onUninstall: noop,
	onDisable: noop,
	
	handleRequest: function(request, response){
		backend.debug('Received google authorization token');
		buildAuthClient(function(oauth2Client){
			oauth2Client.getToken(request.params.code, function(err, tokens){
				if(err){
					backend.error('Google auth error');
					backend.error(err);
					return;
				}
				backend.setPluginOption(PLUGIN_NAME, 'token', tokens, noop);
			});
		});
		
		response.write('<html><script>window.close();</script></html>');
	}
};
