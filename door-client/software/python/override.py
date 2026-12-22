#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

override.py: Gives manual control of door

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''
import argparse

def doUnlock(reason):
	import enroll
	from backend import backend

	needToRestart = False
	try:
		backend.log('message', message='Unlock door: %s' % reason)
		if enroll.killDoorLock() != 1:
			needToRestart = True

		import rpi
		rpi.interfaceControl.unlockDoor()
	except KeyboardInterrupt:
		pass
	finally:
		if needToRestart:
			print("Locking door back")
			enroll.startDoorLock()


if __name__ == "__main__":
	parser = argparse.ArgumentParser(description='Manually control the door latch')
	parser.add_argument('reason', metavar='reason', nargs='+', help="Reason why this is happening")
	args = parser.parse_args()

	doUnlock(' '.join(args.reason))
