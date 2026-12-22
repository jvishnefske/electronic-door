// Manual bench test for the Super Serial link: node test-serial.js /dev/ttyUSB0
// Prints every packet a door client sends, acknowledges it, and sends a sample key packet every 6 s.
const SerialPort = require("serialport");
const crc = require('crc');

const SERIAL_FLAGS = {
	'ESCAPE':	0xFE,
	'START':	0xFA,
	'END':		0xFB,
};
const SERIAL_COMMANDS = {
	'UNLOCK':	0x01,
	'LOCK':		0x02,
	'KEY':		0x03,
	'TEXT':		0x04,
	'TONE':		0x05,
	'ARM':		0x06,
	'DOOR':		0x07,
	'LIGHTS':	0x08,
	'DENY':		0x0C,
	
	'ACK':		0xAA,
	'ERROR':	0xFA,
};
const SAMPLE_KEY_PACKET = [250, 42, 1, 0, 3, 7, 4, 27, 120, 122, 140, 51, 128, 205, 135, 251];

let serialPort;

function breakupBytes(byteArray){
	const output = [];
	byteArray.forEach(function(value){
		let byte = value;
		while(byte > 0xFF){
			output.push((byte >> 8) & 0xFF);
			byte = (byte & 0xFF);
		}
		output.push(byte);
	});
	return output;
}

function isSerialFlag(byte){
	return Object.keys(SERIAL_FLAGS).some(function(flag){
		return SERIAL_FLAGS[flag] === byte;
	});
}

function stringToBytes(stringData){
	return Array.from(stringData, function(character){
		return character.charCodeAt(0);
	});
}

function unescapeBytes(bytes){
	const unescaped = [];
	let escapeFlag = false;
	bytes.forEach(function(byte){
		if(byte === SERIAL_FLAGS['ESCAPE'] && !escapeFlag){
			escapeFlag = true;
		}else{
			unescaped.push(byte);
			escapeFlag = false;
		}
	});
	return unescaped;
}

// Escapes every flag byte between the START and END markers.
function escapeFrame(frame){
	const escaped = [frame[0]];
	frame.slice(1, -1).forEach(function(value){
		const byte = value || 0;
		if(isSerialFlag(byte)){
			escaped.push(SERIAL_FLAGS['ESCAPE']);
		}
		escaped.push(byte);
	});
	escaped.push(frame[frame.length - 1]);
	return escaped;
}

function normalisePayload(payload){
	if(!payload){
		return [];
	}
	if(typeof(payload) === "string"){
		return stringToBytes(payload);
	}
	return Array.isArray(payload) ? payload : [payload];
}

function Packet(rawBytesOrTransactionID, from, to, command, payload){
	this.bytes = [];
	this.unescapedPacket = [];
	if(from === undefined){
		const raw = typeof(rawBytesOrTransactionID) === "string" ? stringToBytes(rawBytesOrTransactionID) : rawBytesOrTransactionID;
		this.unescapedPacket = unescapeBytes(raw);
		this.transactionID = this.unescapedPacket[1];
		this.from = this.unescapedPacket[2];
		this.to = this.unescapedPacket[3];
		this.command = this.unescapedPacket[4];
		this.payload = this.unescapedPacket.slice(6, 6 + this.unescapedPacket[5]);
	}else{
		// break up the payload early, so we can correctly calculate its size
		this.transactionID = rawBytesOrTransactionID;
		this.from = from;
		this.to = to;
		this.command = command;
		this.payload = breakupBytes(normalisePayload(payload));
		
		const body = [this.transactionID, this.from, this.to, this.command, this.payload.length].concat(this.payload);
		const computedCRC = crc.crc16modbus(body);
		if(computedCRC < 256) body.push(0);
		body.push(computedCRC);
		this.bytes = escapeFrame(breakupBytes([SERIAL_FLAGS['START']].concat(body).concat([SERIAL_FLAGS['END']])));
	}
	
	this.checkCRC = function(){
		const length = this.unescapedPacket[5];
		const computedCRC = crc.crc16modbus(this.unescapedPacket.slice(1, 6 + length));
		const incomingCRC = (this.unescapedPacket[6 + length] << 8) + this.unescapedPacket[7 + length];
		if(computedCRC !== incomingCRC){
			console.log('Bad CRC ' + computedCRC + ' vs ' + incomingCRC);
		}
		return computedCRC === incomingCRC;
	};
	
	this.toString = function(){
		return this.bytes.join(',');
	};
}

function writeBytes(bytes, description){
	serialPort.write(bytes, function(error){
		if(error){
			console.error('Packet write error');
			console.error(error);
		}else{
			console.log("\tWrote " + description + ": " + bytes);
		}
	});
}

function onData(data){
	const packet = new Packet(Array.from(data));

	console.log('=============================');
	console.log(' Received : ' + data.toString('hex'));
	console.log('Unescaped : ' + packet.unescapedPacket);
	console.log('       ID : ' + packet.transactionID);
	console.log('     From : ' + packet.from);
	console.log('       To : ' + packet.to);
	console.log('  Command : ' + packet.command);
	console.log('  Payload : ' + packet.payload);
	console.log('   CRC OK : ' + packet.checkCRC());
	console.log('=============================');
	
	setTimeout(function(){
		const ack = new Packet(packet.transactionID, packet.to, packet.from, SERIAL_COMMANDS['ACK']);
		writeBytes(ack.bytes, 'ack');
	}, 2000);
}

function sendKey(){
	console.log("Sending key");
	writeBytes(SAMPLE_KEY_PACKET, 'key packet');
}

serialPort = new SerialPort(process.argv[2], { 'baudrate': 9600, 'autoload': false });

serialPort.on('error', function(error){
	console.error('Serial connection error: ' + error);
});

serialPort.on('open', function(){
	console.log('Super Serial connected');
	serialPort.on('data', onData);
	setInterval(sendKey, 6000);
});

serialPort.open(function(error){
	if(error){
		console.error('Serial connection error');
		console.error(error);
	}
});
