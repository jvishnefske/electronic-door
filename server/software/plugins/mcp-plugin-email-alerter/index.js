const nodemailer = require('nodemailer');
const backend = require('../../backend.js');
const broadcaster = require('../../broadcast.js');

function noop(){
	// Plugin lifecycle hook with nothing to do.
}

function buildTransport(settings){
	// "smtps" connects with TLS from the start; anything else must upgrade with STARTTLS,
	// so credentials never cross the network in clear text.
	const implicitTLS = settings['Protocol'] !== 'smtp';
	return nodemailer.createTransport({
		host: settings['Server'],
		port: implicitTLS ? 465 : 587,
		secure: implicitTLS,
		requireTLS: true,
		auth: {
			user: settings['Sender address'],
			pass: settings['Password'],
		},
	});
}

function sendMessage(subject, message, recipient){
	backend.getPluginOptions(module.exports.name, function(settings){
		const transporter = buildTransport(settings);
		
		const mailOptions = {
			from: settings['Sender address'],
			to: recipient,
			bcc: settings['BCC'],
			subject: settings['Subject'] + ': ' + subject,
			html: message,
		};
		
		try{
			transporter.sendMail(mailOptions, function(error){
				if(error){
					backend.error(error.toString());
				}
			});
		}catch(exc){
			backend.error('Failed to send email: ' + exc);
		}
	});
}

function tableRow(cells, tag){
	return '<tr>' + cells.map(function(cell){
		return '<' + tag + '>' + cell + '</' + tag + '>';
	}).join('') + '</tr>';
}

function composeMessage(data){
	if(!Array.isArray(data) || data.length <= 1){
		return '<pre>' + JSON.stringify(data, null, "\t") + '</pre>';
	}
	const keys = Object.keys(data[0]);
	const rows = data.map(function(record){
		return tableRow(keys.map(function(key){ return record[key]; }), 'td');
	});
	return '<table>' + tableRow(keys, 'th') + rows.join('') + '</table>';
}

function isBuiltInOption(name){
	return module.exports.options.some(function(option){
		return option.name === name;
	});
}

function subscriptionsFrom(settings){
	const subscriptions = {};
	Object.keys(settings).forEach(function(name){
		if(!isBuiltInOption(name)){
			subscriptions[name] = settings[name];
		}
	});
	return subscriptions;
}

module.exports = {
	name: 'Email Alerter',
	options: [
		{
			'name': 'Protocol',
			'type': 'text',
			'value': 'smtps',
		},{	
			'name': 'Sender address',
			'type': 'text',
			'value': 'your-email-here@gmail.com',
		},{	
			'name': 'Password',
			'type': 'password',
			'value': '',
		},{	
			'name': 'Server',
			'type': 'text',
			'value': 'smtp.gmail.com',
		},{	
			'name': 'Subject',
			'type': 'text',
			'value': 'MCP Message',
		},{	
			'name': 'BCC',
			'type': 'text',
			'value': '',
		}
	],
	
	actions: [
		{
			'name': 'Send test message',
			'parameters': [],
			'execute': function(parameters, callback){
				sendMessage('Test message from MCP', 'Test body goes <i>here</i>.');
				if(callback) callback();
			},
		},{
			'name': 'Add subscription',
			'parameters': [{
				'name': 'Trigger',
				'type': 'text',
				'default': null,
			}],
			'execute': function(parameters, callback){
				const done = callback || function(){
					// No caller is waiting for the result.
				};
				backend.addPluginOption(module.exports.name, parameters['Trigger'], 'text', done, done);
			},
		},{
			'name': 'Delete subscription',
			'parameters': [{
				'name': 'Trigger',
				'type': 'text',
				'default': null,
			}],
			'execute': function(parameters, callback){
				if(isBuiltInOption(parameters['Trigger'])){
					throw new Error('That is not a trigger!');
				}
				backend.removePluginOption(module.exports.name, parameters['Trigger'], callback, callback);
			}
		},
	],
	
	onInstall: noop,
	onUninstall: noop,
	
	onEnable: function(){
		broadcaster.subscribe(module.exports);
	},
	
	onDisable: noop,
	
	receiveMessage: function(source, messageID, data){
		backend.getPluginOptions(module.exports.name, function(settings){
			const subscriptions = subscriptionsFrom(settings);
			if(!subscriptions[messageID]){
				return;
			}
			console.log('Email alerter composing message for ' + messageID);
			try{
				sendMessage(messageID, composeMessage(data), subscriptions[messageID]);
			}catch(exc){
				console.error(module.exports.name + ': An error while composing a message');
				backend.debug(exc);
			}
		});
	},
};
