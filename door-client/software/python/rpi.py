#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

rpi.py: Hardware control

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''
import MFRC522 as NFC
import time, subprocess
import wiringpi2
import RPi.GPIO as GPIO  
GPIO.setmode(GPIO.BCM) 

NFC_LIST = '/usr/bin/nfc-list'
NFC_READ = '/home/pi/code/makeictelectronicdoor/nfc-read'

class InterfaceControl(object):
	def __init__(self):
		self.GPIOS = {
			'internal_buzzer': 11,
			'latch': 7,
			'unlock_LED': 15,
			'deny_LED': 13,
			'buzzer': 12, 
			'doorStatus1': 19,
			'doorStatus2': 21,
		}
		
		#set up I/O pins
		wiringpi2.wiringPiSetupPhys()
		wiringpi2.pinMode(self.GPIOS['unlock_LED'], 1)
		wiringpi2.pinMode(self.GPIOS['deny_LED'], 1)
		wiringpi2.pinMode(self.GPIOS['latch'], 1)
		wiringpi2.pinMode(self.GPIOS['internal_buzzer'], 1)
		wiringpi2.pinMode(self.GPIOS['doorStatus1'], 0)
		wiringpi2.pinMode(self.GPIOS['doorStatus2'], 0)
		
		GPIO.setup(9, GPIO.IN)  
		GPIO.setup(10, GPIO.IN)  
		#Set up Hardware PWM - Only works on GPIO 18 (Phys 12)
		wiringpi2.pwmSetMode(0)				# set PWM to markspace mode
		wiringpi2.pinMode(self.GPIOS['buzzer'], 2)      # set pin to PWM mode
		wiringpi2.pwmSetClock(750)   			# set HW PWM clock division (frequency)
		wiringpi2.pwmWrite(self.GPIOS['buzzer'], 0)
		
		# A PN532 reader answers nfc-list; without one, fall back to the MFRC522 on SPI.
		result = subprocess.run([NFC_LIST], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True, check=False)
		self.PN532 = 'Timeout' not in result.stderr
		if not self.PN532:
			self.nfc = NFC.MFRC522()

	def nfcGetUID(self):
		'''
		Read an NFC card if one is in range and return its UID


		Returns:
		  A string containing the UID of the NFC card
		  None if no card is in range
		'''
		loops = 0
		while loops < 1:
			if self.PN532:
				result = subprocess.run([NFC_READ], stdout=subprocess.PIPE, text=True, check=False)
				nfc_id = result.stdout.strip()
				if nfc_id:
					return nfc_id
			else:
				# Scan for cards    
				(status, _) = self.nfc.MFRC522_Request(self.nfc.PICC_REQIDL)
				# If a card is found
				if status == self.nfc.MI_OK:
					# Get the UID of the card
					(status,uid) = self.nfc.MFRC522_Anticoll()
				# If we have the UID, continue
				if status == self.nfc.MI_OK:
					# Print UID
					return format(uid[0],'02x')+format(uid[1], '02x')+format(uid[2], '02x')+format(uid[3],'02x')
			loops += 1
			time.sleep(0)
		return None

	def output(self, componentID, status):
		'''
		Write to a GPIO pin set as an output

		Args:
		  componentID (int): pin number of output pin
		  status (bool): True to turn on, False to turn off
		'''
		if 'LED' in componentID:
			status = not status
		wiringpi2.digitalWrite(self.GPIOS[componentID], status)

	def input(self, componentID):
		'''
		Read a GPIO pin set as an input
		
		Args:
		  componentID (int): pin number of input pin

		Returns:
		  True if pin is high
		  False if pin is low
		'''
		return wiringpi2.digitalRead(self.GPIOS[componentID])

	def setPowerStatus(self, powerIsOn):
		'''
		Set power LED state

		Args:
		  powerIsOn (bool): True to turn on LED, False to turn off
		'''
		self.output('deny_LED', powerIsOn)
		if powerIsOn:
			self.output('unlock_LED', False)
			self.output('latch', False)

	def setBuzzerOn(self, buzzerOn):
		'''
		Set buzzer state

		Args:
		  buzzerOn (bool): True to turn on buzzer, False to turn off
		'''
		if buzzerOn:
			wiringpi2.pwmWrite(self.GPIOS['buzzer'], 100)
		else:
			wiringpi2.pwmWrite(self.GPIOS['buzzer'], 0)

	def unlockDoor(self, timeout=5):
		'''
		Unlock door, activate unlock_LED and buzzer, and relock door after timeout

		Args:
		  timeout (int): length of time to keep the door unlocked (default 2)
		'''
		self.output('latch', True)
		self.output('unlock_LED', True)
		self.output('internal_buzzer', True)
		self.setBuzzerOn(True)
		time.sleep(timeout)
		self.output('latch', False)
		self.output('internal_buzzer', False)
		self.output('unlock_LED', False)
		self.setBuzzerOn(False)

	def checkDoors(self):
		'''
		Check the open/closed status of both doors. 

		Returns:
		  A list of Boolean values representing each door state: True if open, False if closed
		'''

		#invert values if using pull-down resistors on switch inputs
		return [self.input('doorStatus1'), self.input('doorStatus2')]


	def showBadCardRead(self, blinkCount=3, blinkPeriod=0.25):
		'''
		Blink unlock_LED to indicate invalid card read

		Args:
		  blinkCount (int): number of time to blink (default 3)
		  blinkPeriod (float): on/off duration in seconds (default 0.25)
		'''
		for _ in range(blinkCount):
			self.output('deny_LED', True)
			self.setBuzzerOn(True)
			time.sleep(blinkPeriod)
			self.output('deny_LED', False)
			self.setBuzzerOn(False)
			time.sleep(blinkPeriod)

	def cleanup(self):
		'''
		Reset status of GPIO pins before terminating
		'''
		for pin in self.GPIOS:
			wiringpi2.pinMode(self.GPIOS[pin], 0)

interfaceControl = InterfaceControl()
