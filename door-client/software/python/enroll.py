#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

enroll.py: Enrolls a user
Usage: enroll.py [userID [rfid]]

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''
#@TODO: define error status codes here (duplicate key error)

import os, sys, time, subprocess, argparse, logging, logging.config, yaml
from backend import backend
from get_user import getUser
from cli_helper import putMessage, getInput, severity
from MySQLdb import IntegrityError

Dir = os.path.realpath(os.path.dirname(__file__))
doorLockPipedLog = os.path.join(Dir, '../logs/piped-door-lock.log')
config = os.path.join(Dir, 'config.yml')
with open(config, 'r') as config_file:
	global_config = yaml.safe_load(config_file)
logging.config.dictConfig(global_config['logging'])
log = logging.getLogger('enroll')

READ_ATTEMPTS = 30
READ_INTERVAL_SECONDS = 0.75

def ask_for_key_uid():
	putMessage("Enter key UID manually,")
	if getInput("or read key from NFC reader?", options=['m', 'r']) == 'm':
		return getInput("Enter key UID")
	return None

def read_card_once(interface_control):
	for _ in range(READ_ATTEMPTS):
		interface_control.setPowerStatus(True)
		nfc_id = interface_control.nfcGetUID()
		interface_control.setPowerStatus(False)
		if nfc_id:
			return nfc_id
		time.sleep(READ_INTERVAL_SECONDS)
	return None

def read_card(quiet):
	from rpi import interfaceControl
	try:
		while True:
			log.debug("Starting NFC read")
			if not quiet:
				putMessage("Swipe card now")
			nfc_id = read_card_once(interfaceControl)
			log.debug("Finished NFC read")
			if nfc_id or quiet:
				return nfc_id
			if getInput("Couldn't read card. Retry?", options=['y', 'n']) != 'y':
				return None
	finally:
		interfaceControl.cleanup()

def read_card_with_door_lock_paused(quiet):
	'''
	Reads a key from the NFC reader, pausing door-lock.py (which owns the reader) while it does.
	'''
	restart_door_lock = killDoorLock() == 0
	try:
		return read_card(quiet)
	except KeyboardInterrupt:
		log.info("Received KeyboardInterrupt")
		return None
	except Exception:
		putMessage("Unexpected error: {:}".format(sys.exc_info()[0]), level=severity.ERROR)
		log.error("Unexpected error: {:}".format(sys.exc_info()[0]))
		raise
	finally:
		if restart_door_lock:
			log.info("restarting door-lock.py")
			startDoorLock()

def enroll(userID=None, nfcID=None, steal=False, quiet=False, reader=False):
	if os.geteuid() != 0:
		print("Root is required to run this script")
		return

	user = getUser(userID, confirm=not userID)
	if user is None:
		return
	userID = user['userID']
	
	if not reader and not nfcID:
		nfcID = ask_for_key_uid()
	if not nfcID:
		nfcID = read_card_with_door_lock_paused(quiet)
	if nfcID is None:
		putMessage("Did not enroll user", level=severity.WARNING)
		return
	# @TODO: exit with error status on a duplicate key
	try:
		backend.enroll(nfcID, userID, steal)
		putMessage("User [{:d}] enrolled with ID: {:s}".format(userID, nfcID), level=severity.OK)
	except IntegrityError:
		putMessage("Key is already assigned!", level=severity.WARNING)
		putMessage("User not enrolled", level=severity.ERROR)

def killDoorLock():
	'''
	Stops door-lock.py.

	Returns:
	  0 if it was running and has stopped, 1 if it was not running, -1 if it could not be stopped
	'''
	result = subprocess.run(['/usr/bin/pgrep', 'door-lock.py'], stdout=subprocess.PIPE, text=True, check=False)
	pids = result.stdout.split()
	if not pids:
		return 1
	log.debug('Killing door-lock.py')
	subprocess.call(['/sbin/stop', 'door-lock'])
	time.sleep(1)
	try:
		os.kill(int(pids[0]), 0)	# signal 0 only checks that the process still exists
	except OSError:
		log.debug('Successfully killed door-lock.py')
		return 0
	log.error('Could not kill door-lock.py')
	log.error('Exiting')
	return -1	#@TODO: define error codes

def startDoorLock():
	log.debug('Restarting door-lock.py')
	with open(doorLockPipedLog, 'a') as piped_log:
		subprocess.Popen(['/sbin/start', 'door-lock'], stdout=piped_log, stderr=subprocess.STDOUT)


if __name__ == "__main__":
	log.info("==========[enroll.py started]==========")

	parser = argparse.ArgumentParser(description='Add an NFC ID to a user in the MakeICT database.')
	parser.add_argument("-u", "--userid", help="The user's unique userID.", type=int)
	parser.add_argument("-s", "--steal", help="Re-assign the card if it is already registered to another user.", action="store_true")
	parser.add_argument("-q", "--quiet", help="Suppress prompts and output", action="store_true")
	method = parser.add_mutually_exclusive_group()
	method.add_argument("-n", "--nfcid", help="UID of the user's NFC card.")
	method.add_argument("-r", "--reader", help="Read a card UID from the card reader", action="store_true")
	args = parser.parse_args()
	try:
		enroll(args.userid, args.nfcid, args.steal, args.quiet, args.reader)
	except KeyboardInterrupt:
		pass
