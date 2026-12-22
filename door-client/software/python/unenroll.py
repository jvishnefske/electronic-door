#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

unenroll.py: Unenrolls a user

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''
#@TODO: use POSIX command line arguments for non-interactive mode
#@TODO: define error status codes here (duplicate key error)


import argparse
from backend import backend
from cli_helper import putMessage, getInput, severity
from get_user import getUser

def unenroll(user=None, nfc_id=None):
	user = getUser(user, not user)
	if not user:
		return
	if not user['rfids']:
		putMessage("User is not enrolled", level=severity.WARNING)
		return
	else:
		putMessage("Found {:d} NFC card{:s}.".format(
			    len(user['rfids']), 's' if len(user['rfids']) > 1 else ''))
	if nfc_id in user['rfids']:
		backend.unenroll(user['userID'], nfc_id)
		putMessage('Removed key {:}'.format(nfc_id), level=severity.OK)
		return
	for rfid in user['rfids']:
		if getInput("Remove NFC key with UID = {:s}?".format(rfid), options=['y','n']) == 'y':
			backend.unenroll(user['userID'], rfid)
			putMessage("Key un-enrolled", level=severity.OK)

if __name__ == "__main__":
	parser = argparse.ArgumentParser(description='Remove an NFC ID from a user in the MakeICT database.')
	parser.add_argument("-u", "--user", help="The user's userID or e-mail.")
	method = parser.add_mutually_exclusive_group()
	method.add_argument("-n", "--nfcid", help="UID of the user's NFC card.")
	args = parser.parse_args()

	try:
		unenroll(args.user, args.nfcid)
	except KeyboardInterrupt:
		pass
