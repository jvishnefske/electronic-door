const backend = require('../../backend.js');
const childProcess = require('node:child_process');
const tmp = require('tmp');
const fs = require('node:fs');

// Absolute paths, so that a changed PATH cannot swap in another program.
const JOURNALCTL = '/bin/journalctl';
const SYSTEMCTL = '/bin/systemctl';

const runningProcs = {};

function noop(){
	// Plugin lifecycle hook with nothing to do.
}

function doCommand(command, args){
	setTimeout(function(){
		childProcess.execFile(command, args, function(error){
			if(error){
				backend.error('System Tools: ' + command + ' failed: ' + error);
			}
		});
	}, 1000);
}

function startLogDownload(parameters, callback, err, tmpFilePath, fd, cleanupCallback){
	if(err){
		backend.error('Systemd log failed: ' + err);
		return;
	}
	const filename = encodeURIComponent(tmpFilePath.substring(tmpFilePath.lastIndexOf('/') + 1));
	if(callback) callback({ 'url': '/api/plugins/' + encodeURIComponent(module.exports.name) + '/handler?f=' + filename });

	const args = ['-u', 'master-control-program', '--no-pager'];
	if(parameters['Log line limit']){
		args.push('-n', String(Number.parseInt(parameters['Log line limit'], 10)));
	}
	const proc = childProcess.spawn(JOURNALCTL, args);
	const download = {
		'path': tmpFilePath,
		'running': true,
		'size': 0,
		'cleanup': cleanupCallback,
	};
	runningProcs[filename] = download;
	proc.stdout.on('data', function(data){
		download.size += data.length;
		fs.writeSync(fd, data);
	});
	proc.stdout.on('end', function(){
		backend.log('Systemd Log Generated');
		backend.debug(filename);
		download.running = false;
		fs.close(fd, noop);
	});
	proc.stdin.end();
}

function sendLog(response, f){
	const download = runningProcs[f];
	// The file is the private temporary file created for this download, never a path built from the request.
	fs.readFile(download.path, 'utf8', function(err, file){
		if(err){
			backend.error('Systemd log failed :(');
			response.send(500);
		}else{
			response.write(file);
			download.cleanup();
			delete runningProcs[f];
		}
		response.end();
	});
}

module.exports = {
	name: 'System Tools',
	options: [],
	actions: [
		{
			'name': 'Download log',
			'parameters': [{
				'name': 'Log line limit',
				'type': 'number',
				'value': null,
			}],
			'execute': function(parameters, callback){
				tmp.file(startLogDownload.bind(null, parameters, callback));
			},
		},{
			'name': 'Restart MCP',
			'parameters': [],
			'execute': function(parameters, callback){
				backend.log('MCP will now restart');
				doCommand(SYSTEMCTL, ['restart', 'master-control-program']);
				if(callback) callback();
			},
		},{
			'name': 'Reboot server',
			'parameters': [],
			'execute': function(parameters, callback){
				backend.log('System will now reboot');
				doCommand(SYSTEMCTL, ['reboot']);
				if(callback) callback();
			},
		},{
			'name': 'Shutdown server',
			'parameters': [],
			'execute': function(parameters, callback){
				backend.log('System will now power off');
				doCommand(SYSTEMCTL, ['poweroff']);
				if(callback) callback();
			},
		}
	],

	onInstall: noop,
	onUninstall: noop,
	onEnable: noop,
	onDisable: noop,
	
	handleRequest: function(request, response){
		const f = request.params.f;
		if(!Object.prototype.hasOwnProperty.call(runningProcs, f)){
			response.send(404, 'File not found :(');
			response.end();
		}else if(runningProcs[f].running){
			const size = runningProcs[f].size;
			response.write('<html><head><meta http-equiv="refresh" content="3" /></head><body><pre>[' + (new Date()) + '] Retrieving log... (' + size + ' bytes)</pre></body></html>');
			response.end();
		}else{
			sendLog(response, f);
		}
	},
};
