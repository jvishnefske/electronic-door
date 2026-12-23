#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

show_logs.py: Prints logs from MakeICT database in a table.
Usage: enroll.py [userID [rfid]]

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''


import argparse
from backend import backend
from prettytable import PrettyTable
from cli_helper import putMessage, parseFilters, severity

def showAllLogs(filters=None):
	logs = backend.getLogs(filters)
	if logs is None or logs[0] == 1:
		putMessage('Invalid filter string', level=severity.ERROR)
		return
	logs = logs[1]
	field_order = ['logID', 'timestamp', 'logType', 'userID', 'rfid', 'message']

	log_table = PrettyTable(field_order)

	for log in logs:
		log_table.add_row([log[field] for field in field_order])

	print(log_table)

if __name__ == 	"__main__":
	parser = argparse.ArgumentParser(description='Show a user from the MakeICT database.')
	#@TODO: incorporate filter syntax into help usage
	parser.add_argument("-f", "--filters", nargs='+', help="Filter results. Syntax - attribute:value1,value2,..")
	args = parser.parse_args()

	try:
		showAllLogs(parseFilters(args.filters) if args.filters else None)
	except KeyboardInterrupt:
		pass
