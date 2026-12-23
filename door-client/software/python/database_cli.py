#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

database_cli.py: The ClI interface for managing the database and door

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''

from cmd import Cmd

import os, subprocess, readline, sys

Dir = os.path.realpath(os.path.dirname(__file__))
historyFile = os.path.join(Dir, '.cli-history')

class DatabaseCLI(Cmd):
	def __init__(self,completekey='tab', stdin=None, stdout=None):
		Cmd.__init__(self,completekey, stdin, stdout)
		self.prompt = "\001\033[1m\033[34m\002DB_CMD>\001\033[0m\002 "
		readline.read_history_file(historyFile)

	def emptyline(self):
		# An empty line does nothing (Cmd's default would repeat the last command).
		return False

	def callScript(self, command):
		args = command.split()
		args = [arg.strip() for arg in args if arg.strip()]
		subprocess.call(args)
		

	def do_showlogs(self, args):
		self.callScript("./show_logs.py " + args)

	def help_showlogs(self):
		subprocess.call(["./show_logs.py", "-h"])

	def do_showuser(self, args):
		self.callScript("./show_user.py " + args)

	def help_showuser(self):
		subprocess.call(["./show_user.py", "-h"])
	
	def do_adduser(self, args):
		self.callScript("./edit_user.py " + args)

	def help_adduser(self):
		subprocess.call(["./edit_user.py", "-h"])

	def do_edituser(self, args):
		self.callScript("./edit_user.py " +  args)
	
	def help_edituser(self):
		subprocess.call(["./edit_user.py", "-h"])

	def do_rmuser(self, args):
		self.callScript("./rm_user.py " + args)
	
	def help_rmuser(self):
		subprocess.call(["./rm_user.py", "-h"])

	def do_enroll(self, args):
		self.callScript("/usr/bin/sudo ./enroll.py " + args)
	
	def help_enroll(self):
		subprocess.call(["./enroll.py", "-h"])

	def do_unenroll(self,args):
		self.callScript("./unenroll.py " + args)

	def help_unenroll(self):
		subprocess.call(["./unenroll.py", "-h"])
	
	def do_exit(self, _args):
		readline.write_history_file(historyFile)
		sys.exit(0)

	def help_exit(self):
		print("close DB_CMD")


	def onecmd(self, s):
		try:	
			return Cmd.onecmd(self, s)
		except KeyboardInterrupt:
			# Ctrl+C during a password prompt can leave terminal echo off; turn it back on.
			subprocess.call(['/bin/stty', 'echo'])
			print('\n')

	def cmdloop(self, intro=None):
		try:
			Cmd.cmdloop(self, intro)
		except KeyboardInterrupt:
			print("\nCaught Ctrl+C, exiting")
			self.do_exit('')

